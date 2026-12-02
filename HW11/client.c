#include <arpa/inet.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include <sys/socket.h>
#include <sys/stat.h>
#include <unistd.h>

#include "common.h"

#define STRING_INPUT_SIZE (MAX_STRING_LENGTH + 2)     // xâu + '\n' + '\0' của fgets
#define STRING_REQUEST_SIZE (MAX_STRING_LENGTH + 64)  // "STR <len>\n" + xâu
#define PATH_INPUT_SIZE 512
#define FILE_HEADER_SIZE 700                          // "FILE <size> <tên>\n"
#define CHOICE_SIZE 64
#define ERROR_PREFIX "Error"
#define ERROR_PREFIX_LENGTH (sizeof(ERROR_PREFIX) - 1)

static int serverSocket;
static FILE *serverStream;  // đọc phản hồi của server theo từng dòng (fgets)

static void printUsage(void) {
    fprintf(stderr, "Usage: ./client IPAddress PortNumber\n");
}

/** @brief Đóng kết nối TCP và thoát chương trình với mã 0. */
static void quitClient(void) {
    close(serverSocket);
    printf("Connection closed. Goodbye!\n");
    exit(0);
}

/**
 * @brief Nhập một dòng từ bàn phím, bỏ ký tự xuống dòng.
 *
 * Hết stdin (Ctrl+D) thì thoát luôn để chạy được kiểu "./client ... < input.txt".
 */
static void readInputLine(const char *prompt, char *line, int size) {
    printf("%s", prompt);
    fflush(stdout);
    if (!fgets(line, size, stdin)) {  // EOF (Ctrl+D) hoặc lỗi đọc
        quitClient();
    }
    line[strcspn(line, "\r\n")] = 0;
}

/**
 * @brief Đọc một dòng phản hồi của server, bỏ ký tự xuống dòng.
 *
 * Đọc qua FILE* (có đệm) vì hai lần send của server có thể gộp vào một segment TCP,
 * không thể giả định một recv() là một dòng.
 */
static void readServerLine(char *line, int size) {
    if (!fgets(line, size, serverStream)) {  // server đã đóng kết nối
        printf("Error: server closed the connection.\n");
        exit(1);
    }
    line[strcspn(line, "\r\n")] = 0;
}

/** @brief Chế độ 1: gửi xâu, in chữ/số server trả về và tự đối chiếu MD5. */
static void runStringMode(void) {
    char text[STRING_INPUT_SIZE];
    char request[STRING_REQUEST_SIZE];
    while (1) {
        readInputLine("Enter string: ", text, sizeof text);
        if (text[0] == 0) {
            return;  // xâu rỗng -> về MENU
        }

        // Gửi độ dài trước để server biết khi nào đủ thân xâu (TCP không giữ ranh giới gói).
        snprintf(request, sizeof request, "STR %zu\n%s", strlen(text), text);
        send(serverSocket, request, strlen(request), 0);

        char letters[RESPONSE_SIZE];
        char digits[RESPONSE_SIZE];
        readServerLine(letters, sizeof letters);
        if (strncmp(letters, ERROR_PREFIX, ERROR_PREFIX_LENGTH) == 0) {  // server báo lỗi
            printf("%s\n", letters);
            continue;
        }
        readServerLine(digits, sizeof digits);
        printf("Letters: %s\nDigits : %s\n", letters, digits);

        // Tính MD5   
        char md5Hex[MD5_HEX_SIZE];
        char expectedLetters[MD5_HEX_SIZE];
        char expectedDigits[MD5_HEX_SIZE];
        md5OfString(text, md5Hex);
        splitLettersDigits(md5Hex, expectedLetters, expectedDigits);
        int isMatch = strcmp(letters, expectedLetters) == 0
                      && strcmp(digits, expectedDigits) == 0;
        printf("Check  : %s\n", isMatch ? "Match" : "Mismatch");
    }
}

