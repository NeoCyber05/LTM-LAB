/*
 * server.c - HW11: TCP server dùng select() kết hợp socket non-blocking.
 *
 * Phát triển từ HW9 (giữ nguyên giao thức STR/FILE). Khác biệt chính:
 *   - Mọi socket đặt non-blocking bằng ioctl(FIONBIO): accept/recv/send không bao giờ ngủ.
 *   - accept() và recv() lặp đến khi gặp EWOULDBLOCK trong mỗi lượt select.
 *   - Phản hồi đi qua hàng đợi gửi riêng của từng client; send() gửi thiếu hoặc
 *     EWOULDBLOCK thì giữ phần còn lại và chờ select() báo ghi được.
 *   - select() có timeout IdleSec giây: hết giờ thì đóng mọi socket và thoát mã 0.
 *
 * Chạy: ./server PortNumber [IdleSec]   (IdleSec 1..3600, mặc định 180)
 */
#include <arpa/inet.h>
#include <ctype.h>
#include <errno.h>
#include <netinet/tcp.h>
#include <signal.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include <sys/ioctl.h>
#include <sys/select.h>
#include <sys/socket.h>
#include <sys/stat.h>
#include <unistd.h>

#include "common.h"

#define CLIENT_BUFFER_SIZE 8192  // bộ đệm nhận của mỗi client
#define MAX_HEADER_LENGTH 1024   // header tối đa
#define LISTEN_BACKLOG 1024      // đủ lớn để nhiều kết nối đồng thời không bị từ chối
#define RECEIVED_DIR "received_files"
#define RECEIVED_DIR_MODE 0755
#define IP_TEXT_SIZE INET_ADDRSTRLEN
#define FILE_NAME_MAX_CHARS 255  // phải khớp với "%255[^\n]" trong sscanf
#define FILE_NAME_SIZE (FILE_NAME_MAX_CHARS + 1)
#define FILE_PATH_SIZE 400

#define DEFAULT_IDLE_SECONDS 180
#define MIN_IDLE_SECONDS 1
#define MAX_IDLE_SECONDS 3600
// Client nợ quá nhiều phản hồi (không chịu đọc) thì tạm ngừng đọc yêu cầu mới của nó,
// để bộ nhớ của server không phình vô hạn vì một client xấu.
#define SEND_BACKLOG_LIMIT (64 * 1024)

#define STR_PREFIX "STR "
#define STR_PREFIX_LENGTH (sizeof(STR_PREFIX) - 1)
#define FILE_PREFIX "FILE "
#define FILE_PREFIX_LENGTH (sizeof(FILE_PREFIX) - 1)

/*
 * Trạng thái của một client. Với non-blocking, mọi thao tác có thể dừng giữa chừng
 * nên phải lưu lại cả phần đã nhận chưa xử lý lẫn phần phản hồi chưa gửi được.
 *
 *   sendBuffer: [ đã gửi | chưa gửi ]
 *               0   sendOffset   sendLength
 */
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
    char *sendBuffer;                     // phản hồi chờ gửi (cấp phát động, nới khi cần)
    size_t sendLength;                    // số byte đang có trong sendBuffer
    size_t sendOffset;                    // số byte đầu đã gửi xong
    int isClosing;                        // 1 = đã báo Error: gửi nốt phản hồi rồi đóng
} ClientState;

static ClientState clients[FD_SETSIZE];  // clients[fd] là client giữ socket fd
static fd_set masterFdSet;               // các connectionSocket đang mở
static int maxFd;

/**
 * @brief Chuyển socket sang chế độ non-blocking bằng ioctl(FIONBIO).
 *
 * Sau đó accept/recv/send không chặn nữa mà trả -1 với errno EWOULDBLOCK (= EAGAIN
 * trên Linux) khi chưa sẵn sàng; nơi gọi phải coi đó là "thử lại sau", không phải lỗi.
 *
 * @return 0 nếu thành công, -1 nếu lỗi.
 */
static int setNonBlocking(int socketFd) {
    int enableNonBlocking = 1;
    return ioctl(socketFd, FIONBIO, &enableNonBlocking);
}

