// HW7 - IT4062: TCP Client truyền file lớn tin cậy
//   MENU: 1. Gửi chuỗi bất kỳ   2. Gửi nội dung file   3. Thoát
//   Mode 1 (STR): Nhập và gửi chuỗi liên tục cho đến khi người dùng nhập dòng trống.
//                 Nhận khung LETTERS/DIGITS từ server, tự băm MD5 phía client để đối chiếu.
//   Mode 2 (FILE): Kiểm tra file (tồn tại, file thông thường, mở được), không giới hạn dung lượng.
//                 Cắt file thành chunk 4096 byte, gửi theo cửa sổ trượt: ACK tích lũy,
//                 truyền lại khi hết RTO (nhân đôi) hoặc nhận 3 ACK trùng, dừng và gửi
//                 PROBE khi cửa sổ nhận của server bằng 0. Cuối cùng so MD5 với server.
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include <errno.h>
#include <ctype.h>
#include <fcntl.h>
#include <poll.h>
#include <signal.h>
#include <time.h>
#include <unistd.h>
#include <sys/types.h>
#include <sys/stat.h>
#include <sys/socket.h>
#include <netinet/in.h>
#include <netinet/tcp.h>
#include <arpa/inet.h>

#include "proto.h"

#define INPUT_SIZE          4096            /* Bộ đệm nhập; lớn hơn MAX_STR để xâu quá dài được đọc hết và báo lỗi */
// Giới hạn để vẫn còn ít nhất một phần khung đến được server; ở 100% thì không truyền được
#define MAX_LOSS_PERCENT    90
#define FBEGIN_TIMEOUT_MS   5000    // Thời gian tối đa chờ ACK/ERR cho FBEGIN, hết giờ thì coi server không phản hồi
#define FAST_RETX_DUPS      3       // Số ACK trùng kích hoạt truyền lại nhanh (như TCP)

// Biến toàn cục lưu descriptor kết nối TCP tới server trong suốt phiên làm việc;
// cần toàn cục để các hàm thoát chương trình đóng được socket
static int gServerSocket = -1;
// Tỷ lệ (%) giả lập mất khung DATA và hỏng byte, đặt từ tham số dòng lệnh để kiểm thử truyền lại
static int gLossPercent = 0;
static int gCorruptPercent = 0;

/** Thống kê một lần gửi file. */
typedef struct {
    uint32_t transmissions;         /* Tổng số lần gửi khung DATA, gồm cả gửi lại và khung bị giả lập mất */
    uint32_t timeoutRetransmits;    /* Gửi lại do hết RTO */
    uint32_t fastRetransmits;       /* Gửi lại do nhận đủ ACK trùng */
    uint32_t dropped;               /* Số lần bị giả lập mất khung */
    uint32_t corrupted;             /* Số lần bị giả lập hỏng byte */
    uint32_t probes;                /* Số khung PROBE đã gửi */
} SendStats;

/**
 * @brief In hướng dẫn sử dụng dòng lệnh khi tham số không hợp lệ.
 * @param[in] programName Tên chương trình (argv[0]).
 */
static void printUsage(const char *programName)
{
    fprintf(stderr, "Usage: %s IPAddress PortNumber [Loss%%] [Corrupt%%]\n", programName);
    fprintf(stderr, "Example: %s 127.0.0.1 5500\n", programName);
}

/**
 * @brief Chuyển chuỗi sang số nguyên trong dải [minValue, maxValue].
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
 * @brief Đóng socket và thoát chương trình bình thường (mã thoát 0).
 */
static void exitCleanly(void)
{
    if (gServerSocket >= 0)
        close(gServerSocket);
    printf("Connection closed. Goodbye!\n");
    exit(0);
}

/**
 * @brief Thoát chương trình khi mất kết nối đột ngột với server (mã thoát 1).
 */
static void exitOnLostConnection(void)
{
    printf("Error: Lost connection to server.\n");
    if (gServerSocket >= 0)
        close(gServerSocket);
    exit(1);
}

