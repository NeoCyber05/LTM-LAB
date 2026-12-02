// HW6 - IT4062: TCP Concurrent Server (sử dụng mô hình đa tiến trình fork)
//   Mode 1 (STR):  Kiểm tra chuỗi chỉ gồm chữ cái và số -> băm MD5 in hoa -> tách
//                  thành chuỗi chỉ chứa chữ cái và chuỗi chỉ chứa chữ số -> gửi
//                  lần lượt từng chuỗi về client qua 2 lệnh send() riêng biệt.
//   Mode 2 (FILE): Nhận và lưu file vào thư mục received_files/<clientIp>_<clientPort>_<name>,
//                  in kích thước (và in nội dung nếu là file text) -> gửi mã MD5 in hoa về client.
// Mỗi client sau khi accept() sẽ được xử lý bởi một tiến trình con (fork), cho phép phục vụ
// đồng thời nhiều kết nối cùng lúc mà không làm nghẽn tiến trình chính.
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include <errno.h>
#include <ctype.h>
#include <signal.h>
#include <unistd.h>
#include <sys/types.h>
#include <sys/stat.h>
#include <sys/wait.h>
#include <sys/socket.h>
#include <netinet/in.h>
#include <arpa/inet.h>

#include "protocol.h"
#include "md5.h"

#define LISTEN_BACKLOG      20
#define RECEIVED_FILES_DIR  "received_files"

/**
 * @brief In hướng dẫn sử dụng dòng lệnh khi tham số không hợp lệ.
 */
static void printUsage(const char *programName)
{
    fprintf(stderr, "Usage: %s PortNumber\n", programName);
    fprintf(stderr, "  PortNumber: integer in range 1 - 65535 (e.g. %s 5500)\n", programName);
}

/**
 * @brief Kiểm tra và chuyển đổi chuỗi cổng sang số nguyên hợp lệ.
 * Kiểm tra nghiêm ngặt từng ký tự phải là chữ số trước khi gọi strtol() để
 * tránh trường hợp strtol() âm thầm chấp nhận chuỗi như "80abc" thành 80.
 * @param portText Chuỗi cổng người dùng nhập.
 * @return Giá trị cổng (1 - 65535), hoặc -1 nếu không hợp lệ.
 */
static int parsePort(const char *portText)
{
    if (portText == NULL || *portText == '\0')
        return -1;
    for (const char *ch = portText; *ch; ch++)
        if (!isdigit((unsigned char)*ch))
            return -1;
    if (strlen(portText) > 5)
        return -1;
    long portValue = strtol(portText, NULL, 10);
    if (portValue < 1 || portValue > 65535)
        return -1;
    return (int)portValue;
}

/**
 * @brief Bộ xử lý tín hiệu SIGCHLD dọn dẹp các tiến trình con đã kết thúc (reap zombies).
 * Sử dụng waitpid() với cờ WNOHANG để không làm chặn tiến trình cha đang đợi kết nối ở accept().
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
 * @param text Chuỗi cần kiểm tra.
 * @param length Số byte của chuỗi.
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

// ------------------------------------------------------------------
// Mode 1: Xử lý chuỗi (STR)
// ------------------------------------------------------------------

/**
 * @brief Xử lý một yêu cầu chuỗi có header dạng "STR <length>".
 * @param connectionSocket Socket kết nối với client.
 * @param clientTag Nhãn định danh IP:Port của client để in log.
 * @param header Chuỗi chứa tham số độ dài (<length>).
 * @return 0 nếu phiên làm việc có thể tiếp tục, -1 nếu gặp lỗi nghiêm trọng cần đóng socket.
 */
