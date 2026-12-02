// HW7 - IT4062: TCP Concurrent Server truyền file lớn tin cậy (mô hình fork)
//   Mode 1 (STR):    Kiểm tra chuỗi chỉ gồm chữ cái và số -> băm MD5 in hoa -> tách
//                    thành chuỗi chữ cái và chuỗi chữ số -> gửi về bằng 2 khung LETTERS, DIGITS.
//   Mode 2 (FBEGIN): Nhận file theo từng chunk 4096 byte (khung DATA có seq + CRC32),
//                    chunk sai thứ tự chờ trong bộ đệm vòng DEFAULT_BUF ô, ACK tích lũy kèm
//                    cửa sổ nhận, ghi xuống received_files/<clientIp>_<clientPort>_<name> theo
//                    đúng thứ tự, nhận FEND thì gửi khung FMD5 chứa MD5 in hoa của file.
// Mỗi client sau khi accept() được xử lý bởi một tiến trình con (fork), mỗi tiến trình
// chạy đơn luồng và chờ sự kiện bằng poll() với timeout tính từ đồng hồ đơn điệu.
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include <errno.h>
#include <ctype.h>
#include <signal.h>
#include <time.h>
#include <poll.h>
#include <unistd.h>
#include <sys/types.h>
#include <sys/stat.h>
#include <sys/wait.h>
#include <sys/socket.h>
#include <netinet/in.h>
#include <netinet/tcp.h>
#include <arpa/inet.h>

#include "proto.h"

#define LISTEN_BACKLOG      20              /* Số kết nối tối đa xếp hàng chờ accept() */
#define RECEIVED_FILES_DIR  "received_files"
#define TEXT_PRINT_LIMIT    (64 * 1024)     // Chỉ in nội dung file text không quá 64KB
// Trần cấu hình: 4096 ô x 4096 byte = 16MB bộ đệm cho mỗi tiến trình con
// Giới hạn để vẫn còn ít nhất một phần ACK đến được client; ở 100% thì không truyền được
#define MAX_LOSS_PERCENT    90

#define ERR_NON_ALNUM       "Error: String contains non-alphanumeric characters"
#define ERR_STR_TOO_LONG    "Error: String too long (max 1024 characters)"
#define ERR_INVALID_NAME    "Error: Invalid file name"

// Cấu hình từ dòng lệnh, tiến trình con kế thừa sau fork()
static int gAckLossPercent = 0;

/** Thống kê một lần nhận file, in ra sau khi hoàn tất. */
typedef struct {
    uint32_t duplicate;         /* Chunk đã nhận trước đó (trùng) */
    uint32_t outOfOrder;        /* Chunk đến sai thứ tự, được đệm chờ */
    uint32_t badCrc;            /* Khung hỏng CRC, bị loại */
    uint32_t outsideWindow;     /* Chunk nằm ngoài cửa sổ nhận, bị loại */
    uint32_t acksSent;
    uint32_t acksDropped;       /* ACK bị bỏ do giả lập mất gói */
    uint32_t peakBuffered;      /* Số chunk đệm nhiều nhất cùng lúc */
    uint32_t zeroWindowCount;   /* Số lần ACK công bố cửa sổ = 0 */
} ReceiveStats;

/**
 * @brief In hướng dẫn sử dụng dòng lệnh khi tham số không hợp lệ.
 * @param[in] programName Tên chương trình (argv[0]).
 */
static void printUsage(const char *programName)
{
    fprintf(stderr, "Usage: %s PortNumber [AckLoss%%]\n", programName);
    fprintf(stderr, "Example: %s 5500\n", programName);
}

/**
 * @brief Chuyển chuỗi sang số nguyên trong dải [minValue, maxValue].
 * Kiểm tra nghiêm ngặt từng ký tự phải là chữ số trước khi gọi strtol() để
 * tránh trường hợp strtol() âm thầm chấp nhận chuỗi như "80abc" thành 80.
 * @param[in] text Chuỗi cần chuyển.
 * @param[in] minValue Giá trị nhỏ nhất được chấp nhận.
 * @param[in] maxValue Giá trị lớn nhất được chấp nhận.
 * @return Giá trị hợp lệ, hoặc -1 nếu không hợp lệ.
 */