/**
 * @brief Đọc một dòng từ stdin và bỏ các ký tự xuống dòng '\n', '\r' ở cuối.
 *
 * Nếu dòng dài hơn bufferSize, phần dư được đọc xả hết để không ảnh hưởng đến lần nhập lệnh tiếp theo.
 * @param[out] lineOut Bộ đệm nhận kết quả.
 * @param[in] bufferSize Kích thước tối đa của bộ đệm.
 * @return Độ dài chuỗi đọc được, hoặc -1 nếu gặp EOF (Ctrl+D / Ctrl+Z).
 */
static int readLine(char *lineOut, size_t bufferSize)
{
    if (fgets(lineOut, (int)bufferSize, stdin) == NULL)
        return -1;
    size_t length = strlen(lineOut);
    if (length > 0 && lineOut[length - 1] == '\n') {
        lineOut[--length] = '\0';
    } else if (!feof(stdin)) {
        // Đọc xả hết các ký tự còn lại trên cùng một dòng trong stdin
        int ch;
        while ((ch = getc(stdin)) != EOF && ch != '\n')
            ;
    }
    if (length > 0 && lineOut[length - 1] == '\r')
        lineOut[--length] = '\0';
    return (int)length;
}

/**
 * @brief Hiển thị menu chức năng chính của chương trình.
 */
static void printMenu(void)
{
    printf("\nMENU\n");
    printf("-----------------------------------\n");
    printf("1. Send any string\n");
    printf("2. Send file content\n");
    printf("3. Exit\n");
    printf("Your choice: ");
    fflush(stdout);
}

/**
 * @brief Nhận một khung phản hồi, bỏ qua các ACK trễ còn sót của phiên truyền file.
 *
 * ACK của một lần truyền file có thể đến sau khi phiên đã kết thúc, nên phải bỏ qua
 * để không nhầm chúng là phản hồi của lệnh hiện tại. Thoát chương trình nếu mất kết nối.
 * @param[out] header Header của khung phản hồi.
 * @param[out] payload Payload của khung phản hồi, phải có ít nhất MAX_PAYLOAD + 1 byte.
 */
static void recvReplyFrame(frame_hdr_t *header, uint8_t *payload)
{
    int frameStatus;
    do {
        frameStatus = recv_frame(gServerSocket, header, payload);
    } while (frameStatus == RF_OK && header->type == T_ACK);
    if (frameStatus != RF_OK)
        exitOnLostConnection();
}

// ------------------------------------------------------------------
// Chức năng 1: Gửi chuỗi ký tự (Mode 1)
// ------------------------------------------------------------------

/**
 * @brief Chức năng 1: gửi các xâu do người dùng nhập đến khi nhập dòng trống.
 *
 * Server băm MD5 rồi trả về LETTERS/DIGITS (hoặc ERR). Client tự băm lại xâu đã gửi
 * để kiểm tra server tính đúng, không tin mù kết quả trả về.
 */
