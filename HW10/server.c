#include <arpa/inet.h>
#include <ctype.h>
#include <errno.h>
#include <netinet/tcp.h>
#include <poll.h>
#include <signal.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include <sys/socket.h>
#include <sys/stat.h>
#include <unistd.h>
#include "common.h"

#define CLIENT_BUFFER_SIZE 8192  // bộ đệm nhận của mỗi client
#define OUT_BUFFER_SIZE 8192     // hàng đợi phản hồi chưa gửi được của mỗi client
// Một yêu cầu sinh tối đa 2 dòng phản hồi; chỉ xử lý tiếp khi còn đủ chỗ cho chừng đó.
#define OUT_RESERVE (2 * RESPONSE_SIZE)
#define MAX_FDS 4096             // clients[]/pollFds[] đánh chỉ số theo fd
#define POLL_NO_TIMEOUT -1
#define MAX_HEADER_LENGTH 1024   // header tối đa
#define LISTEN_BACKLOG 1024      // đủ lớn để 200 kết nối đồng thời không bị từ chối
#define RECEIVED_DIR "received_files"
#define RECEIVED_DIR_MODE 0755
#define IP_TEXT_SIZE INET_ADDRSTRLEN
#define FILE_NAME_MAX_CHARS 255  // phải khớp với "%255[^\n]" trong sscanf
#define FILE_NAME_SIZE (FILE_NAME_MAX_CHARS + 1)
#define FILE_PATH_SIZE 400

#define STR_PREFIX "STR "
#define STR_PREFIX_LENGTH (sizeof(STR_PREFIX) - 1)
#define FILE_PREFIX "FILE "
#define FILE_PREFIX_LENGTH (sizeof(FILE_PREFIX) - 1)

typedef struct {
    int fd;
    char ip[IP_TEXT_SIZE];
    int port;
    char recvBuffer[CLIENT_BUFFER_SIZE];  // byte đã nhận, chưa xử lý
    int bufferLength;                     // số byte đang có trong recvBuffer
    FILE *receivedFile;                   // khác NULL = đang nhận thân file
    long bytesRemaining;                  // số byte file còn thiếu
    long fileSize;
    char fileName[FILE_NAME_SIZE];
    char filePath[FILE_PATH_SIZE];
    char outBuffer[OUT_BUFFER_SIZE];      // phản hồi chờ gửi (socket có thể đang đầy)
    int outLength;
    int closing;                          // 1 = gửi hết outBuffer rồi đóng
} ClientState;

static ClientState clients[MAX_FDS];     // clients[fd] là client giữ socket fd
// pollFds[fd] ứng với clients[fd]; fd = -1 thì poll() bỏ qua phần tử đó,
// nên gỡ client không cần dồn mảng (tránh bỏ sót client khi đang duyệt).
static struct pollfd pollFds[MAX_FDS];
static int maxFd;

/**
 * @brief Gửi phần đang chờ trong outBuffer, không chặn.
 *
 * MSG_DONTWAIT: client không đọc phản hồi thì socket đầy, send() trả EAGAIN;
 * phần còn lại nằm trong outBuffer chờ POLLOUT thay vì treo cả server.
 * Mỗi lần send() chỉ gửi tới hết một dòng, vì đề yêu cầu xâu chữ và xâu số
 * phải đi bằng hai lần gọi send() riêng biệt.
 *
 * @param[in,out] client Client cần xả outBuffer; outLength giảm theo số byte đã gửi.
 *
 * @return 1 nếu ổn, 0 nếu socket lỗi (cần đóng).
 */
