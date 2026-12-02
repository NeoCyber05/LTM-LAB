#include <arpa/inet.h>
#include <ctype.h>
#include <errno.h>
#include <netinet/tcp.h>
#include <signal.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include <sys/select.h>
#include <sys/socket.h>
#include <sys/stat.h>
#include <unistd.h>

#include "common.h"

#define CLIENT_BUFFER_SIZE 8192  // bộ đệm nhận của mỗi client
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
} ClientState;

static ClientState clients[FD_SETSIZE];  // clients[fd] là client giữ socket fd
static fd_set masterFdSet;               // tập các fd cần theo dõi
static int maxFd;

/**
 * @brief Gửi một dòng văn bản (thêm '\n') cho client.
 *
 * Phản hồi chỉ vài chục byte nên gọi send() trực tiếp, không dùng hàng đợi ghi.
 */
static void sendLine(ClientState *client, const char *text) {
    char packet[RESPONSE_SIZE];
    snprintf(packet, sizeof packet, "%s\n", text);
    send(client->fd, packet, strlen(packet), 0);
}

/**
 * @brief Gửi thông báo lỗi rồi báo hiệu cần đóng kết nối.
 *
 * @return Luôn trả 0 để caller viết gọn "return sendErrorAndClose(...)".
 */
static int sendErrorAndClose(ClientState *client, const char *errorText) {
    sendLine(client, errorText);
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
    printf("[%s:%d] Client disconnected.\n", client->ip, client->port);
    close(client->fd);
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
    sendLine(client, md5Hex);
}

/**
 * @brief Xử lý hết những gì đang có trong bộ đệm của client.
 *
 * Là máy trạng thái không chặn: dữ liệu chưa đủ thì quay về select(), không đứng chờ,
 * để một client gửi dở không làm các client khác bị treo.
 *
 * @return 1 nếu giữ kết nối, 0 nếu phải đóng.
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

/** @brief Nhận một kết nối mới từ listenSocket và đăng ký vào tập theo dõi. */
static void acceptClient(int listenSocket) {
    struct sockaddr_in clientAddress;
    socklen_t addressLength = sizeof clientAddress;
    int connectionSocket = accept(listenSocket, (struct sockaddr *)&clientAddress,
                                  &addressLength);
    if (connectionSocket < 0) {  // accept lỗi: bỏ qua, vòng select sau thử lại
        return;
    }
    if (connectionSocket >= FD_SETSIZE) {
        // fd vượt giới hạn fd_set thì FD_SET sẽ ghi tràn bộ nhớ, nên từ chối luôn.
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
    FD_SET(connectionSocket, &masterFdSet);
    if (connectionSocket > maxFd) {  // select() cần fd lớn nhất + 1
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

    FD_ZERO(&masterFdSet);
    FD_SET(listenSocket, &masterFdSet);
    maxFd = listenSocket;

    while (1) {
        // select() ghi đè fd_set truyền vào, nên mỗi vòng phải làm việc trên bản sao.
        fd_set readFds = masterFdSet;
        if (select(maxFd + 1, &readFds, NULL, NULL, NULL) < 0) {
            if (errno == EINTR) {  // bị signal ngắt, không phải lỗi thật
                continue;
            }
            perror("select");
            return 1;
        }

        // Bước 4: accept() - chỉ gọi khi listenSocket báo có kết nối mới.
        if (FD_ISSET(listenSocket, &readFds)) {  // có kết nối mới đang chờ
            acceptClient(listenSocket);
        }

        // Bước 5: recv()/send() - xử lý từng connectionSocket đã sẵn sàng.
        for (int connectionSocket = 0; connectionSocket <= maxFd; connectionSocket++) {
            // Bỏ qua listenSocket (đã xử lý ở trên) và các fd chưa có dữ liệu để đọc.
            if (connectionSocket == listenSocket || !FD_ISSET(connectionSocket, &readFds)) {
                continue;
            }
            ClientState *client = &clients[connectionSocket];
            // Chỉ recv() một lần, không lặp chờ: nếu chờ thì một client chậm sẽ chặn cả server.
            int bytesReceived = recv(connectionSocket,
                                     client->recvBuffer + client->bufferLength,
                                     CLIENT_BUFFER_SIZE - client->bufferLength, 0);
            if (bytesReceived <= 0) {  // 0: client đóng, <0: lỗi
                // Bước 6: close() - 0 là client đóng bình thường, <0 là lỗi.
                closeClient(client);
                continue;
            }
            client->bufferLength += bytesReceived;
            if (!processBuffer(client)) {  // 0: yêu cầu phải đóng kết nối
                closeClient(client);
            }
        }
    }
}