static int parseIntInRange(const char *text, int minValue, int maxValue)
{
    if (text == NULL || *text == '\0')
        return -1;
    for (const char *ch = text; *ch; ch++)
        if (!isdigit((unsigned char)*ch))
            return -1;
    if (strlen(text) > 5)
        return -1;
    long value = strtol(text, NULL, 10);
    if (value < minValue || value > maxValue)
        return -1;
    return (int)value;
}

/**
 * @brief Bộ xử lý tín hiệu SIGCHLD dọn dẹp các tiến trình con đã kết thúc (reap zombies).
 * Sử dụng waitpid() với cờ WNOHANG để không làm chặn tiến trình cha đang đợi kết nối ở accept().
 * @param[in] signalNumber Số hiệu tín hiệu (không dùng).
 */
static void sigchldHandler(int signalNumber)
{
    (void)signalNumber;
    int savedErrno = errno;   // Lưu errno vì waitpid() có thể ghi đè errno của hàm bị ngắt
    while (waitpid(-1, NULL, WNOHANG) > 0)
        ;
    errno = savedErrno;       // Khôi phục lại errno ban đầu
}

/**
 * @brief Kiểm tra xem một chuỗi có hoàn toàn là ký tự chữ và số hay không (alphanumeric).
 * @param[in] text Chuỗi cần kiểm tra.
 * @param[in] length Số byte của chuỗi.
 * @return 1 nếu tất cả ký tự là chữ/số và độ dài > 0, ngược lại trả về 0.
 */
static int isAlnumString(const char *text, size_t length)
{
    if (length == 0)
        return 0;
    for (size_t i = 0; i < length; i++) {
        unsigned char ch = (unsigned char)text[i];
        if (!((ch >= 'a' && ch <= 'z') || (ch >= 'A' && ch <= 'Z') || (ch >= '0' && ch <= '9')))
            return 0;
    }
    return 1;
}

/**
 * @brief Gửi khung ERR chứa thông báo lỗi (không kèm ký tự kết thúc).
 * @param[in] connectionSocket Socket kết nối với client.
 * @param[in] message Nội dung thông báo.
 * @return 0 nếu gửi thành công, -1 nếu lỗi socket.
 */
static int sendError(int connectionSocket, const char *message)
{
    return send_frame(connectionSocket, T_ERR, 0, 0, message, (uint32_t)strlen(message));
}

// ------------------------------------------------------------------
// Mode 1: Xử lý chuỗi (khung STR)
// ------------------------------------------------------------------

/**
 * @brief Xử lý một khung STR: kiểm tra chuỗi, băm MD5 và trả về 2 khung LETTERS, DIGITS.
 * @param[in] connectionSocket Socket kết nối với client.
 * @param[in] clientTag Nhãn định danh IP:Port của client để in log.
 * @param[in] receivedString Payload của khung (đã được recv_frame kết thúc bằng '\0').
 * @param[in] stringLength Số byte của chuỗi.
 * @return 0 nếu phiên làm việc có thể tiếp tục, -1 nếu gặp lỗi socket cần đóng kết nối.
 */