/** @brief errno vừa rồi chỉ là "chưa sẵn sàng" (thử lại ở lượt select sau)? */
static int isWouldBlock(void) {
    // POSIX cho phép trả một trong hai hằng; EINTR (bị signal ngắt) cũng xử lý như vậy.
    return errno == EWOULDBLOCK || errno == EAGAIN || errno == EINTR;
}

/**
 * @brief Đưa một dòng phản hồi (thêm '\n') vào hàng đợi gửi của client.
 *
 * Không gọi send() ở đây: chỉ gửi khi select() báo socket ghi được, nhờ vậy một client
 * không đọc phản hồi không bao giờ làm server phải chờ, và thứ tự phản hồi được giữ nguyên.
 */
static void queueLine(ClientState *client, const char *text) {
    size_t textLength = strlen(text);
    // Dồn phần chưa gửi lên đầu để bộ đệm không phình mãi khi client đọc chậm.
    // memmove (không phải memcpy) vì hai vùng nhớ chồng lấn nhau.
    if (client->sendOffset > 0) {
        memmove(client->sendBuffer, client->sendBuffer + client->sendOffset,
                client->sendLength - client->sendOffset);
        client->sendLength -= client->sendOffset;
        client->sendOffset = 0;
    }

    char *grownBuffer = realloc(client->sendBuffer, client->sendLength + textLength + 1);
    if (!grownBuffer) {  // hết bộ nhớ: không thể phục vụ tiếp một cách đúng đắn
        perror("realloc");
        exit(1);
    }
    client->sendBuffer = grownBuffer;
    memcpy(grownBuffer + client->sendLength, text, textLength);
    grownBuffer[client->sendLength + textLength] = '\n';
    client->sendLength += textLength + 1;
}

/**
 * @brief select() báo socket ghi được: gửi phần phản hồi còn nợ.
 *
 * send() có thể gửi thiếu (bộ đệm gửi của kernel còn ít chỗ) nên lặp để gửi tiếp.
 * Khi gặp EWOULDBLOCK thì dừng NGAY, không gọi send() quay vòng (tốn 100% CPU):
 * phần còn lại vẫn nằm trong hàng đợi, fd vẫn ở tập ghi của select() vòng sau.
 *
 * @return 1 nếu giữ kết nối, 0 nếu phải đóng (lỗi gửi, hoặc đã gửi xong Error).
 */
static int flushSendBuffer(ClientState *client) {
    while (client->sendOffset < client->sendLength) {
        ssize_t bytesSent = send(client->fd, client->sendBuffer + client->sendOffset,
                                 client->sendLength - client->sendOffset, 0);
        if (bytesSent < 0) {
            return isWouldBlock();  // lỗi thật (vd ECONNRESET, EPIPE) thì đóng
        }
        client->sendOffset += bytesSent;
    }
    client->sendOffset = client->sendLength = 0;
    return !client->isClosing;  // Error đã tới tay client: giờ mới đóng
}

/**
 * @brief Đưa thông báo lỗi vào hàng đợi và đánh dấu đóng kết nối sau khi gửi xong.
 *
 * Không close() ngay vì Error có thể chưa gửi được (phía trước còn phản hồi đang chờ).
 *
 * @return Luôn trả 0 để caller viết gọn "return sendErrorAndClose(...)".
 */
static int sendErrorAndClose(ClientState *client, const char *errorText) {
    queueLine(client, errorText);
    client->isClosing = 1;
    printf("[%s:%d] -> %s. Closing connection.\n", client->ip, client->port, errorText);
    return 0;
}

/** @brief Đóng socket của client, bỏ file nhận dở (nếu có) và gỡ fd khỏi tập theo dõi. */
static void closeClient(ClientState *client) {
    if (client->receivedFile) {  // đang nhận dở thân file
        // File dở không toàn vẹn, giữ lại sẽ gây hiểu nhầm là đã nhận đủ.
        fclose(client->receivedFile);
        remove(client->filePath);
    }
    free(client->sendBuffer);
    printf("[%s:%d] Client disconnected.\n", client->ip, client->port);
    close(client->fd);
    // Bắt buộc FD_CLR: để fd đã đóng trong tập thì select() trả lỗi EBADF.
    FD_CLR(client->fd, &masterFdSet);
}

