// HW6 - IT4062: TCP Client
//   MENU: 1. Gửi chuỗi bất kỳ   2. Gửi nội dung file   3. Thoát
//   Mode 1 (STR): Nhập và gửi chuỗi liên tục cho đến khi người dùng nhập dòng trống.
//                 Nhận kết quả tách chuỗi chữ và số từ server, đồng thời tự băm MD5
//                 ở phía client để đối chiếu kiểm tra (self-check).
//   Mode 2 (FILE): Kiểm tra tính hợp lệ của file (tồn tại, file thông thường, < 10MB),
//                 đọc và gửi theo từng khối 8KB (CHUNK_SIZE), sau đó so sánh mã MD5
//                 server phản hồi với mã MD5 tự tính trong quá trình truyền.
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include <errno.h>
#include <ctype.h>
#include <signal.h>
#include <unistd.h>
#include <sys/types.h>
#include <sys/stat.h>
#include <sys/socket.h>
#include <netinet/in.h>
#include <arpa/inet.h>

#include "protocol.h"
#include "md5.h"

#define INPUT_SIZE 4096

// Biến toàn cục lưu descriptor kết nối TCP tới server trong suốt phiên làm việc
static int gServerSocket = -1;

/**
 * @brief In hướng dẫn sử dụng dòng lệnh khi thiếu tham số IP hoặc Port.
 */
static void printUsage(const char *programName)
{
    fprintf(stderr, "Usage: %s IPAddress PortNumber\n", programName);
    fprintf(stderr, "  Example: %s 127.0.0.1 5500\n", programName);
}