static int flushOutput(ClientState *client) {
    while (client->outLength > 0) {
        const char *lineEnd = memchr(client->outBuffer, '\n', client->outLength);
        int lineLength = lineEnd ? (int)(lineEnd - client->outBuffer) + 1 : client->outLength;
        ssize_t bytesSent = send(client->fd, client->outBuffer, lineLength, MSG_DONTWAIT);
        if (bytesSent < 0) {
            return errno == EAGAIN || errno == EWOULDBLOCK || errno == EINTR;
        }
        // send() có thể chỉ gửi một phần: dồn phần chưa gửi lên đầu.
        memmove(client->outBuffer, client->outBuffer + bytesSent,
                client->outLength - bytesSent);
        client->outLength -= (int)bytesSent;
    }
    return 1;
}

/**
 * @brief Xếp một dòng văn bản (thêm '\n') vào hàng đợi gửi của client.
 *
 * Luôn đủ chỗ vì processBuffer() chỉ xử lý yêu cầu khi còn >= OUT_RESERVE byte trống.
 *
 * @param[in,out] client Client nhận phản hồi; dòng được nối vào cuối outBuffer.
 * @param[in] text Nội dung dòng, không kèm '\n' (hàm tự thêm).
 */
static void sendLine(ClientState *client, const char *text) {
    client->outLength += snprintf(client->outBuffer + client->outLength,
                                  OUT_BUFFER_SIZE - client->outLength, "%s\n", text);
}

/**
 * @brief Gửi thông báo lỗi rồi báo hiệu cần đóng kết nối.
 *
 * @param[in,out] client Client bị lỗi; được đặt closing = 1.
 * @param[in] errorText Thông báo lỗi gửi cho client, dạng "Error: ...".
 *
 * @return Luôn trả 0 để caller viết gọn "return sendErrorAndClose(...)".
 */
static int sendErrorAndClose(ClientState *client, const char *errorText) {
    sendLine(client, errorText);
    printf("[%s:%d] -> %s. Closing connection.\n", client->ip, client->port, errorText);
    // Chưa close() ngay: phải gửi xong thông báo lỗi trước (xem vòng poll trong main).
    client->closing = 1;
    return 0;
}

/**
 * @brief Đóng socket của client, bỏ file nhận dở (nếu có) và gỡ fd khỏi tập theo dõi.
 *
 * @param[in,out] client Client cần đóng; sau hàm này pollFds[client->fd].fd = -1.
 */
static void closeClient(ClientState *client) {
    if (client->receivedFile) {  // đang nhận dở thân file
        // File dở không toàn vẹn, giữ lại sẽ gây hiểu nhầm là đã nhận đủ.
        fclose(client->receivedFile);
        remove(client->filePath);
    }
    printf("[%s:%d] Client disconnected.\n", client->ip, client->port);
    close(client->fd);
    pollFds[client->fd].fd = -1;
}

/**
 * @brief Xóa count byte đầu của bộ đệm (đã xử lý xong), dồn phần còn lại lên đầu.
 *
 * @param[in,out] client Client có recvBuffer cần dọn.
 * @param[in] count Số byte cần bỏ, 0 <= count <= client->bufferLength.
 */
static void discardBytes(ClientState *client, int count) {
    // memmove (không phải memcpy) vì hai vùng nhớ chồng lấn nhau.
    memmove(client->recvBuffer, client->recvBuffer + count, client->bufferLength - count);
    client->bufferLength -= count;
}

/**
 * @brief Kiểm tra file đã lưu có phải văn bản không.
 *
 * Coi là nhị phân nếu có byte '\0' hoặc ký tự điều khiển ngoài khoảng trắng,
 * để không in rác ra màn hình server.
 *
 * @param[in] filePath Đường dẫn file đã lưu trong RECEIVED_DIR.
 *
 * @return 1 nếu là file văn bản, 0 nếu là file nhị phân.
 */
static int isTextFile(const char *filePath) {
    FILE *file = fopen(filePath, "rb");
    int ch;
    int isText = 1;
    while (isText && (ch = fgetc(file)) != EOF) {
        if (ch == 0 || (ch < 32 && !isspace(ch))) {  // NUL/ký tự điều khiển => nhị phân
            isText = 0;
        }
    }
    fclose(file);
    return isText;
}