static void handleSendString(void)
{
    char userInput[INPUT_SIZE];
    // +1 cho '\0' mà recv_frame() thêm vào, để in trực tiếp như chuỗi C
    uint8_t lettersReply[MAX_PAYLOAD + 1], digitsReply[MAX_PAYLOAD + 1];
    frame_hdr_t header;

    for (;;) {
        printf("Enter string: ");
        fflush(stdout);
        int inputLength = readLine(userInput, sizeof(userInput));
        if (inputLength < 0)
            exitCleanly();          // Gặp EOF (Ctrl+D / Ctrl+Z)
        if (inputLength == 0)
            return;                 // Nhập dòng trống: kết thúc chức năng 1, quay lại MENU
        // Kiểm tra cục bộ để không gửi xâu mà server chắc chắn từ chối
        if (inputLength > MAX_STR) {
            printf("Error: String too long (max %d characters)\n", MAX_STR);
            continue;
        }

        if (send_frame(gServerSocket, T_STR, 0, 0, userInput, (uint32_t)inputLength) < 0)
            exitOnLostConnection();

        // Phản hồi thứ nhất: khung ERR hoặc khung LETTERS
        recvReplyFrame(&header, lettersReply);
        if (header.type == T_ERR) {
            printf("%s\n", (char *)lettersReply);
            continue;
        }

        // Nếu chuỗi hợp lệ, server sẽ gửi tiếp khung thứ hai: chuỗi các chữ số
        recvReplyFrame(&header, digitsReply);

        printf("Letters: %s\n", (char *)lettersReply);
        printf("Digits : %s\n", (char *)digitsReply);

        // Tự kiểm tra độc lập phía client: tính lại MD5 của chuỗi nhập vào và so sánh kết quả
        char md5Hex[33], lettersOnly[33], digitsOnly[33];
        md5_buf_hex(userInput, (size_t)inputLength, md5Hex);
        split_md5(md5Hex, lettersOnly, digitsOnly);
        int isMatch = strcmp(lettersOnly, (char *)lettersReply) == 0
                      && strcmp(digitsOnly, (char *)digitsReply) == 0;
        printf("Check  : %s\n", isMatch ? "Match" : "Mismatch");
    }
}

// ------------------------------------------------------------------
// Chức năng 2: Gửi nội dung file (Mode 2)
// ------------------------------------------------------------------

/**
 * @brief Cắt bỏ khoảng trắng ở đầu và cuối chuỗi (trim), sửa chuỗi tại chỗ.
 * @param[in,out] text Chuỗi cần cắt khoảng trắng.
 */
static void trimWhitespace(char *text)
{
    size_t length = strlen(text);
    while (length > 0 && isspace((unsigned char)text[length - 1]))
        text[--length] = '\0';
    size_t start = 0;
    while (text[start] && isspace((unsigned char)text[start]))
        start++;
    if (start > 0)
        memmove(text, text + start, length - start + 1);   // Dịch chuỗi về đầu buffer (vùng nhớ chồng lấn)
}

/**
 * @brief Đọc chunk thứ index bằng pread() rồi gửi trong một khung DATA.
 *
 * Không lưu chunk đã gửi trong bộ nhớ: mỗi lần (gửi lại) đều đọc lại từ file,
 * nhờ vậy bộ nhớ client không tăng theo kích thước file.
 * Giả lập lỗi: Loss% bỏ hẳn lần gửi, Corrupt% đổi một byte payload sau khi đã tính CRC.
 * Cả hai trường hợp vẫn được tính là một lần truyền.
 * @param[in] fileFd File descriptor của file đang gửi.
 * @param[in] index Chỉ số chunk cần gửi.
 * @param[in] fileSize Kích thước toàn bộ file.
 * @param[in,out] stats Thống kê của lần gửi file.
 * @return 0 nếu thành công, -1 nếu lỗi đọc file hoặc lỗi socket.
 */
static int sendDataChunk(int fileFd, uint32_t index, uint64_t fileSize, SendStats *stats)
{
    uint8_t frame[HDR_LEN + MAX_PAYLOAD];
    uint64_t offset = (uint64_t)index * CHUNK_SIZE;
    // Chunk cuối có thể ngắn hơn CHUNK_SIZE
    size_t length = fileSize - offset < CHUNK_SIZE ? (size_t)(fileSize - offset) : CHUNK_SIZE;

    ssize_t bytesRead;
    do {
        bytesRead = pread(fileFd, frame + HDR_LEN, length, (off_t)offset);
    } while (bytesRead < 0 && errno == EINTR);
    if (bytesRead != (ssize_t)length) {
        if (bytesRead < 0)
            perror("pread");
        else
            fprintf(stderr, "Error: file shrank while sending.\n");
        return -1;
    }

    // CRC tính trên dữ liệu gốc trước khi giả lập hỏng, nên server phát hiện được khung hỏng qua CRC
    size_t frameLength = build_frame(frame, T_DATA, 0, index, frame + HDR_LEN, (uint32_t)length);
    stats->transmissions++;
    if (chance(gLossPercent)) {
        stats->dropped++;
        return 0;
    }
    if (length > 0 && chance(gCorruptPercent)) {
        frame[HDR_LEN + (size_t)rand() % length] ^= 0xFF;
        stats->corrupted++;
    }
    return send_all(gServerSocket, frame, frameLength) < 0 ? -1 : 0;
}