/** @brief Xóa count byte đầu của bộ đệm (đã xử lý xong), dồn phần còn lại lên đầu. */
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
        queueLine(client, "Error: String contains non-alphanumeric characters");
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
    queueLine(client, letters);
    queueLine(client, digits);
}

/** @brief Đã nhận đủ thân file: đóng file, in thông tin, trả MD5 cho client. */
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
    queueLine(client, md5Hex);
}

/**
 * @brief Xử lý hết những gì đang có trong bộ đệm của client.
 *
 * Là máy trạng thái không chặn: dữ liệu chưa đủ thì quay về select(), không đứng chờ,
 * để một client gửi dở không làm các client khác bị treo.
 *
 * @return 1 nếu giữ kết nối, 0 nếu gặp lỗi giao thức (Error đã vào hàng đợi gửi).
 */
static int processBuffer(ClientState *client) {
    // Lặp vì một lần recv() có thể chứa nhiều yêu cầu dính nhau.
    while (client->bufferLength > 0) {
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
        char *newline = memchr(client->recvBuffer, '\n', client->bufferLength);
        if (!newline) {  // chưa thấy '\n': header chưa về đủ
            if (client->bufferLength >= MAX_HEADER_LENGTH) {  // quá dài mà chưa có '\n'
                // Giới hạn độ dài để client không bơm header vô tận làm tràn bộ đệm.
                return sendErrorAndClose(client, "Error: header too long");
            }
            return 1;
        }
        int newlinePos = (int)(newline - client->recvBuffer);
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
 * @brief select() báo socket đọc được: recv() lặp đến khi EWOULDBLOCK.
 *
 * Đọc hết một lượt thay vì một lần như HW9: socket non-blocking nên recv() không bao
 * giờ chặn, và đọc cạn giúp giảm số vòng select(). Sau mỗi lần nhận phải xử lý ngay để
 * giải phóng chỗ trong recvBuffer cho lần recv() kế tiếp.
 *
 * @return 1 nếu giữ kết nối, 0 nếu phải đóng (client đóng hoặc lỗi socket).
 */
static int receiveFromClient(ClientState *client) {
    while (1) {
        ssize_t bytesReceived = recv(client->fd, client->recvBuffer + client->bufferLength,
                                     CLIENT_BUFFER_SIZE - client->bufferLength, 0);
        if (bytesReceived < 0) {
            // EWOULDBLOCK: kernel không còn dữ liệu, đây là lúc quay lại select().
            // Khác với recv() trả 0: đừng nhầm "chưa có dữ liệu" với "client đã đóng".
            return isWouldBlock();
        }
        if (bytesReceived == 0) {  // client đóng kết nối (FIN)
            return 0;
        }
        client->bufferLength += bytesReceived;
        if (!processBuffer(client)) {
            // Lỗi giao thức: ngừng đọc, kết nối sẽ đóng sau khi Error được gửi đi.
            return 1;
        }
    }
}

/**
 * @brief listenSocket báo có kết nối: accept() lặp đến khi EWOULDBLOCK.
 *
 * Nhiều kết nối có thể đang chờ trong backlog; chỉ accept một cái mỗi lượt thì
 * các client còn lại phải đợi thêm nhiều vòng select() không cần thiết.
 */
static void acceptClients(int listenSocket) {
    while (1) {
        struct sockaddr_in clientAddress;
        socklen_t addressLength = sizeof clientAddress;
        int connectionSocket = accept(listenSocket, (struct sockaddr *)&clientAddress,
                                      &addressLength);
        if (connectionSocket < 0) {
            if (errno == ECONNABORTED) {  // client bỏ đi khi còn trong hàng đợi: lấy cái kế
                continue;
            }
            if (!isWouldBlock()) {  // lỗi thật, vd EMFILE (hết fd)
                perror("accept");
            }
            return;  // EWOULDBLOCK: hàng đợi kết nối đã rỗng
        }
        // fd vượt giới hạn fd_set thì FD_SET sẽ ghi tràn bộ nhớ, nên từ chối luôn.
        // Trên Linux socket do accept() trả về KHÔNG thừa kế chế độ non-blocking của
        // listenSocket, nên phải đặt lại; quên bước này thì recv() có thể treo cả server.
        if (connectionSocket >= FD_SETSIZE || setNonBlocking(connectionSocket) < 0) {
            close(connectionSocket);
            continue;
        }
        // Tắt Nagle để các dòng phản hồi ngắn đi ngay, không bị kernel giữ lại gom gói.
        int enableOption = 1;
        setsockopt(connectionSocket, IPPROTO_TCP, TCP_NODELAY, &enableOption,
                   sizeof enableOption);

        ClientState *client = &clients[connectionSocket];
        memset(client, 0, sizeof *client);
        client->fd = connectionSocket;
        inet_ntop(AF_INET, &clientAddress.sin_addr, client->ip, sizeof client->ip);
        client->port = ntohs(clientAddress.sin_port);
        FD_SET(connectionSocket, &masterFdSet);
        if (connectionSocket > maxFd) {  // select() cần fd lớn nhất + 1
            maxFd = connectionSocket;
        }
        printf("[%s:%d] Client connected.\n", client->ip, client->port);
    }
}

/**
 * @brief Dựng tập đọc/ghi cho select() từ trạng thái hiện tại của các client.
 *
 * Phải dựng lại mỗi vòng vì select() ghi đè các fd_set truyền vào.
 */
static void buildFdSets(int listenSocket, fd_set *readFds, fd_set *writeFds) {
    FD_ZERO(readFds);
    FD_ZERO(writeFds);
    FD_SET(listenSocket, readFds);
    for (int connectionSocket = 0; connectionSocket <= maxFd; connectionSocket++) {
        if (!FD_ISSET(connectionSocket, &masterFdSet)) {
            continue;
        }
        ClientState *client = &clients[connectionSocket];
        size_t pendingBytes = client->sendLength - client->sendOffset;
        // Chỉ theo dõi ghi khi còn phản hồi chờ gửi: socket gần như luôn ghi được,
        // để mãi trong tập ghi thì select() trả về ngay liên tục -> chiếm CPU.
        if (pendingBytes > 0) {
            FD_SET(connectionSocket, writeFds);
        }
        // Client đang đóng thì không đọc nữa; client nợ quá nhiều phản hồi thì tạm
        // ngừng đọc cho tới khi nó chịu đọc bớt (tự ghìm client gửi quá nhanh).
        if (!client->isClosing && pendingBytes < SEND_BACKLOG_LIMIT) {
            FD_SET(connectionSocket, readFds);
        }
    }
}

int main(int argc, char *argv[]) {
    if (argc != 2 && argc != 3) {  // thiếu hoặc thừa tham số
        fprintf(stderr, "Usage: ./server PortNumber [IdleSec]\nExample: ./server 5500 30\n");
        return 1;
    }
    int port = parsePort(argv[1]);
    if (port < 0) {  // không phải số nguyên 1-65535
        fprintf(stderr, "Error: Invalid port number '%s' (must be %d - %d)\n",
                argv[1], MIN_PORT, MAX_PORT);
        return 1;
    }
    int idleSeconds = DEFAULT_IDLE_SECONDS;
    if (argc == 3) {
        idleSeconds = parseIntInRange(argv[2], MIN_IDLE_SECONDS, MAX_IDLE_SECONDS);
    }
    if (idleSeconds < 0) {  // IdleSec không phải số nguyên 1-3600
        fprintf(stderr, "Error: Invalid IdleSec '%s' (must be %d - %d)\n",
                argv[2], MIN_IDLE_SECONDS, MAX_IDLE_SECONDS);
        return 1;
    }

    // Khi stdout bị chuyển vào file/pipe, C chuyển sang đệm đầy và log không ra kịp.
    setvbuf(stdout, NULL, _IOLBF, 0);
    // send() vào socket đã bị client đóng sẽ phát SIGPIPE làm chết cả server;
    // bỏ qua signal để send() trả lỗi EPIPE và ta chỉ đóng client đó.
    signal(SIGPIPE, SIG_IGN);
    mkdir(RECEIVED_DIR, RECEIVED_DIR_MODE);

    // Bước 1: socket() - tạo socket TCP chỉ để nhận kết nối mới.
    int listenSocket = socket(AF_INET, SOCK_STREAM, 0);
    if (listenSocket < 0) {
        perror("socket");
        return 1;
    }
    // Bước 2: ioctl(FIONBIO) - đặt non-blocking trước bind để accept() không bao giờ
    // chặn (kể cả khi client hủy kết nối giữa lúc select() báo và lúc gọi accept()).
    if (setNonBlocking(listenSocket) < 0) {
        perror("ioctl FIONBIO");
        return 1;
    }
    // SO_REUSEADDR để chạy lại server ngay mà không vướng EADDRINUSE (TIME_WAIT).
    int enableOption = 1;
    setsockopt(listenSocket, SOL_SOCKET, SO_REUSEADDR, &enableOption, sizeof enableOption);

    // Bước 3: bind() - gắn socket vào cổng; htons/htonl đổi sang network byte order.
    struct sockaddr_in serverAddress = {0};
    serverAddress.sin_family = AF_INET;
    serverAddress.sin_addr.s_addr = htonl(INADDR_ANY);
    serverAddress.sin_port = htons(port);
    if (bind(listenSocket, (struct sockaddr *)&serverAddress, sizeof serverAddress) < 0) {
        perror("bind");
        return 1;
    }

    // Bước 4: listen() - backlog lớn để hàng đợi chứa được nhiều kết nối cùng lúc.
    if (listen(listenSocket, LISTEN_BACKLOG) < 0) {
        perror("listen");
        return 1;
    }
    printf("TCP server started at port %d (idle timeout %ds). Waiting for clients...\n",
           port, idleSeconds);

    FD_ZERO(&masterFdSet);
    maxFd = listenSocket;

    while (1) {
        // Bước 5: FD_ZERO/FD_SET rồi select() - chờ sự kiện tối đa idleSeconds giây.
        fd_set readFds;
        fd_set writeFds;
        buildFdSets(listenSocket, &readFds, &writeFds);
        // select() trên Linux sửa timeval (trừ dần thời gian đã chờ), nên phải đặt lại
        // mỗi vòng; nhờ vậy đồng hồ rảnh cũng tự tính lại sau mỗi sự kiện.
        struct timeval idleTimeout = {idleSeconds, 0};
        int readyCount = select(maxFd + 1, &readFds, &writeFds, NULL, &idleTimeout);
        if (readyCount < 0) {
            if (errno == EINTR) {  // bị signal ngắt, không phải lỗi thật
                continue;
            }
            perror("select");
            return 1;
        }
        if (readyCount == 0) {  // hết giờ: không có sự kiện nào trong idleSeconds giây
            break;
        }

        // Bước 6: accept() - nhận hết các kết nối đang chờ.
        if (FD_ISSET(listenSocket, &readFds)) {
            acceptClients(listenSocket);
        }

        // Bước 7: recv()/send() - phục vụ từng connectionSocket đã sẵn sàng.
        // fd mới accept ở trên không có trong readFds/writeFds nên vòng này bỏ qua chúng.
        for (int connectionSocket = 0; connectionSocket <= maxFd; connectionSocket++) {
            int isReadable = FD_ISSET(connectionSocket, &readFds)
                             && connectionSocket != listenSocket;
            int isWritable = FD_ISSET(connectionSocket, &writeFds);
            if (!isReadable && !isWritable) {
                continue;
            }
            ClientState *client = &clients[connectionSocket];
            int keepOpen = 1;
            if (isReadable) {
                keepOpen = receiveFromClient(client);
            }
            if (keepOpen && isWritable) {
                keepOpen = flushSendBuffer(client);
            }
            if (!keepOpen) {  // Bước 8: close() + FD_CLR
                closeClient(client);
            }
        }
    }

    // Hết giờ: đóng từng client rồi socket lắng nghe, kết thúc với mã 0.
    for (int connectionSocket = 0; connectionSocket <= maxFd; connectionSocket++) {
        if (FD_ISSET(connectionSocket, &masterFdSet)) {
            closeClient(&clients[connectionSocket]);
        }
    }
    close(listenSocket);
    printf("Server idle timeout.\n");
    return 0;
}