static int handleString(int connectionSocket, const char *clientTag,
                        const char *receivedString, uint32_t stringLength)
{
    // In chuỗi ra màn hình server, thay ký tự điều khiển để tránh làm hỏng hiển thị terminal
    printf("%s Received string: \"", clientTag);
    for (uint32_t i = 0; i < stringLength; i++) {
        unsigned char ch = (unsigned char)receivedString[i];
        putchar((ch < 0x20 || ch == 0x7f) ? '?' : ch);
    }
    printf("\"\n");

    if (stringLength > MAX_STR) {
        printf("    -> %s. Error message sent.\n", ERR_STR_TOO_LONG);
        return sendError(connectionSocket, ERR_STR_TOO_LONG);
    }

    // Lỗi dữ liệu không làm đóng kết nối, client có thể gửi tiếp
    if (!isAlnumString(receivedString, stringLength)) {
        printf("    -> %s. Error message sent.\n", ERR_NON_ALNUM);
        return sendError(connectionSocket, ERR_NON_ALNUM);
    }

    // Tính mã băm MD5 và phân tách thành 2 chuỗi: chỉ chứa chữ cái và chỉ chứa chữ số
    char md5Hex[33], lettersOnly[33], digitsOnly[33];
    md5_buf_hex(receivedString, stringLength, md5Hex);
    split_md5(md5Hex, lettersOnly, digitsOnly);

    printf("    MD5          : %s\n", md5Hex);
    printf("    Letters      : %s\n", lettersOnly);
    printf("    Digits       : %s\n", digitsOnly);

    // Gửi 2 lần riêng biệt: chuỗi chữ cái trước, chuỗi chữ số sau
    if (send_frame(connectionSocket, T_LETTERS, 0, 0, lettersOnly, (uint32_t)strlen(lettersOnly)) < 0)
        return -1;
    return send_frame(connectionSocket, T_DIGITS, 0, 0, digitsOnly, (uint32_t)strlen(digitsOnly));
}

// ------------------------------------------------------------------
// Mode 2: Nhận file (khung FBEGIN / DATA / PROBE / FEND)
// ------------------------------------------------------------------

/**
 * @brief Kiểm tra tên file client gửi lên.
 * Từ chối thay vì làm sạch: tên chứa '/', '\\' hay byte 0, hoặc là "." / "..",
 * có thể dẫn tới ghi file ra ngoài thư mục RECEIVED_FILES_DIR (path traversal).
 * @param[in] name Tên file do client gửi.
 * @param[in] nameLength Độ dài tên file.
 * @return 1 nếu hợp lệ, 0 nếu không.
 */
static int isValidFileName(const char *name, size_t nameLength)
{
    if (nameLength < 1 || nameLength > MAX_NAME)
        return 0;
    if (memchr(name, '/', nameLength) || memchr(name, '\\', nameLength) || memchr(name, '\0', nameLength))
        return 0;
    if ((nameLength == 1 && name[0] == '.') || (nameLength == 2 && name[0] == '.' && name[1] == '.'))
        return 0;
    return 1;
}

/**
 * @brief Kiểm tra file text theo đề bài: không chứa byte 0.
 * Đọc theo khối và dừng ngay khi gặp byte 0 để không đọc cả file lớn vô ích.
 * @param[in] path Đường dẫn tới file cần kiểm tra.
 * @return 1 nếu là file text, 0 nếu là file nhị phân hoặc không mở được.
 */
static int isTextFile(const char *path)
{
    FILE *filePointer = fopen(path, "rb");
    if (!filePointer)
        return 0;
    unsigned char readBuffer[CHUNK_SIZE];
    size_t bytesRead;
    int isText = 1;
    while (isText && (bytesRead = fread(readBuffer, 1, sizeof(readBuffer), filePointer)) > 0)
        if (memchr(readBuffer, 0, bytesRead))
            isText = 0;
    fclose(filePointer);
    return isText;
}

/**
 * @brief Đọc và in toàn bộ nội dung file text ra terminal của server.
 * @param[in] path Đường dẫn tới file cần in.
 */
static void printFileContent(const char *path)
{
    FILE *filePointer = fopen(path, "rb");
    if (!filePointer)
        return;
    printf("    ----------------------- FILE CONTENT -----------------------\n");
    char readBuffer[CHUNK_SIZE];
    size_t bytesRead;
    char lastByte = '\n';
    while ((bytesRead = fread(readBuffer, 1, sizeof(readBuffer), filePointer)) > 0) {
        fwrite(readBuffer, 1, bytesRead, stdout);
        lastByte = readBuffer[bytesRead - 1];
    }
    if (lastByte != '\n')   // Đảm bảo dòng kết thúc luôn xuống dòng mới
        putchar('\n');
    printf("    ------------------------ END CONTENT -----------------------\n");
    fclose(filePointer);
}