/**
 * @brief Truyền toàn bộ chunk theo cửa sổ trượt (mục 3.3 đề bài).
 *
 * base: chunk đầu tiên chưa được ACK; next: chunk kế tiếp sẽ gửi lần đầu;
 * edge = seq + wnd của ACK mới nhất. Chunk next được gửi khi next < edge và
 * next < base + MAX_INFLIGHT. Một đồng hồ RTO duy nhất gắn với chunk base.
 * Mọi thời gian chờ là một lời gọi poll() với timeout = hẹn giờ gần nhất - hiện tại.
 *
 * @param[in] fileFd File descriptor của file đang gửi.
 * @param[in] fileSize Kích thước toàn bộ file.
 * @param[in] totalChunks Tổng số chunk cần gửi.
 * @param[in] initialWnd Cửa sổ server công bố trong ACK của FBEGIN.
 * @param[in,out] stats Thống kê của lần gửi file.
 * @return 0 nếu mọi chunk đã được ACK, -1 nếu lỗi (đã in thông báo).
 */
static int sendChunksWithWindow(int fileFd, uint64_t fileSize, uint32_t totalChunks,
                                uint16_t initialWnd, SendStats *stats)
{
    uint8_t payload[MAX_PAYLOAD + 1];
    frame_hdr_t header;
    uint32_t base = 0, next = 0;
    uint64_t edge = initialWnd;     // 64 bit: seq + wnd có thể vượt uint32 với file rất lớn
    int rtoMs = RTO_INIT_MS;
    long long rtoDeadline = 0, probeDeadline = 0;
    int duplicateAcks = 0;

    while (base < totalChunks) {
        while (next < totalChunks && next < edge && (uint64_t)next < (uint64_t)base + MAX_INFLIGHT) {
            if (sendDataChunk(fileFd, next, fileSize, stats) < 0)
                return -1;
            if (base == next)       // Chunk chưa ACK đầu tiên: khởi động đồng hồ RTO
                rtoDeadline = now_ms() + rtoMs;
            next++;
        }

        // Cửa sổ 0: không còn chunk chờ ACK mà vẫn không được gửi thêm -> chỉ còn cách PROBE
        int zeroWindow = (base == next && next >= edge);
        if (!zeroWindow)
            probeDeadline = 0;
        else if (probeDeadline == 0)
            probeDeadline = now_ms() + PERSIST_MS;

        long long deadline = zeroWindow ? probeDeadline : rtoDeadline;
        long long now = now_ms();
        struct pollfd pollEntry = { .fd = gServerSocket, .events = POLLIN, .revents = 0 };
        int pollResult = poll(&pollEntry, 1, deadline > now ? (int)(deadline - now) : 0);
        if (pollResult < 0) {
            if (errno == EINTR)
                continue;
            perror("poll");
            return -1;
        }

        if (pollResult == 0) {
            now = now_ms();
            if (zeroWindow) {
                if (send_frame(gServerSocket, T_PROBE, 0, 0, NULL, 0) < 0)
                    return -1;
                stats->probes++;
                probeDeadline = now + PERSIST_MS;
            } else {
                // Hết RTO: gửi lại chunk base, nhân đôi RTO (có trần) như TCP
                if (sendDataChunk(fileFd, base, fileSize, stats) < 0)
                    return -1;
                stats->timeoutRetransmits++;
                rtoMs = rtoMs * 2 > RTO_MAX_MS ? RTO_MAX_MS : rtoMs * 2;
                rtoDeadline = now + rtoMs;
                duplicateAcks = 0;
            }
            continue;
        }

        int frameStatus = recv_frame(gServerSocket, &header, payload);
        if (frameStatus != RF_OK)
            return -1;
        // Server báo ERR giữa chừng coi như phiên hỏng: trả -1 để hàm gọi đóng kết nối
        if (header.type == T_ERR) {
            printf("%s\n", (char *)payload);
            return -1;
        }
        if (header.type != T_ACK || header.seq < base || header.seq > next)
            continue;               // ACK cũ (seq < base) hoặc khung không liên quan

        if (header.seq > base) {
            // ACK mới: trượt cửa sổ, đặt lại RTO và khởi động lại đồng hồ cho base mới
            base = header.seq;
            duplicateAcks = 0;
            rtoMs = RTO_INIT_MS;
            if (base < next)
                rtoDeadline = now_ms() + rtoMs;
        } else if (base < next && ++duplicateAcks == FAST_RETX_DUPS) {
            // ACK trùng báo server đang thiếu chunk base dù đã nhận các chunk sau nó
            if (sendDataChunk(fileFd, base, fileSize, stats) < 0)
                return -1;
            stats->fastRetransmits++;
            rtoDeadline = now_ms() + rtoMs;
        }
        edge = (uint64_t)header.seq + header.wnd;
    }
    return 0;
}