static int handleString(int connectionSocket, const char *clientTag, const char *header)
{
    char *headerEnd;
    errno = 0;
    long long stringLength = strtoll(header, &headerEnd, 10);
    if (errno || headerEnd == header || *headerEnd != '\0' || stringLength < 0 || stringLength > MAX_STR_LEN) {
        printf("%s Invalid STR header.\n", clientTag);
        sendLine(connectionSocket, "Error: Invalid string length");
        return -1;
    }

    // Cấp phát bộ nhớ nhận chuỗi theo độ dài đã thông báo
    char *receivedString = malloc((size_t)stringLength + 1);
    if (!receivedString)
        return -1;
    if (stringLength > 0 && recvAll(connectionSocket, receivedString, (size_t)stringLength) < 0) {
        free(receivedString);
        return -1;
    }
    receivedString[stringLength] = '\0';

    // In chuỗi ra màn hình server (thay thế ký tự điều khiển để tránh làm hỏng hiển thị terminal)
    printf("%s Received string: \"", clientTag);
    for (long long i = 0; i < stringLength; i++) {
        unsigned char ch = (unsigned char)receivedString[i];
        putchar((ch < 0x20 || ch == 0x7f) ? '?' : ch);
    }
    printf("\"\n");

    // Nếu chuỗi chứa ký tự đặc biệt không phải chữ/số: gửi thông báo lỗi theo quy định đề bài
    if (!isAlnumString(receivedString, (size_t)stringLength)) {
        sendLine(connectionSocket, ERR_NON_ALNUM);
        printf("    -> %s. Error message sent.\n", ERR_NON_ALNUM);
        free(receivedString);
        return 0;    // Lỗi dữ liệu không làm đóng kết nối, client có thể gửi tiếp
    }

    // Tính mã băm MD5 và phân tách thành 2 chuỗi: chỉ chứa chữ cái và chỉ chứa chữ số
    char md5Hex[33], lettersOnly[33], digitsOnly[33];
    md5StringUpper(receivedString, (size_t)stringLength, md5Hex);
    splitLettersDigits(md5Hex, lettersOnly, digitsOnly);
    free(receivedString);

    printf("    MD5          : %s\n", md5Hex);
    printf("    Letters      : %s\n", lettersOnly);
    printf("    Digits       : %s\n", digitsOnly);

    // Đề bài yêu cầu gửi 2 lần riêng biệt: chuỗi chữ cái trước, chuỗi chữ số sau
    if (sendLine(connectionSocket, lettersOnly) < 0)
        return -1;
    if (sendLine(connectionSocket, digitsOnly) < 0)
        return -1;
    return 0;
}

// ------------------------------------------------------------------
// Mode 2: Xử lý file (FILE)
// ------------------------------------------------------------------

/**
 * @brief Khử trùng và làm sạch tên file nhận từ client.
 * Loại bỏ toàn bộ tiền tố thư mục (như "../" hoặc "C:\") để ngăn chặn tấn công Path Traversal,
 * đảm bảo file chỉ được lưu bên trong thư mục RECEIVED_FILES_DIR.
 * @param rawName Tên file thô nhận từ client.
 * @param safeNameOut Bộ đệm nhận tên file an toàn.
 * @param safeNameSize Kích thước của safeNameOut.
 */
static void sanitizeFilename(const char *rawName, char *safeNameOut, size_t safeNameSize)
{
    const char *baseName = strrchr(rawName, '/');
    baseName = baseName ? baseName + 1 : rawName;
    const char *backslashPos = strrchr(baseName, '\\');
    if (backslashPos)
        baseName = backslashPos + 1;

    size_t outIndex = 0;
    for (size_t i = 0; baseName[i] && outIndex + 1 < safeNameSize; i++) {
        unsigned char ch = (unsigned char)baseName[i];
        safeNameOut[outIndex++] = (ch < 0x20 || ch == 0x7f) ? '_' : (char)ch;
    }
    safeNameOut[outIndex] = '\0';
    if (outIndex == 0 || strcmp(safeNameOut, ".") == 0 || strcmp(safeNameOut, "..") == 0)
        snprintf(safeNameOut, safeNameSize, "unnamed_file");
}

/**
 * @brief Kiểm tra xem file có phải là file văn bản thuần (text file) hay không.
 * Phương pháp kiểm tra: không chứa byte NULL (0x00) và không chứa các ký tự điều khiển ASCII
 * ngoại trừ các khoảng trắng phổ biến (tab, xuống dòng, carriage return).
 * Cho phép các byte >= 0x80 để hiển thị tốt văn bản mã hóa UTF-8 (tiếng Việt).
 * @param path Đường dẫn tới file cần kiểm tra.
 * @return 1 nếu là file text, 0 nếu là file nhị phân.
 */