/**
 * @brief Tính số byte của chunk thứ index. Chunk cuối có thể ngắn hơn CHUNK_SIZE.
 * @param[in] index Chỉ số chunk, bắt đầu từ 0.
 * @param[in] fileSize Kích thước toàn bộ file.
 * @return Số byte dữ liệu của chunk đó.
 */
static uint32_t chunkLength(uint32_t index, uint64_t fileSize)
{
    uint64_t remaining = fileSize - (uint64_t)index * CHUNK_SIZE;
    return remaining < CHUNK_SIZE ? (uint32_t)remaining : CHUNK_SIZE;
}

/**
 * @brief Gửi ACK tích lũy, có thể bị bỏ theo xác suất AckLoss% để giả lập mất ACK.
 * @param[in] connectionSocket Socket kết nối với client.
 * @param[in] seq Chỉ số chunk đầu tiên chưa nhận, client dùng để biết cần gửi từ đâu.
 * @param[in] wnd Cửa sổ nhận còn trống công bố cho client.
 * @param[in,out] stats Thống kê của lần nhận file.
 * @param[in] allowLoss 0 với ACK đồng ý nhận file: client chỉ chờ nó 5 giây và không gửi lại FBEGIN.
 * @return 0 nếu thành công (kể cả khi bị bỏ giả lập), -1 nếu lỗi socket.
 */
static int sendAck(int connectionSocket, uint32_t seq, uint16_t wnd,
                   ReceiveStats *stats, int allowLoss)
{
    if (wnd == 0)
        stats->zeroWindowCount++;
    if (allowLoss && chance(gAckLossPercent)) {
        stats->acksDropped++;
        return 0;
    }
    stats->acksSent++;
    return send_frame(connectionSocket, T_ACK, wnd, seq, NULL, 0);
}

/**
 * @brief Xử lý một khung FBEGIN và toàn bộ phiên nhận file theo cửa sổ trượt.
 *
 * Bộ đệm nhận là mảng vòng B = DEFAULT_BUF ô. expected là chunk đầu tiên chưa nhận.
 * Chunk liền mạch được ghi xuống đĩa ngay (MD5 cập nhật dần, không giữ cả file trong
 * bộ nhớ), nên next_write luôn bằng expected và cửa sổ nhận là [expected, expected + B).
 * Chunk sai thứ tự trong cửa sổ được lưu ở ô s mod B chờ lấp lỗ hổng.
 *
 * @param[in] connectionSocket Socket kết nối với client.
 * @param[in] clientTag Nhãn IP:Port của client.
 * @param[in] clientIp Địa chỉ IP client, dùng để đặt tên file lưu.
 * @param[in] clientPort Cổng của client, dùng để đặt tên file lưu.
 * @param[in] payload Payload FBEGIN: 8 byte kích thước (big-endian) + tên file.
 * @param[in] payloadLength Số byte payload.
 * @return 0 nếu phiên làm việc tiếp tục được, -1 nếu kết nối mất hoặc bị huỷ cần đóng.
 */