/**
 * @brief Chức năng 2: gửi nội dung một file lên server theo giao thức truyền tin cậy.
 *
 * Quy trình: kiểm tra file, tính MD5 cục bộ, gửi FBEGIN, truyền các chunk, gửi FEND,
 * rồi đối chiếu MD5 và in thống kê. Lỗi nhẹ (file không tồn tại, server từ chối file)
 * chỉ in thông báo và quay về menu; mất kết nối thì thoát chương trình.
 */
static void handleSendFile(void)
{
    char filePath[INPUT_SIZE];

    printf("Enter file path: ");
    fflush(stdout);
    if (readLine(filePath, sizeof(filePath)) < 0)
        exitCleanly();
    trimWhitespace(filePath);
    if (filePath[0] == '\0') {
        printf("Empty path, returning to menu.\n");
        return;
    }

    // Kiểm tra thông tin file bằng stat()
    struct stat fileStat;
    if (stat(filePath, &fileStat) < 0) {
        printf("Error: File '%s' not found.\n", filePath);
        return;
    }
    if (!S_ISREG(fileStat.st_mode)) {
        printf("Error: '%s' is not a regular file.\n", filePath);
        return;
    }

    int fileFd = open(filePath, O_RDONLY);
    if (fileFd < 0) {
        printf("Error: Cannot open file '%s' (%s).\n", filePath, strerror(errno));
        return;
    }

    // Lấy tên file gốc (bỏ đường dẫn thư mục phía trước)
    const char *fileBaseName = strrchr(filePath, '/');
    fileBaseName = fileBaseName ? fileBaseName + 1 : filePath;
    uint64_t fileSize = (uint64_t)fileStat.st_size;
    uint32_t totalChunks = (uint32_t)((fileSize + CHUNK_SIZE - 1) / CHUNK_SIZE);

    // MD5 cục bộ: một lượt đọc theo khối, không nạp cả file vào bộ nhớ
    char localMd5Hex[33];
    if (md5_fd_hex(fileFd, localMd5Hex) < 0) {
        printf("Error: Cannot read file '%s' (%s).\n", filePath, strerror(errno));
        close(fileFd);
        return;
    }

    printf("Sending '%s' (%llu bytes, %u chunks of %d bytes)...\n",
           fileBaseName, (unsigned long long)fileSize, totalChunks, CHUNK_SIZE);
    long long startTime = now_ms();

    // FBEGIN: 8 byte kích thước (big-endian, khớp get64() phía server) rồi đến tên file
    uint8_t payload[MAX_PAYLOAD + 1];
    size_t nameLength = strlen(fileBaseName);
    put64(payload, fileSize);
    memcpy(payload + 8, fileBaseName, nameLength);
    if (send_frame(gServerSocket, T_FBEGIN, 0, 0, payload, (uint32_t)(8 + nameLength)) < 0) {
        close(fileFd);
        exitOnLostConnection();
    }

    // Chờ ACK đồng ý (seq = 0) hoặc ERR tối đa 5 giây; client không cài signal handler nên poll không bị EINTR
    struct pollfd pollEntry = { .fd = gServerSocket, .events = POLLIN, .revents = 0 };
    frame_hdr_t header;
    if (poll(&pollEntry, 1, FBEGIN_TIMEOUT_MS) <= 0 || recv_frame(gServerSocket, &header, payload) != RF_OK
        || (header.type != T_ERR && (header.type != T_ACK || header.seq != 0))) {
        printf("Error: No valid reply to FBEGIN within %d s.\n", FBEGIN_TIMEOUT_MS / 1000);
        close(fileFd);
        exitOnLostConnection();
    }
    if (header.type == T_ERR) {     // Server từ chối file (ví dụ tên không hợp lệ), phiên vẫn dùng được
        printf("%s\n", (char *)payload);
        close(fileFd);
        return;
    }

    SendStats stats;
    memset(&stats, 0, sizeof(stats));
    // Lỗi ở đây là mất kết nối hoặc server báo ERR giữa chừng; phiên không thể tiếp tục nên thoát
    if (sendChunksWithWindow(fileFd, fileSize, totalChunks, header.wnd, &stats) < 0) {
        close(fileFd);
        exitOnLostConnection();
    }
    close(fileFd);

    // Mọi chunk đã được ACK: báo kết thúc, server ghi nốt và trả MD5
    if (send_frame(gServerSocket, T_FEND, 0, totalChunks, NULL, 0) < 0)
        exitOnLostConnection();
    recvReplyFrame(&header, payload);
    // Đo đến khi nhận được phản hồi cuối, gồm cả thời gian server ghi nốt các chunk còn trong bộ đệm
    double elapsedSeconds = (now_ms() - startTime) / 1000.0;

    if (header.type == T_ERR) {
        printf("%s\n", (char *)payload);
        return;
    }

    printf("Sent %llu bytes of file '%s' to server.\n", (unsigned long long)fileSize, fileBaseName);
    printf("MD5: %s\n", (char *)payload);
    // So sánh mã băm từ server với mã băm tính độc lập ở client
    printf("Check: %s\n", strcmp((char *)payload, localMd5Hex) == 0 ? "Match" : "Mismatch");

    uint32_t retransmitted = stats.timeoutRetransmits + stats.fastRetransmits;
    // Thông lượng tính theo MB nhị phân (1 MB = 1024 * 1024 byte)
    double throughput = elapsedSeconds > 0 ? fileSize / (1024.0 * 1024.0) / elapsedSeconds : 0.0;
    printf("--- Transfer statistics ---\n");
    printf("Chunks            : %u\n", totalChunks);
    printf("Transmissions     : %u (retransmitted %u: %u timeout, %u fast retransmit)\n",
           stats.transmissions, retransmitted, stats.timeoutRetransmits, stats.fastRetransmits);
    printf("Simulated faults  : %u dropped, %u corrupted\n", stats.dropped, stats.corrupted);
    printf("Zero-window probes: %u\n", stats.probes);
    printf("Elapsed           : %.2f s\n", elapsedSeconds);
    printf("Throughput        : %.2f MB/s\n", throughput);
}