/** @brief Chế độ 2: kiểm tra file, gửi theo khối, so MD5 server trả về với MD5 cục bộ. */
static void runFileMode(void) {
    char filePath[PATH_INPUT_SIZE];
    readInputLine("Enter file path: ", filePath, sizeof filePath);
    if (filePath[0] == 0) {  // nhập rỗng: về MENU
        printf("Empty path, returning to menu.\n");
        return;
    }

    // Chặn lỗi ngay ở máy người dùng để không gửi yêu cầu vô nghĩa lên server.
    struct stat fileInfo;
    if (stat(filePath, &fileInfo) != 0) {  // không tồn tại
        printf("Error: File '%s' not found.\n", filePath);
        return;
    }
    if (!S_ISREG(fileInfo.st_mode)) {  // thư mục hoặc thiết bị
        printf("Error: '%s' is not a regular file.\n", filePath);
        return;
    }
    if (fileInfo.st_size >= MAX_FILE_SIZE) {  // vượt giới hạn 10MB
        printf("Error: File size must be less than 10MB.\n");
        return;
    }
    FILE *file = fopen(filePath, "rb");
    if (!file) {  // ví dụ không có quyền đọc
        perror("Error: cannot open file");
        return;
    }

    // Server chỉ cần tên file, không cần đường dẫn: lấy phần sau dấu '/' cuối cùng.
    int nameStart = 0;
    for (int i = 0; filePath[i]; i++) {
        if (filePath[i] == '/') {  // ghi nhớ vị trí sau '/' cuối
            nameStart = i + 1;
        }
    }
    const char *fileName = filePath + nameStart;

    char header[FILE_HEADER_SIZE];
    snprintf(header, sizeof header, "FILE %ld %s\n", (long)fileInfo.st_size, fileName);
    send(serverSocket, header, strlen(header), 0);

    // Gửi từng khối để không phải nạp cả file vào RAM.
    char chunk[FILE_CHUNK_SIZE];
    size_t bytesRead;
    while ((bytesRead = fread(chunk, 1, sizeof chunk, file)) > 0) {
        send(serverSocket, chunk, bytesRead, 0);
    }
    fclose(file);
    printf("Sent %ld bytes of file '%s' to server.\n", (long)fileInfo.st_size, fileName);

    char serverMd5[RESPONSE_SIZE];
    char localMd5[MD5_HEX_SIZE] = "";
    readServerLine(serverMd5, sizeof serverMd5);
    md5OfFile(filePath, localMd5);
    int isMatch = strcmp(serverMd5, localMd5) == 0;
    printf("MD5: %s\nCheck: %s\n", serverMd5, isMatch ? "Match" : "Mismatch");
}

static void printMenu(void) {
    printf("MENU\n");
    printf("-----------------------------------\n");
    printf("1. Send any string\n");
    printf("2. Send file content\n");
    printf("3. Exit\n");
}

int main(int argc, char *argv[]) {
    // Kiểm tra tham số trước khi tạo socket (đề yêu cầu báo lỗi trước khi kết nối).
    if (argc != 3) {  // thiếu hoặc thừa tham số
        printUsage();
        return 1;
    }
    int port = parsePort(argv[2]);
    if (port < 0) {  // không phải số nguyên 1-65535
        printUsage();
        return 1;
    }
    struct sockaddr_in serverAddress = {0};
    serverAddress.sin_family = AF_INET;
    serverAddress.sin_port = htons(port);  // network byte order
    if (inet_pton(AF_INET, argv[1], &serverAddress.sin_addr) != 1) {  // IP sai định dạng
        printUsage();
        return 1;
    }

    // Bước 1: socket() - tạo socket TCP.
    serverSocket = socket(AF_INET, SOCK_STREAM, 0);

    // Bước 2: connect() - thiết lập kết nối tới server.
    // Lỗi ở đây thường do server chưa mở hoặc sai cổng (ECONNREFUSED).
    if (connect(serverSocket, (struct sockaddr *)&serverAddress, sizeof serverAddress) < 0) {
        perror("connect");
        return 1;
    }
    // Bước 3: send()/recv() trong các chế độ; đọc phản hồi qua FILE* trên bản dup của socket.
    serverStream = fdopen(dup(serverSocket), "r");

    char choice[CHOICE_SIZE];
    while (1) {
        printMenu();
        readInputLine("Your choice: ", choice, sizeof choice);
        if (choice[0] == '1') {  // Send any string
            runStringMode();
        } else if (choice[0] == '2') {  // Send file content
            runFileMode();
        } else if (choice[0] == '3') {  // Exit
            quitClient();  // Bước 4: close() rồi thoát với mã 0
        } else {
            printf("Invalid choice.\n");
        }
    }
}