static int handleFile(int connectionSocket, const char *clientTag, const char *clientIp,
                      int clientPort, const uint8_t *payload, uint32_t payloadLength)
{
    const char *fileName = (const char *)payload + 8;
    size_t nameLength = payloadLength >= 8 ? payloadLength - 8 : 0;
    if (payloadLength < 8 || !isValidFileName(fileName, nameLength)) {
        printf("%s -> %s. Error message sent.\n", clientTag, ERR_INVALID_NAME);
        return sendError(connectionSocket, ERR_INVALID_NAME);
    }

    uint64_t fileSize = get64(payload);
    // seq là uint32 nên số chunk tối đa là UINT32_MAX; file lớn hơn bị từ chối ngay từ đầu
    uint64_t totalChunks64 = (fileSize + CHUNK_SIZE - 1) / CHUNK_SIZE;
    if (totalChunks64 > UINT32_MAX) {
        printf("%s -> Error: File too large. Error message sent.\n", clientTag);
        return sendError(connectionSocket, "Error: File too large");
    }
    uint32_t totalChunks = (uint32_t)totalChunks64;

    // Gắn IP:Port vào tên file để hai client cùng gửi một tên file không ghi đè lên nhau
    char savePath[512];
    snprintf(savePath, sizeof(savePath), RECEIVED_FILES_DIR "/%s_%d_%.255s", clientIp, clientPort, fileName);
    FILE *outputFile = fopen(savePath, "wb");
    if (!outputFile) {
        printf("%s -> Error: cannot create '%s': %s\n", clientTag, savePath, strerror(errno));
        return sendError(connectionSocket, "Error: Cannot create file on server");
    }

    // Bộ đệm vòng B ô, mỗi ô một chunk; slotFilled đánh dấu ô đang giữ chunk chưa ghi xuống đĩa
    static uint8_t ringBuffer[DEFAULT_BUF][CHUNK_SIZE];
    uint8_t slotFilled[DEFAULT_BUF] = {0};

    printf("%s Receiving file: \"%s\" (%llu bytes, %u chunks, buffer %u chunks)\n",
           clientTag, fileName, (unsigned long long)fileSize, totalChunks, DEFAULT_BUF);

    ReceiveStats stats;
    memset(&stats, 0, sizeof(stats));
    md5_t *md5Context = md5_new();
    uint32_t expected = 0, buffered = 0;
    long long lastActivity = now_ms();
    const char *abortReason = NULL;
    int result = -1;
    frame_hdr_t header;
    uint8_t framePayload[MAX_PAYLOAD + 1];   // +1 cho '\0' mà recv_frame() thêm vào

    // ACK seq = 0 đồng ý nhận file và công bố cửa sổ ban đầu = B
    if (sendAck(connectionSocket, 0, DEFAULT_BUF, &stats, 0) < 0) {
        abortReason = "connection lost";
        goto abort_transfer;
    }

    for (;;) {
        // Timeout tính từ khung hợp lệ cuối cùng, không phải từ đầu vòng lặp:
        // chỉ im lặng đủ IDLE_MS mới bỏ giao dịch
        long long waitMs = lastActivity + IDLE_MS - now_ms();
        struct pollfd pollEntry = { .fd = connectionSocket, .events = POLLIN, .revents = 0 };
        int pollResult = poll(&pollEntry, 1, waitMs > 0 ? (int)waitMs : 0);
        if (pollResult < 0) {
            if (errno == EINTR)
                continue;
            perror("poll");
            abortReason = "poll failed";
            goto abort_transfer;
        }
        if (pollResult == 0) {
            printf("%s Transfer timed out (no data for %d s).\n", clientTag, IDLE_MS / 1000);
            goto abort_transfer;
        }

        int frameStatus = recv_frame(connectionSocket, &header, framePayload);
        lastActivity = now_ms();
        if (frameStatus == RF_CRC) {
            stats.badCrc++;     // Loại im lặng, không ACK: client sẽ gửi lại khi hết RTO
            continue;
        }
        if (frameStatus != RF_OK) {
            abortReason = "connection lost";
            goto abort_transfer;
        }

        if (header.type == T_FEND) {
            if (header.seq == totalChunks && expected == totalChunks)
                break;
            abortReason = "FEND before all chunks received";
            sendError(connectionSocket, "Error: Incomplete transfer");
            result = 0;         // Luồng khung vẫn đồng bộ, phiên làm việc tiếp tục
            goto abort_transfer;
        }

        if (header.type == T_DATA) {
            uint32_t seq = header.seq;
            // Độ dài phải khớp đúng với chunk tương ứng, nếu không thì không thể tin các khung sau
            if (seq >= totalChunks || header.len != chunkLength(seq, fileSize)) {
                abortReason = "invalid DATA frame";
                goto abort_transfer;
            }
            uint64_t windowEnd = (uint64_t)expected + DEFAULT_BUF;
            // seq < expected: đã ghi xuống đĩa; ô đã đầy: đã đệm trước đó. Cả hai đều là trùng
            if (seq < expected || (seq < windowEnd && slotFilled[seq % DEFAULT_BUF])) {
                stats.duplicate++;
            } else if (seq >= windowEnd) {
                stats.outsideWindow++;
            } else {
                memcpy(ringBuffer[seq % DEFAULT_BUF], framePayload, header.len);
                slotFilled[seq % DEFAULT_BUF] = 1;
                if (++buffered > stats.peakBuffered)
                    stats.peakBuffered = buffered;
                if (seq != expected)
                    stats.outOfOrder++;
                // Lấp được lỗ hổng thì ghi luôn các chunk liền mạch đã chờ sẵn trong bộ đệm
                while (expected < totalChunks && slotFilled[expected % DEFAULT_BUF]) {
                    uint8_t *slot = ringBuffer[expected % DEFAULT_BUF];
                    uint32_t length = chunkLength(expected, fileSize);
                    if (fwrite(slot, 1, length, outputFile) != length) {
                        perror("fwrite");
                        abortReason = "write error";
                        goto abort_transfer;
                    }
                    md5_update(md5Context, slot, length);
                    slotFilled[expected % DEFAULT_BUF] = 0;
                    buffered--;
                    expected++;
                }
            }
        } else if (header.type != T_PROBE) {
            abortReason = "unexpected frame";
            goto abort_transfer;
        }

        // ACK tích lũy sau mọi khung DATA đúng CRC (kể cả trùng / ngoài cửa sổ) và mỗi PROBE.
        // wnd = next_write + B - expected, mà next_write luôn bằng expected nên wnd = B.
        if (sendAck(connectionSocket, expected, DEFAULT_BUF, &stats, 1) < 0) {
            abortReason = "connection lost";
            goto abort_transfer;
        }
    }

    // fclose() xả bộ đệm stdio nên lỗi ghi đĩa có thể chỉ lộ ra ở đây
    int closeResult = fclose(outputFile);
    outputFile = NULL;
    if (closeResult != 0) {
        perror("fclose");
        abortReason = "write error";
        goto abort_transfer;
    }
    char md5Hex[33];
    md5_final_hex(md5Context, md5Hex);

    printf("%s Received file: \"%s\"\n", clientTag, fileName);
    printf("    Saved at   : %s\n", savePath);
    printf("    File size  : %llu bytes\n", (unsigned long long)fileSize);
    // Chỉ in nội dung file text nhỏ để tránh in file lớn làm treo terminal
    if (fileSize > 0 && fileSize <= TEXT_PRINT_LIMIT && isTextFile(savePath))
        printFileContent(savePath);
    printf("    MD5        : %s\n", md5Hex);
    printf("    Chunks     : %u total, %u duplicate, %u out-of-order, %u bad CRC, %u outside window\n",
           totalChunks, stats.duplicate, stats.outOfOrder, stats.badCrc, stats.outsideWindow);
    printf("    ACKs       : %u sent, %u dropped (simulated)\n", stats.acksSent, stats.acksDropped);
    printf("    Buffer     : %u chunks, peak %u, zero window advertised %u times\n",
           DEFAULT_BUF, stats.peakBuffered, stats.zeroWindowCount);

    // Gửi MD5 để client đối chiếu với MD5 nó tự tính
    return send_frame(connectionSocket, T_FMD5, 0, 0, md5Hex, 32);

abort_transfer:
    // Mọi đường lỗi đều đi qua đây: xóa file dở dang (thiếu chunk) và giải phóng tài nguyên
    if (abortReason)
        printf("%s Transfer aborted at chunk %u/%u: %s.\n", clientTag, expected, totalChunks, abortReason);
    {
        char discard[33];
        md5_final_hex(md5Context, discard);     // Giải phóng ngữ cảnh OpenSSL
    }
    if (outputFile)
        fclose(outputFile);
    unlink(savePath);
    printf("%s Partial file removed.\n", clientTag);
    return result;
}