/**
 * @brief Xử lý một yêu cầu STR: kiểm tra xâu, băm MD5, gửi chữ và số về client.
 *
 * @param[in,out] client Client gửi xâu; phản hồi được xếp vào outBuffer.
 * @param[in] text Nội dung xâu (đã có '\0' ở cuối).
 * @param[in] length Độ dài xâu; length == 0 bị coi là không hợp lệ.
 */
static void handleStringRequest(ClientState *client, const char *text, int length) {
    printf("[%s:%d] Received string: \"%s\"\n", client->ip, client->port, text);
    int isValid = length > 0;
    for (int i = 0; i < length; i++) {
        if (!isalnum((unsigned char)text[i])) {  // chỉ cho phép a-z, A-Z, 0-9
            isValid = 0;
        }
    }
    if (!isValid) {  // báo lỗi cho client nhưng vẫn giữ kết nối
        sendLine(client, "Error: String contains non-alphanumeric characters");
        printf("    -> Error: String contains non-alphanumeric characters.");
        printf(" Error message sent.\n");
        return;
    }
    char md5Hex[MD5_HEX_SIZE];
    char letters[MD5_HEX_SIZE];
    char digits[MD5_HEX_SIZE];
    md5OfString(text, md5Hex);
    splitLettersDigits(md5Hex, letters, digits);
    
    printf("    MD5          : %s\n", md5Hex);
    printf("    Letters      : %s\n", letters);
    printf("    Digits       : %s\n", digits);
    // Hai lần send riêng biệt theo đề; TCP_NODELAY giúp chúng không bị Nagle trì hoãn.
    sendLine(client, letters);
    sendLine(client, digits);
}

/**
 * @brief Đã nhận đủ thân file: đóng file, in thông tin, trả MD5 cho client.
 *
 * @param[in,out] client Client vừa gửi xong file; receivedFile được đặt về NULL.
 */
static void finishFileTransfer(ClientState *client) {
    fclose(client->receivedFile);
    client->receivedFile = NULL;
    char md5Hex[MD5_HEX_SIZE] = "";
    md5OfFile(client->filePath, md5Hex);

    printf("[%s:%d] Received file: \"%s\"\n", client->ip, client->port, client->fileName);
    printf("    Saved at    : %s\n", client->filePath);
    printf("    File size   : %ld bytes\n", client->fileSize);
    
    if (isTextFile(client->filePath)) {  // chỉ in nội dung nếu là file văn bản
        printf("    ----------------------- FILE CONTENT -----------------------\n");
        FILE *file = fopen(client->filePath, "rb");
        int ch;
        while ((ch = fgetc(file)) != EOF) {
            putchar(ch);
        }
        fclose(file);
        printf("\n    ----------------------- END CONTENT ------------------------\n");
    }
    printf("    MD5         : %s\n", md5Hex);
    sendLine(client, md5Hex);
}

/**
 * @brief Xử lý hết những gì đang có trong bộ đệm của client.
 *
 * Là máy trạng thái không chặn: dữ liệu chưa đủ thì quay về poll(), không đứng chờ,
 * để một client gửi dở không làm các client khác bị treo.
 *
 * Dừng sớm khi outBuffer sắp đầy (client không đọc phản hồi); phần còn lại
 * được xử lý tiếp sau khi POLLOUT xả bớt outBuffer.
 *
 * @param[in,out] client Client cần xử lý; recvBuffer được tiêu thụ dần, phản hồi
 *                       xếp vào outBuffer.
 *
 * @return 1 nếu giữ kết nối, 0 nếu phải đóng (khi đó client->closing = 1).
 */