static int isTextFile(const char *path)
{
    FILE *filePointer = fopen(path, "rb");
    if (!filePointer)
        return 0;
    unsigned char readBuffer[CHUNK_SIZE];
    size_t bytesRead;
    int isText = 1;
    while (isText && (bytesRead = fread(readBuffer, 1, sizeof(readBuffer), filePointer)) > 0) {
        for (size_t i = 0; i < bytesRead; i++) {
            unsigned char ch = readBuffer[i];
            if (ch == '\t' || ch == '\n' || ch == '\r' || ch == '\f' || ch == '\v')
                continue;
            if (ch < 0x20 || ch == 0x7f) {
                isText = 0;
                break;
            }
        }
    }
    fclose(filePointer);
    return isText;
}

/**
 * @brief Đọc và in toàn bộ nội dung file text ra terminal của server.
 * @param path Đường dẫn tới file cần in.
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
    printf("    ----------------------- END CONTENT ------------------------\n");
    fclose(filePointer);
}

/**
 * @brief Xử lý yêu cầu truyền file có header dạng "FILE <size> <name>".
 * Đọc dữ liệu file trực tiếp theo từng khối CHUNK_SIZE (8KB) và ghi xuống đĩa,
 * đồng thời cập nhật luồng băm MD5 để không tốn nhiều RAM ngay cả với file lớn sát 10MB.
 * @param connectionSocket Socket kết nối với client.
 * @param clientTag Nhãn IP:Port của client.
 * @param clientIp Địa chỉ IP client.
 * @param clientPort Cổng của client.
 * @param header Nội dung header sau từ khóa FILE ("<size> <name>").
 * @return 0 nếu thành công, -1 nếu mất kết nối hoặc lỗi socket.
 */
static int handleFile(int connectionSocket, const char *clientTag,
                       const char *clientIp, int clientPort, const char *header)
{
    // header = "<size> <name>" (tên file có thể chứa khoảng trắng)
    char *headerEnd;
    errno = 0;
    long long fileSize = strtoll(header, &headerEnd, 10);
    if (errno || headerEnd == header || *headerEnd != ' ' || fileSize < 0) {
        printf("%s Invalid FILE header.\n", clientTag);
        sendLine(connectionSocket, "Error: Invalid file header");
        return -1;   // Header lỗi không xác định được vị trí dữ liệu trong luồng TCP
    }
    const char *rawFileName = headerEnd + 1;

    char safeFileName[256];
    sanitizeFilename(rawFileName, safeFileName, sizeof(safeFileName));
    printf("%s Received file: \"%s\"\n", clientTag, safeFileName);

    // Tạo đường dẫn lưu trữ theo định dạng: received_files/<clientIp>_<clientPort>_<safeFileName>
    char savePath[512];
    snprintf(savePath, sizeof(savePath), RECEIVED_FILES_DIR "/%s_%d_%s", clientIp, clientPort, safeFileName);

    FILE *outputFile = fopen(savePath, "wb");
    if (!outputFile)
        printf("    -> Warning: cannot create '%s': %s\n", savePath, strerror(errno));

    MD5_CTX md5Context;
    md5Init(&md5Context);
    char readBuffer[CHUNK_SIZE];
    long long bytesRemaining = fileSize;
    int saveSucceeded = (outputFile != NULL);

    // Nhận từng khối dữ liệu từ socket, vừa ghi vào file vừa nạp vào bộ tính toán MD5
    while (bytesRemaining > 0) {
        size_t wantedBytes = bytesRemaining > (long long)sizeof(readBuffer)
                              ? sizeof(readBuffer) : (size_t)bytesRemaining;
        ssize_t bytesReceived = recv(connectionSocket, readBuffer, wantedBytes, 0);
        if (bytesReceived < 0 && errno == EINTR)
            continue;
        if (bytesReceived <= 0) {
            printf("    -> Error: connection lost while receiving file.\n");
            if (outputFile)
                fclose(outputFile);
            return -1;
        }
        md5Update(&md5Context, readBuffer, (size_t)bytesReceived);
        if (outputFile && fwrite(readBuffer, 1, (size_t)bytesReceived, outputFile) != (size_t)bytesReceived)
            saveSucceeded = 0;
        bytesRemaining -= bytesReceived;
    }
    if (outputFile)
        fclose(outputFile);

    // Tính toán chuỗi băm MD5 hoàn chỉnh
    unsigned char digest[16];
    char md5Hex[33];
    md5Final(&md5Context, digest);
    md5ToHexUpper(digest, md5Hex);

    if (saveSucceeded)
        printf("    Saved at    : %s\n", savePath);
    else
        printf("    Saved at    : (failed to save %s)\n", savePath);
    printf("    File size   : %lld bytes\n", fileSize);

    // Nếu là file văn bản, in nội dung ra màn hình server theo yêu cầu đề bài
    if (saveSucceeded && isTextFile(savePath))
        printFileContent(savePath);

    printf("    MD5         : %s\n", md5Hex);

    // Gửi chuỗi MD5 in hoa kết thúc bằng '\n' về cho client
    return sendLine(connectionSocket, md5Hex);
}