// ------------------------------------------------------------------
// Phiên làm việc với một Client (chạy độc lập trong tiến trình con fork)
// ------------------------------------------------------------------

/**
 * @brief Phục vụ một client từ lúc kết nối đến lúc ngắt, chạy trong tiến trình con.
 * @param[in] connectionSocket Socket kết nối với client; hàm đóng socket khi kết thúc.
 * @param[in] clientAddress Địa chỉ của client, dùng để in log.
 */
static void serveClient(int connectionSocket, const struct sockaddr_in *clientAddress)
{
    char clientIp[INET_ADDRSTRLEN];
    inet_ntop(AF_INET, &clientAddress->sin_addr, clientIp, sizeof(clientIp));
    int clientPort = ntohs(clientAddress->sin_port);

    char clientTag[64];
    snprintf(clientTag, sizeof(clientTag), "[%s:%d]", clientIp, clientPort);
    printf("%s Client connected.\n", clientTag);

    uint8_t payload[MAX_PAYLOAD + 1];   // +1 cho '\0' mà recv_frame() thêm vào
    frame_hdr_t header;
    for (;;) {
        int frameStatus = recv_frame(connectionSocket, &header, payload);
        if (frameStatus == RF_CRC)
            continue;           // Khung hỏng ngoài phiên truyền file: bỏ qua, luồng vẫn đồng bộ
        if (frameStatus == RF_PROTO)
            printf("%s Protocol error: frame length %u exceeds %d.\n", clientTag, header.len, MAX_PAYLOAD);
        if (frameStatus != RF_OK)
            break;              // Client ngắt kết nối hoặc lỗi giao thức

        int result = 0;
        if (header.type == T_STR) {
            result = handleString(connectionSocket, clientTag, (const char *)payload, header.len);
        } else if (header.type == T_FBEGIN) {
            result = handleFile(connectionSocket, clientTag, clientIp, clientPort, payload, header.len);
        } else if (header.type == T_DATA || header.type == T_PROBE) {
            continue;           // Khung trễ của phiên truyền file trước: bỏ qua
        } else {
            printf("%s Unknown request.\n", clientTag);
            result = sendError(connectionSocket, "Error: Unknown request");
        }
        if (result < 0)
            break;
    }

    printf("%s Client disconnected.\n", clientTag);
    close(connectionSocket);
}