static int processBuffer(ClientState *client) {
    // Lặp vì một lần recv() có thể chứa nhiều yêu cầu dính nhau.
    while (client->bufferLength > 0 && !client->closing
           && OUT_BUFFER_SIZE - client->outLength >= OUT_RESERVE) {
        if (client->receivedFile) {  // còn đang nhận thân file
            // Đang nhận thân file: ghi thẳng xuống đĩa, không giữ cả file trong RAM.
            int chunkSize = client->bufferLength;
            if (chunkSize > client->bytesRemaining) {  // bộ đệm dư byte của yêu cầu sau
                chunkSize = (int)client->bytesRemaining;  // phần dư thuộc yêu cầu kế tiếp
            }
            fwrite(client->recvBuffer, 1, chunkSize, client->receivedFile);
            discardBytes(client, chunkSize);
            client->bytesRemaining -= chunkSize;
            if (client->bytesRemaining == 0) {  // đã đủ thân file
                finishFileTransfer(client);
            }
            continue;
        }

        // Header kết thúc bằng '\n'; chưa thấy thì phải chờ thêm byte.
        int newlinePos = -1;
        for (int i = 0; i < client->bufferLength && newlinePos < 0; i++) {
            if (client->recvBuffer[i] == '\n') {
                newlinePos = i;
            }
        }
        if (newlinePos < 0) {  // chưa thấy '\n': header chưa về đủ
            if (client->bufferLength >= MAX_HEADER_LENGTH) {  // quá dài mà chưa có '\n'
                // Giới hạn độ dài để client không bơm header vô tận làm tràn bộ đệm.
                return sendErrorAndClose(client, "Error: header too long");
            }
            return 1;
        }
        if (newlinePos >= MAX_HEADER_LENGTH) {  // có '\n' nhưng header quá dài
            return sendErrorAndClose(client, "Error: header too long");
        }

        char headerLine[MAX_HEADER_LENGTH + 1];
        memcpy(headerLine, client->recvBuffer, newlinePos);
        headerLine[newlinePos] = 0;
        // Chấp nhận cả "\r\n": client như telnet/netcat gửi kiểu này, và dòng trống
        // "\r\n" giữa các yêu cầu cũng phải được bỏ qua chứ không bị coi là lệnh lạ.
        if (newlinePos > 0 && headerLine[newlinePos - 1] == '\r') {
            headerLine[newlinePos - 1] = 0;
        }

        if (headerLine[0] == 0) {  // dòng trống giữa các yêu cầu: bỏ qua
            discardBytes(client, newlinePos + 1);
            continue;
        }

        if (strncmp(headerLine, STR_PREFIX, STR_PREFIX_LENGTH) == 0) {  // yêu cầu gửi xâu
            long stringLength;
            int parsedChars = 0;
            int fieldsParsed = sscanf(headerLine, "STR %ld%n", &stringLength, &parsedChars);
            int isHeaderValid = fieldsParsed == 1 && headerLine[parsedChars] == 0
                                && stringLength >= 0 && stringLength <= MAX_STRING_LENGTH;
            if (!isHeaderValid) {  // sai cú pháp thì không đồng bộ lại được luồng, nên đóng
                return sendErrorAndClose(client, "Error: invalid STR header");
            }
            if (client->bufferLength < newlinePos + 1 + stringLength) {
                return 1;  // thân xâu chưa về đủ, chờ thêm; header vẫn nằm trong bộ đệm
            }
            char text[MAX_STRING_LENGTH + 1];
            memcpy(text, client->recvBuffer + newlinePos + 1, stringLength);
            text[stringLength] = 0;
            discardBytes(client, newlinePos + 1 + (int)stringLength);
            handleStringRequest(client, text, (int)stringLength);
            continue;
        }

        if (strncmp(headerLine, FILE_PREFIX, FILE_PREFIX_LENGTH) == 0) {  // yêu cầu gửi file
            long declaredSize;
            char fileName[FILE_NAME_SIZE];
            int fieldsParsed = sscanf(headerLine, "FILE %ld %255[^\n]", &declaredSize, fileName);
            // Từ chối ngay ở header nếu >= 10MB: không chờ thân file, tránh bị treo.
            int isHeaderValid = fieldsParsed == 2 && declaredSize >= 0
                                && declaredSize < MAX_FILE_SIZE;
            if (!isHeaderValid) {  // header FILE sai hoặc file >= 10MB
                return sendErrorAndClose(client,
                    "Error: invalid FILE header or file size must be less than 10MB");
            }
            strcpy(client->fileName, fileName);
            snprintf(client->filePath, sizeof client->filePath, RECEIVED_DIR "/%s_%d_%s",
                     client->ip, client->port, fileName);
            client->receivedFile = fopen(client->filePath, "wb");
            if (!client->receivedFile) {  // không tạo được file đích
                return sendErrorAndClose(client, "Error: cannot create file");
            }
            client->fileSize = declaredSize;
            client->bytesRemaining = declaredSize;
            discardBytes(client, newlinePos + 1);
            if (declaredSize == 0) {  // file rỗng: không có thân để chờ
                finishFileTransfer(client);
            }
            continue;
        }

        return sendErrorAndClose(client, "Error: unknown command");
    }
    return 1;
}