// ------------------------------------------------------------------
// Phiên làm việc với một Client (chạy độc lập trong tiến trình con fork)
// ------------------------------------------------------------------
static void serveClient(int connectionSocket, const struct sockaddr_in *clientAddress)
{
    char clientIp[INET_ADDRSTRLEN];
    inet_ntop(AF_INET, &clientAddress->sin_addr, clientIp, sizeof(clientIp));
    int clientPort = ntohs(clientAddress->sin_port);

    char clientTag[64];
    snprintf(clientTag, sizeof(clientTag), "[%s:%d]", clientIp, clientPort);
    printf("%s Client connected.\n", clientTag);

    char requestLine[MAX_LINE];
    for (;;) {
        // Đọc từng dòng yêu cầu từ client
        ssize_t lineLength = recvLine(connectionSocket, requestLine, sizeof(requestLine));
        if (lineLength < 0)   // Client ngắt kết nối hoặc gặp lỗi cú pháp dòng
            break;
        if (lineLength == 0)
            continue;

        int result;
        if (strncmp(requestLine, "STR ", 4) == 0) {
            result = handleString(connectionSocket, clientTag, requestLine + 4);
        } else if (strncmp(requestLine, "FILE ", 5) == 0) {
            result = handleFile(connectionSocket, clientTag, clientIp, clientPort, requestLine + 5);
        } else if (strcmp(requestLine, "QUIT") == 0) {
            break;
        } else {
            printf("%s Unknown request.\n", clientTag);
            sendLine(connectionSocket, "Error: Unknown request");
            result = 0;
        }
        if (result < 0)
            break;
    }

    printf("%s Client disconnected.\n", clientTag);
    close(connectionSocket);
}

int main(int argc, char *argv[])
{
    // Tắt cơ chế đệm cho stdout để log được xuất ra màn hình ngay lập tức
    setvbuf(stdout, NULL, _IONBF, 0);

    if (argc != 2) {
        printUsage(argv[0]);
        return 1;
    }
    int serverPort = parsePort(argv[1]);
    if (serverPort < 0) {
        fprintf(stderr, "Error: Invalid port number '%s' (must be 1 - 65535)\n", argv[1]);
        printUsage(argv[0]);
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
    sigaction(SIGCHLD, &sigchldAction, NULL);

    // Tạo thư mục lưu file nhận được nếu chưa tồn tại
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
    setsockopt(listenSocket, SOL_SOCKET, SO_REUSEADDR, &reuseAddrFlag, sizeof(reuseAddrFlag));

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
            perror("accept");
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
            serveClient(connectionSocket, &clientAddress);
            _exit(0);
        }

        // Tiến trình cha: bàn giao socket cho tiến trình con rồi đóng descriptor ở cha,
        // quay lại ngay lập tức vòng lặp accept() để sẵn sàng đón client tiếp theo.
        close(connectionSocket);
    }

    close(listenSocket);
    return 0;
}