/**
 * @brief Điểm vào của client: đọc tham số, kết nối tới server rồi chạy menu chức năng.
 * @param[in] argc Số tham số dòng lệnh.
 * @param[in] argv argv[1] = IPAddress; argv[2] = PortNumber; argv[3] = Loss% (tùy chọn); argv[4] = Corrupt% (tùy chọn).
 * @return 1 nếu tham số hoặc kết nối lỗi; chương trình chính thoát qua exitCleanly().
 */
int main(int argc, char *argv[])
{
    // Tắt bộ đệm của stdout để dữ liệu in ra màn hình được hiển thị tức thì
    setvbuf(stdout, NULL, _IONBF, 0);

    if (argc < 3 || argc > 5) {
        printUsage(argv[0]);
        return 1;
    }

    // Cấu hình địa chỉ server: IPv4 và Port
    struct sockaddr_in serverAddress;
    memset(&serverAddress, 0, sizeof(serverAddress));
    serverAddress.sin_family = AF_INET;

    // Chuyển đổi địa chỉ IP dạng chuỗi sang nhị phân (chỉ hỗ trợ IPv4, khớp với server)
    if (inet_pton(AF_INET, argv[1], &serverAddress.sin_addr) != 1) {
        fprintf(stderr, "Error: Invalid IPv4 address '%s'\n", argv[1]);
        printUsage(argv[0]);
        return 1;
    }

    int serverPort = parseIntInRange(argv[2], 1, 65535);
    if (serverPort < 0) {
        fprintf(stderr, "Error: Invalid port number '%s' (must be 1 - 65535)\n", argv[2]);
        printUsage(argv[0]);
        return 1;
    }
    serverAddress.sin_port = htons((uint16_t)serverPort);   // Chuyển port sang Network Byte Order (Big-Endian)

    // Hai tham số giả lập lỗi là tùy chọn, mặc định 0 (không giả lập)
    if (argc > 3 && (gLossPercent = parseIntInRange(argv[3], 0, MAX_LOSS_PERCENT)) < 0) {
        fprintf(stderr, "Error: Loss%% must be 0 - %d\n", MAX_LOSS_PERCENT);
        printUsage(argv[0]);
        return 1;
    }
    if (argc > 4 && (gCorruptPercent = parseIntInRange(argv[4], 0, MAX_LOSS_PERCENT)) < 0) {
        fprintf(stderr, "Error: Corrupt%% must be 0 - %d\n", MAX_LOSS_PERCENT);
        printUsage(argv[0]);
        return 1;
    }
    // Gieo hạt riêng cho mỗi lần chạy để các lần giả lập lỗi không lặp lại y hệt nhau
    srand((unsigned)time(NULL) ^ (unsigned)getpid());

    // Bỏ qua SIGPIPE: ngăn tiến trình client bị tắt đột ngột nếu gửi dữ liệu vào socket đã đóng
    signal(SIGPIPE, SIG_IGN);

    // 1. Tạo socket TCP
    gServerSocket = socket(AF_INET, SOCK_STREAM, 0);
    if (gServerSocket < 0) {
        perror("socket");
        return 1;
    }

    // 2. Kết nối tới server (connect)
    if (connect(gServerSocket, (struct sockaddr *)&serverAddress, sizeof(serverAddress)) < 0) {
        perror("connect");
        close(gServerSocket);
        return 1;
    }

    // Khung PROBE/DATA nhỏ cần đi ngay, không để Nagle gom lại chờ ACK của TCP
    int noDelayFlag = 1;
    if (setsockopt(gServerSocket, IPPROTO_TCP, TCP_NODELAY, &noDelayFlag, sizeof(noDelayFlag)) < 0)
        perror("setsockopt TCP_NODELAY");

    // 3. Vòng lặp điều hướng menu chức năng (các thao tác send/recv nằm trong từng chức năng)
    char menuChoice[INPUT_SIZE];
    for (;;) {
        printMenu();
        int choiceLength = readLine(menuChoice, sizeof(menuChoice));
        if (choiceLength < 0)
            exitCleanly();          // EOF: thoát luôn, không cần chờ người dùng chọn mục 3
        trimWhitespace(menuChoice);

        if (strcmp(menuChoice, "1") == 0)
            handleSendString();
        else if (strcmp(menuChoice, "2") == 0)
            handleSendFile();
        else if (strcmp(menuChoice, "3") == 0)
            exitCleanly();
        else
            printf("Invalid choice. Please choose 1, 2, or 3.\n");
    }
}