/**
 * @brief Nhận một kết nối mới từ listenSocket và đăng ký vào tập theo dõi.
 *
 * @param[in] listenSocket Socket đang listen, poll() vừa báo POLLIN.
 */
static void acceptClient(int listenSocket) {
    struct sockaddr_in clientAddress;
    socklen_t addressLength = sizeof clientAddress;
    int connectionSocket = accept(listenSocket, (struct sockaddr *)&clientAddress,
                                  &addressLength);
    if (connectionSocket < 0) {  // accept lỗi: bỏ qua, vòng poll sau thử lại
        return;
    }
    if (connectionSocket >= MAX_FDS) {
        // clients[]/pollFds[] đánh chỉ số theo fd, vượt MAX_FDS sẽ ghi tràn mảng.
        close(connectionSocket);
        return;
    }
    int enableOption = 1;
    setsockopt(connectionSocket, IPPROTO_TCP, TCP_NODELAY, &enableOption, sizeof enableOption);

    ClientState *client = &clients[connectionSocket];
    memset(client, 0, sizeof *client);
    client->fd = connectionSocket;
    inet_ntop(AF_INET, &clientAddress.sin_addr, client->ip, sizeof client->ip);
    client->port = ntohs(clientAddress.sin_port);
    pollFds[connectionSocket].fd = connectionSocket;
    if (connectionSocket > maxFd) {  // poll() chỉ cần duyệt tới fd lớn nhất
        maxFd = connectionSocket;
    }
    printf("[%s:%d] Client connected.\n", client->ip, client->port);
}