/**
 * @brief Kiểm tra cú pháp và giá trị cổng hợp lệ (1 - 65535).
 * @param portText Chuỗi cổng người dùng nhập.
 * @return Giá trị cổng dạng số nguyên, hoặc -1 nếu không hợp lệ.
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
 * @brief Đọc một dòng ký tự từ bàn phím (stdin), loại bỏ các ký tự xuống dòng '\n', '\r'.
 * Nếu chuỗi nhập vào dài hơn bufferSize, phần ký tự dư thừa trên dòng sẽ được đọc xả hết
 * để không ảnh hưởng đến lần nhập lệnh tiếp theo.
 * @param lineOut Bộ đệm nhận kết quả.
 * @param bufferSize Kích thước tối đa của bộ đệm.
 * @return Độ dài chuỗi đọc được, hoặc -1 nếu gặp ký hiệu kết thúc file (EOF).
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
        printf("Warning: Input line too long, taking first %d characters only\n", (int)length);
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

// ------------------------------------------------------------------
// Chức năng 1: Gửi chuỗi ký tự (Mode 1)
// ------------------------------------------------------------------
static void handleSendString(void)
{
    char userInput[INPUT_SIZE];
    char requestHeader[64];
    char lettersReply[MAX_LINE], digitsReply[MAX_LINE];

    for (;;) {
        printf("Enter string: ");
        fflush(stdout);
        int inputLength = readLine(userInput, sizeof(userInput));
        if (inputLength < 0)
            exitCleanly();          // Gặp EOF (Ctrl+D / Ctrl+Z)
        if (inputLength == 0)
            return;                 // Nhập dòng trống: kết thúc chức năng 1, quay lại MENU

        // Định dạng header: "STR <độ dài>\n" kèm nội dung chuỗi ngay phía sau
        snprintf(requestHeader, sizeof(requestHeader), "STR %d\n", inputLength);
        if (sendAll(gServerSocket, requestHeader, strlen(requestHeader)) < 0 ||
            sendAll(gServerSocket, userInput, (size_t)inputLength) < 0)
            exitOnLostConnection();

        // Nhận phản hồi thứ nhất từ server (có thể là thông báo lỗi hoặc chuỗi các chữ cái)
        if (recvLine(gServerSocket, lettersReply, sizeof(lettersReply)) < 0)
            exitOnLostConnection();

        if (strncmp(lettersReply, "Error", 5) == 0) {
            printf("%s\n", lettersReply);
            continue;
        }

        // Nếu chuỗi hợp lệ, server sẽ gửi tiếp thông điệp thứ hai: chuỗi các chữ số
        if (recvLine(gServerSocket, digitsReply, sizeof(digitsReply)) < 0)
            exitOnLostConnection();

        printf("Letters: %s\n", lettersReply);
        printf("Digits : %s\n", digitsReply);

        // Tự kiểm tra độc lập phía client: tính lại MD5 của chuỗi nhập vào và so sánh kết quả
        char md5Hex[33], lettersOnly[33], digitsOnly[33];
        md5StringUpper(userInput, (size_t)inputLength, md5Hex);
        splitLettersDigits(md5Hex, lettersOnly, digitsOnly);
        int isMatch = strcmp(lettersOnly, lettersReply) == 0 && strcmp(digitsOnly, digitsReply) == 0;
        printf("Check  : %s\n", isMatch ? "Match" : "Mismatch");
    }
}

// ------------------------------------------------------------------
// Chức năng 2: Gửi nội dung file (Mode 2)
// ------------------------------------------------------------------

/**
 * @brief Cắt bỏ khoảng trắng ở đầu và cuối chuỗi (trim).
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
        memmove(text, text + start, length - start + 1);
}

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
    // Ràng buộc đề bài: kích thước file phải nhỏ hơn 10MB
    if ((long long)fileStat.st_size >= MAX_FILE_SIZE) {
        printf("Error: File size must be less than 10MB.\n");
        return;
    }

    FILE *filePointer = fopen(filePath, "rb");
    if (!filePointer) {
        printf("Error: Cannot open file '%s'.\n", filePath);
        return;
    }

    // Lấy tên file gốc (bỏ đường dẫn thư mục phía trước)
    const char *fileBaseName = strrchr(filePath, '/');
    fileBaseName = fileBaseName ? fileBaseName + 1 : filePath;
    long long fileSize = (long long)fileStat.st_size;

    // Gửi header thông báo: "FILE <dung_lượng> <tên_file>\n"
    char requestHeader[MAX_LINE];
    snprintf(requestHeader, sizeof(requestHeader), "FILE %lld %.255s\n", fileSize, fileBaseName);
    if (sendAll(gServerSocket, requestHeader, strlen(requestHeader)) < 0) {
        fclose(filePointer);
        exitOnLostConnection();
    }

    // Đọc và truyền dữ liệu theo từng khối CHUNK_SIZE (8KB) để tối ưu bộ nhớ,
    // đồng thời tính mã MD5 cục bộ song song với việc gửi dữ liệu qua socket
    MD5_CTX md5Context;
    md5Init(&md5Context);
    char readBuffer[CHUNK_SIZE];
    long long bytesSent = 0;

    while (bytesSent < fileSize) {
        size_t wantedBytes = (fileSize - bytesSent) > (long long)sizeof(readBuffer)
                              ? sizeof(readBuffer) : (size_t)(fileSize - bytesSent);
        size_t bytesRead = fread(readBuffer, 1, wantedBytes, filePointer);
        if (bytesRead == 0)
            break;   // Kết thúc sớm ngoài ý muốn
        md5Update(&md5Context, readBuffer, bytesRead);
        if (sendAll(gServerSocket, readBuffer, bytesRead) < 0) {
            fclose(filePointer);
            exitOnLostConnection();
        }
        bytesSent += (long long)bytesRead;
    }
    fclose(filePointer);

    // Hoàn tất tính mã băm MD5 cục bộ của client
    unsigned char digest[16];
    char localMd5Hex[33];
    md5Final(&md5Context, digest);
    md5ToHexUpper(digest, localMd5Hex);

    printf("Sent %lld bytes of file '%s' to server.\n", bytesSent, fileBaseName);

    // Chờ nhận chuỗi băm MD5 phản hồi từ phía server
    char serverReply[MAX_LINE];
    if (recvLine(gServerSocket, serverReply, sizeof(serverReply)) < 0)
        exitOnLostConnection();

    if (strncmp(serverReply, "Error", 5) == 0) {
        printf("%s\n", serverReply);
        return;
    }

    printf("MD5: %s\n", serverReply);
    // So sánh mã băm từ server với mã băm tính độc lập ở client
    printf("Check: %s\n", strcmp(serverReply, localMd5Hex) == 0 ? "Match" : "Mismatch");
}

int main(int argc, char *argv[])
{
    // Tắt bộ đệm của stdout để dữ liệu in ra màn hình được hiển thị tức thì
    setvbuf(stdout, NULL, _IONBF, 0);

    if (argc != 3) {
        printUsage(argv[0]);
        return 1;
    }

    // Cấu hình địa chỉ server: IPv4 và Port
    struct sockaddr_in serverAddress;
    memset(&serverAddress, 0, sizeof(serverAddress));
    serverAddress.sin_family = AF_INET;

    // Chuyển đổi địa chỉ IP dạng chuỗi sang nhị phân
    if (inet_pton(AF_INET, argv[1], &serverAddress.sin_addr) != 1) {
        fprintf(stderr, "Error: Invalid IPv4 address '%s'\n", argv[1]);
        printUsage(argv[0]);
        return 1;
    }

    int serverPort = parsePort(argv[2]);
    if (serverPort < 0) {
        fprintf(stderr, "Error: Invalid port number '%s' (must be 1 - 65535)\n", argv[2]);
        printUsage(argv[0]);
        return 1;
    }
    serverAddress.sin_port = htons((uint16_t)serverPort);   // Chuyển port sang Network Byte Order (Big-Endian)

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
        fprintf(stderr, "Error: Cannot connect to server %s:%d (%s)\n",
                argv[1], serverPort, strerror(errno));
        close(gServerSocket);
        return 1;
    }

    // 3. Vòng lặp điều hướng menu chức năng
    char menuChoice[INPUT_SIZE];
    for (;;) {
        printMenu();
        int choiceLength = readLine(menuChoice, sizeof(menuChoice));
        if (choiceLength < 0)
            exitCleanly();          // EOF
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