/**
 * @brief Điểm vào của server: đọc tham số, tạo socket lắng nghe và vòng lặp accept().
 * @param[in] argc Số tham số dòng lệnh.
 * @param[in] argv argv[1] = PortNumber; argv[2] = AckLoss% (tùy chọn).
 * @return 0 khi kết thúc bình thường, 1 nếu tham số hoặc khởi tạo lỗi.
 */
int main(int argc, char *argv[])
{
    // Tắt cơ chế đệm cho stdout để log được xuất ra màn hình ngay lập tức
    setvbuf(stdout, NULL, _IONBF, 0);

    if (argc < 2 || argc > 3) {
        printUsage(argv[0]);
        return 1;
    }
    // Tham số sai dải thì báo lỗi và thoát ngay, không chạy với giá trị mặc định âm thầm
    int serverPort = parseIntInRange(argv[1], 1, 65535);
    if (serverPort < 0) {
        fprintf(stderr, "Error: Invalid port number '%s' (must be 1 - 65535)\n", argv[1]);
        printUsage(argv[0]);
        return 1;
    }
    if (argc > 2 && (gAckLossPercent = parseIntInRange(argv[2], 0, MAX_LOSS_PERCENT)) < 0) {
        fprintf(stderr, "Error: AckLoss%% must be 0 - %d\n", MAX_LOSS_PERCENT);
        return 1;
    }

    // Bỏ qua SIGPIPE: tránh làm crash server khi gửi dữ liệu vào socket mà client đã đóng đột ngột
    signal(SIGPIPE, SIG_IGN);

    // Đăng ký bộ xử lý tín hiệu SIGCHLD tự động thu gom tiến trình con khi kết thúc
    struct sigaction sigchldAction;
    memset(&sigchldAction, 0, sizeof(sigchldAction));
    sigchldAction.sa_handler = sigchldHandler;
    sigemptyset(&sigchldAction.sa_mask);
    sigchldAction.sa_flags = SA_RESTART; // Tự động khởi động lại lời gọi hệ thống bị ngắt bởi tín hiệu
    if (sigaction(SIGCHLD, &sigchldAction, NULL) < 0) {
        perror("sigaction");
        return 1;
    }

    // Tạo thư mục lưu file nhận được; thư mục đã có sẵn (EEXIST) là bình thường
    if (mkdir(RECEIVED_FILES_DIR, 0755) < 0 && errno != EEXIST) {
        perror("mkdir " RECEIVED_FILES_DIR);
        return 1;
    }

    // 1. Tạo listening socket cho giao thức TCP (AF_INET, SOCK_STREAM)
    int listenSocket = socket(AF_INET, SOCK_STREAM, 0);
    if (listenSocket < 0) {
        perror("socket");
        return 1;
    }

    // Cho phép tái sử dụng địa chỉ/cổng ngay lập tức (tránh lỗi "Address already in use" khi vừa tắt server)
    int reuseAddrFlag = 1;
    if (setsockopt(listenSocket, SOL_SOCKET, SO_REUSEADDR, &reuseAddrFlag, sizeof(reuseAddrFlag)) < 0)
        perror("setsockopt SO_REUSEADDR");

    // Cấu hình địa chỉ server: lắng nghe trên tất cả các interface mạng (INADDR_ANY)
    struct sockaddr_in serverAddress;
    memset(&serverAddress, 0, sizeof(serverAddress));
    serverAddress.sin_family = AF_INET;
    serverAddress.sin_addr.s_addr = htonl(INADDR_ANY);
    serverAddress.sin_port = htons((uint16_t)serverPort);   // Chuyển port sang định dạng Network Byte Order (Big-Endian)

    // 2. Gán địa chỉ với socket (bind)
    if (bind(listenSocket, (struct sockaddr *)&serverAddress, sizeof(serverAddress)) < 0) {
        perror("bind");
        close(listenSocket);
        return 1;
    }

    // 3. Chuyển socket sang trạng thái lắng nghe kết nối (listen)
    if (listen(listenSocket, LISTEN_BACKLOG) < 0) {
        perror("listen");
        close(listenSocket);
        return 1;
    }

    printf("TCP server started at port %d. Waiting for clients...\n", serverPort);

    // 4. Vòng lặp chính chấp nhận kết nối từ các client
    for (;;) {
        struct sockaddr_in clientAddress;
        socklen_t clientAddressLen = sizeof(clientAddress);

        // Chờ kết nối mới (accept)
        int connectionSocket = accept(listenSocket, (struct sockaddr *)&clientAddress, &clientAddressLen);
        if (connectionSocket < 0) {
            if (errno == EINTR)
                continue;
            perror("accept");   // Lỗi accept không làm dừng server, chờ kết nối tiếp theo
            continue;
        }

        // Tạo tiến trình con phục vụ riêng cho client vừa kết nối
        pid_t childPid = fork();
        if (childPid < 0) {
            perror("fork");
            close(connectionSocket);
            continue;
        }

        if (childPid == 0) {
            // Tiến trình con: chỉ cần connectionSocket để trao đổi, đóng listenSocket
            close(listenSocket);
            // Mỗi con gieo hạt riêng, nếu không mọi con sẽ bỏ ACK theo cùng một dãy ngẫu nhiên
            srand((unsigned)time(NULL) ^ (unsigned)getpid());
            // ACK chỉ dài 16 byte: tắt Nagle để ACK không bị gom lại và đến trễ
            int noDelayFlag = 1;
            if (setsockopt(connectionSocket, IPPROTO_TCP, TCP_NODELAY, &noDelayFlag, sizeof(noDelayFlag)) < 0)
                perror("setsockopt TCP_NODELAY");
            serveClient(connectionSocket, &clientAddress);
            // _exit() thay vì exit(): không chạy lại việc flush stdio và atexit đã kế thừa từ tiến trình cha
            _exit(0);
        }

        // Tiến trình cha: bàn giao socket cho tiến trình con rồi đóng descriptor ở cha,
        // quay lại ngay lập tức vòng lặp accept() để sẵn sàng đón client tiếp theo.
        close(connectionSocket);
    }

    close(listenSocket);
    return 0;
}