int main(int argc, char *argv[]) {
    if (argc != 2) {  // thiếu hoặc thừa tham số
        fprintf(stderr, "Usage: ./server PortNumber\nExample: ./server 5500\n");
        return 1;
    }
    int port = parsePort(argv[1]);
    if (port < 0) {  // không phải số nguyên 1-65535
        fprintf(stderr, "Error: Invalid port number '%s' (must be %d - %d)\n",
                argv[1], MIN_PORT, MAX_PORT);
        return 1;
    }

    // Khi stdout bị chuyển vào file/pipe, C chuyển sang đệm đầy và log không ra kịp.
    setvbuf(stdout, NULL, _IOLBF, 0);
    // Ghi vào socket đã bị client đóng sẽ gây SIGPIPE làm chết cả server.
    signal(SIGPIPE, SIG_IGN);
    mkdir(RECEIVED_DIR, RECEIVED_DIR_MODE);

    // Bước 1: socket() - tạo socket TCP chỉ để nhận kết nối mới.
    int listenSocket = socket(AF_INET, SOCK_STREAM, 0);
    if (listenSocket < 0) {
        perror("socket");
        return 1;
    }
    // SO_REUSEADDR để chạy lại server ngay mà không vướng EADDRINUSE (TIME_WAIT).
    int enableOption = 1;
    setsockopt(listenSocket, SOL_SOCKET, SO_REUSEADDR, &enableOption, sizeof enableOption);

    // Bước 2: bind() - gắn socket vào cổng; htons/htonl đổi sang network byte order.
    struct sockaddr_in serverAddress = {0};
    serverAddress.sin_family = AF_INET;
    serverAddress.sin_addr.s_addr = htonl(INADDR_ANY);
    serverAddress.sin_port = htons(port);
    if (bind(listenSocket, (struct sockaddr *)&serverAddress, sizeof serverAddress) < 0) {
        perror("bind");
        return 1;
    }

    // Bước 3: listen() - backlog lớn để hàng đợi chứa được nhiều kết nối cùng lúc.
    if (listen(listenSocket, LISTEN_BACKLOG) < 0) {
        perror("listen");
        return 1;
    }
    printf("TCP server started at port %d. Waiting for clients...\n", port);

    for (int fd = 0; fd < MAX_FDS; fd++) {
        pollFds[fd].fd = -1;
    }
    pollFds[listenSocket].fd = listenSocket;
    pollFds[listenSocket].events = POLLIN;
    maxFd = listenSocket;

    while (1) {
        // Tính lại events mỗi vòng: chỉ đọc khi còn chỗ chứa, chỉ chờ POLLOUT khi có
        // phản hồi tồn đọng (POLLOUT gần như luôn sẵn sàng, bật thường trực sẽ làm
        // poll() quay 100% CPU).
        for (int fd = 0; fd <= maxFd; fd++) {
            if (pollFds[fd].fd < 0 || fd == listenSocket) {
                continue;
            }
            ClientState *client = &clients[fd];
            int canRead = !client->closing && client->bufferLength < CLIENT_BUFFER_SIZE
                          && OUT_BUFFER_SIZE - client->outLength >= OUT_RESERVE;
            pollFds[fd].events = (canRead ? POLLIN : 0)
                                 | (client->outLength > 0 ? POLLOUT : 0);
        }

        if (poll(pollFds, maxFd + 1, POLL_NO_TIMEOUT) < 0) {
            if (errno == EINTR) {  // bị signal ngắt, không phải lỗi thật
                continue;
            }
            perror("poll");
            return 1;
        }

        // Bước 4: accept() - chỉ gọi khi listenSocket báo có kết nối mới.
        if (pollFds[listenSocket].revents & POLLIN) {
            acceptClient(listenSocket);
        }

        // Bước 5: recv()/send() - xử lý từng connectionSocket đã sẵn sàng.
        for (int connectionSocket = 0; connectionSocket <= maxFd; connectionSocket++) {
            short revents = pollFds[connectionSocket].revents;
            if (connectionSocket == listenSocket || pollFds[connectionSocket].fd < 0
                || revents == 0) {
                continue;
            }
            ClientState *client = &clients[connectionSocket];
            // POLLERR/POLLNVAL không tự hết: không đóng thì poll() báo lại mãi (100% CPU).
            if (revents & (POLLERR | POLLNVAL)) {
                closeClient(client);
                continue;
            }
            if (revents & (POLLIN | POLLHUP)) {
                // Chỉ recv() một lần, không lặp chờ: chờ thì một client chậm chặn cả server.
                int bytesReceived = recv(connectionSocket,
                                         client->recvBuffer + client->bufferLength,
                                         CLIENT_BUFFER_SIZE - client->bufferLength, 0);
                if (bytesReceived <= 0) {
                    // Bước 6: close() - 0 là client đóng bình thường, <0 là lỗi.
                    closeClient(client);
                    continue;
                }
                client->bufferLength += bytesReceived;
            }
            // Gọi cả khi chỉ có POLLOUT: yêu cầu bị hoãn vì outBuffer đầy giờ xử lý tiếp.
            processBuffer(client);
            if (!flushOutput(client) || (client->closing && client->outLength == 0)) {
                closeClient(client);
            }
        }
    }
}
