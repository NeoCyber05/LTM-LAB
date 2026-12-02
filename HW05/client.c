/**
 * @file client.c
 * @brief Chương trình máy khách UDP thực hiện xác thực và gửi chuỗi để mã hóa SHA-256.
 *
 * Cú pháp chạy: ./client <IPAddress> <PortNumber>
 *
 * Giao tiếp qua giao thức UDP không hướng kết nối (connectionless).
 * Client đăng nhập bằng tài khoản người dùng, sau đó liên tục gửi các chuỗi
 * ký tự để nhận mã băm SHA-256 từ Server cho đến khi nhập lệnh "bye" hoặc chuỗi rỗng.
 */

#include <arpa/inet.h>
#include <netinet/in.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include <sys/socket.h>
#include <sys/time.h>
#include <unistd.h>

#include "protocol.h"

/* Thời gian chờ tối đa khi nhận dữ liệu từ máy chủ (giây) */
#define RECV_TIMEOUT_SEC 5

/* Socket UDP của Client */
static int clientSocket = -1;

/* Cấu trúc địa chỉ mạng của Server đích */
static struct sockaddr_in serverAddress;

/* Cờ in lại dữ liệu nhập khi stdin không phải là terminal (chạy qua pipe hoặc script chấm) */
static int shouldEchoInput = 0;

/**
 * @brief Đọc một dòng ký tự từ luồng nhập chuẩn (stdin).
 *
 * Hiển thị chuỗi nhắc (prompt), đọc dữ liệu bằng fgets và cắt bỏ ký tự xuống dòng thừa.
 * Nếu stdin được chuyển hướng từ tệp hoặc pipeline, hàm sẽ tự động in lại nội dung
 * để giữ đúng định dạng kịch bản kiểm thử.
 *
 * @param[in] prompt Chuỗi nhắc người dùng (ví dụ: "username: ", "password: ").
 * @param[out] outputBuffer Bộ đệm lưu trữ dòng vừa đọc.
 * @param[in] bufferSize Kích thước tối đa của bộ đệm.
 * @return 0 nếu đọc thành công, -1 nếu gặp kết thúc luồng dữ liệu (EOF).
 */
static int readLine(const char *prompt, char *outputBuffer, size_t bufferSize) {
    printf("%s", prompt);
    fflush(stdout);

    if (fgets(outputBuffer, (int)bufferSize, stdin) == NULL) {
        return -1;
    }
    trimNewline(outputBuffer);

    if (shouldEchoInput) {
        printf("%s\n", outputBuffer);
    }
    return 0;
}

/**
 * @brief Gửi thông điệp tới Server và chờ nhận phản hồi qua UDP socket.
 *
 * Do UDP là giao thức không kết nối, bất kỳ nguồn nào cũng có thể gửi datagram đến cổng
 * của Client. Hàm sử dụng vòng lặp kiểm tra địa chỉ nguồn (IP và Port) để chắc chắn
 * chỉ tiếp nhận gói tin phản hồi xuất phát từ chính Server đích.
 *
 * @param[in] message Nội dung thông điệp gửi lên Server.
 * @param[out] replyBuffer Bộ đệm lưu trữ phản hồi từ Server.
 * @param[in] bufferSize Kích thước tối đa của bộ đệm phản hồi.
 * @return 0 nếu gửi và nhận thành công, -1 nếu xảy ra lỗi mạng hoặc quá thời gian chờ (timeout).
 */
static int sendAndReceive(const char *message, char *replyBuffer, size_t bufferSize) {
    struct sockaddr_in senderAddress;
    socklen_t senderAddressLength;
    ssize_t bytesSent;
    ssize_t bytesReceived;

    /* Gửi datagram tới máy chủ mục tiêu */
    bytesSent = sendto(clientSocket, message, strlen(message), 0,
                       (struct sockaddr *)&serverAddress, sizeof(serverAddress));
    if (bytesSent < 0) {
        perror("sendto");
        return -1;
    }

    /* Vòng lặp nhận dữ liệu, lọc bỏ các gói tin rác không đến từ Server */
    for (;;) {
        senderAddressLength = sizeof(senderAddress);
        bytesReceived = recvfrom(clientSocket, replyBuffer, bufferSize - 1, 0,
                                 (struct sockaddr *)&senderAddress, &senderAddressLength);
        if (bytesReceived < 0) {
            fprintf(stderr, "Error: no response from server\n");
            return -1;
        }

        /* Kiểm tra gói tin có đúng là do Server phản hồi hay không */
        if (senderAddress.sin_addr.s_addr == serverAddress.sin_addr.s_addr &&
            senderAddress.sin_port == serverAddress.sin_port) {
            break;
        }
    }

    replyBuffer[bytesReceived] = '\0';
    trimNewline(replyBuffer);
    return 0;
}

/**
 * @brief Đóng socket và giải phóng tài nguyên trước khi kết thúc tiến trình.
 *
 * @param[in] exitCode Mã thoát của chương trình (EXIT_SUCCESS hoặc EXIT_FAILURE).
 */
static void cleanupAndExit(int exitCode) {
    if (clientSocket >= 0) {
        close(clientSocket);
    }
    exit(exitCode);
}

int main(int argc, char *argv[]) {
    char inputBuffer[BUFFER_SIZE];
    char replyBuffer[BUFFER_SIZE];
    struct timeval receiveTimeout;
    int serverPort;

    /* Kiểm tra số lượng tham số dòng lệnh */
    if (argc != 3) {
        fprintf(stderr, "Usage: %s <IPAddress> <PortNumber>\n", argv[0]);
        return 1;
    }

    /*
     * Bước 1: Khởi tạo và thiết lập địa chỉ máy chủ.
     * inet_pton() chuyển chuỗi IP dạng chấm sang dạng nhị phân theo Network Byte Order.
     * htons() chuyển đổi số hiệu cổng sang Network Byte Order (Big-Endian).
     */
    memset(&serverAddress, 0, sizeof(serverAddress));
    serverAddress.sin_family = AF_INET;
    if (inet_pton(AF_INET, argv[1], &serverAddress.sin_addr) != 1) {
        fprintf(stderr, "Error: invalid IPv4 address '%s'\n", argv[1]);
        return 1;
    }

    serverPort = parsePort(argv[2]);
    if (serverPort < 0) {
        fprintf(stderr, "Error: invalid port '%s' (must be 1 - 65535)\n", argv[2]);
        return 1;
    }
    serverAddress.sin_port = htons((unsigned short)serverPort);

    /*
     * Bước 2: Khởi tạo UDP socket (SOCK_DGRAM) trên nền IPv4 (AF_INET).
     */
    clientSocket = socket(AF_INET, SOCK_DGRAM, 0);
    if (clientSocket < 0) {
        perror("socket");
        return 1;
    }

    /*
     * Bước 3: Cấu hình thời gian chờ nhận dữ liệu (SO_RCVTIMEO).
     * Do UDP không có cơ chế báo nhận (ACK) tích hợp ở tầng transport, nếu gói tin bị thất lạc
     * hoặc máy chủ tắt, client sẽ bị treo vô hạn ở recvfrom() nếu không thiết lập timeout.
     */
    receiveTimeout.tv_sec = RECV_TIMEOUT_SEC;
    receiveTimeout.tv_usec = 0;
    if (setsockopt(clientSocket, SOL_SOCKET, SO_RCVTIMEO, &receiveTimeout, sizeof(receiveTimeout)) < 0) {
        perror("setsockopt");
        cleanupAndExit(1);
    }

    /* Nhận biết luồng nhập chuẩn có phải từ bàn phím trực tiếp hay không */
    shouldEchoInput = !isatty(STDIN_FILENO);

    /*
     * Bước 4: Giai đoạn 1 - Xác thực tài khoản người dùng với Server.
     * Lặp lại yêu cầu nhập username và password cho đến khi nhận được phản hồi "OK".
     */
    for (;;) {
        if (readLine("username: ", inputBuffer, sizeof(inputBuffer)) < 0) {
            cleanupAndExit(0);
        }
        if (inputBuffer[0] == '\0') {
            continue;
        }

        if (sendAndReceive(inputBuffer, replyBuffer, sizeof(replyBuffer)) < 0) {
            cleanupAndExit(1);
        }
        printf("%s\n", replyBuffer);

        /* Nếu server không yêu cầu nhập mật khẩu (ví dụ lỗi), tiếp tục vòng lặp */
        if (strcmp(replyBuffer, MSG_INSERT_PASS) != 0) {
            continue;
        }

        if (readLine("password: ", inputBuffer, sizeof(inputBuffer)) < 0) {
            cleanupAndExit(0);
        }

        if (sendAndReceive(inputBuffer, replyBuffer, sizeof(replyBuffer)) < 0) {
            cleanupAndExit(1);
        }
        printf("%s\n", replyBuffer);

        /* Đăng nhập thành công khi nhận phản hồi "OK" */
        if (strcmp(replyBuffer, MSG_OK) == 0) {
            break;
        }
    }

    /*
     * Bước 5: Giai đoạn 2 - Phiên làm việc sau đăng nhập.
     * Client liên tục gửi các chuỗi ký tự để server mã hóa SHA-256.
     * Kết thúc khi người dùng nhập chuỗi rỗng (Enter), lệnh "bye" hoặc nhấn Ctrl+D (EOF).
     */
    for (;;) {
        int isEndOfFile = readLine("", inputBuffer, sizeof(inputBuffer)) < 0;

        /* Thoát an toàn khi gặp chuỗi rỗng, "bye" hoặc kết thúc tệp tin */
        if (isEndOfFile || inputBuffer[0] == '\0' || strcmp(inputBuffer, CMD_BYE) == 0) {
            if (sendAndReceive(CMD_BYE, replyBuffer, sizeof(replyBuffer)) < 0) {
                cleanupAndExit(1);
            }
            printf("%s\n", replyBuffer);
            cleanupAndExit(0);
        }

        /* Gửi chuỗi ký tự cần băm SHA-256 lên máy chủ */
        if (sendAndReceive(inputBuffer, replyBuffer, sizeof(replyBuffer)) < 0) {
            cleanupAndExit(1);
        }
        printf("%s\n", replyBuffer);
    }

    /*
     * Bước 6: Đóng socket và dọn dẹp tài nguyên.
     */
    cleanupAndExit(0);
    return 0;
}
