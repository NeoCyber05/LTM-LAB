/*
 * client.c - UDP Chat Client (HW4)
 *
 * Mô tả:
 *   Client UDP gửi xâu nhập từ bàn phím tới server và hiển thị tin nhắn của
 *   client khác do server chuyển tiếp. Dùng select() để chờ đồng thời bàn phím
 *   và socket, nhờ đó tin nhắn đến được in ngay cả khi người dùng chưa nhập gì.
 *   Lặp lại cho tới khi người dùng nhập "@" hoặc "#".
 *
 * Cú pháp: ./client IPAddress PortNumber   (Ví dụ: ./client 127.0.0.1 5500)
 */

#include <stdio.h>          /* printf, perror, fgets, setvbuf */
#include <stdlib.h>         /* EXIT_SUCCESS, EXIT_FAILURE */
#include <string.h>         /* memset, strlen, strncmp */
#include <errno.h>          /* errno, EINTR */
#include <unistd.h>         /* close, STDIN_FILENO */
#include <sys/types.h>      /* ssize_t */
#include <sys/socket.h>     /* socket, sendto, recvfrom */
#include <sys/select.h>     /* select, fd_set */
#include <netinet/in.h>     /* sockaddr_in */
#include <arpa/inet.h>      /* htons */

#include "protocol.h"

#define EXPECTED_ARGC   3
#define PROMPT_TEXT     "[You]: "

/* Kết quả xử lý một sự kiện trong vòng lặp chính */
#define SESSION_CONTINUE    0
#define SESSION_EXIT        1
#define SESSION_REJECTED    2
#define SESSION_ERROR       3

/**
 * @brief In dấu nhắc nhập liệu.
 *
 * fflush bắt buộc: prompt không có '\n' nên sẽ nằm trong buffer stdout
 * cho tới khi flush, người dùng sẽ không thấy prompt.
 */
static void printPrompt(void) {
    printf(PROMPT_TEXT);
    fflush(stdout);
}

/**
 * @brief Gửi một xâu tới server dưới dạng một datagram UDP.
 *
 * @param[in] clientSocket  Socket UDP của client.
 * @param[in] message       Xâu cần gửi.
 * @param[in] messageLength Số byte cần gửi (không gửi kèm '\0').
 * @param[in] serverAddress Địa chỉ server.
 *
 * @return Số byte đã gửi, hoặc -1 nếu sendto() lỗi.
 */
static ssize_t sendToServer(int clientSocket, const char *message, size_t messageLength,
                            const struct sockaddr_in *serverAddress) {
    /* UDP: sendto() gửi trọn datagram hoặc lỗi, không có partial send như TCP. */
    ssize_t bytesSent = sendto(clientSocket, message, messageLength, 0,
                               (const struct sockaddr *)serverAddress,
                               sizeof(*serverAddress));
    if (bytesSent < 0) {
        perror("sendto");
    }
    return bytesSent;
}

/**
 * @brief Nhận và hiển thị một datagram từ server.
 *
 * @param[in] clientSocket Socket UDP của client.
 *
 * @return SESSION_REJECTED nếu server báo đầy, ngược lại SESSION_CONTINUE.
 */
static int handleServerMessage(int clientSocket) {
    char receiveBuffer[BUFFER_SIZE];
    struct sockaddr_in senderAddress;
    socklen_t senderAddressLength = sizeof(senderAddress);
    ssize_t bytesReceived;

    bytesReceived = recvfrom(clientSocket, receiveBuffer, BUFFER_SIZE - 1, 0,
                             (struct sockaddr *)&senderAddress, &senderAddressLength);
    if (bytesReceived < 0) {
        /* Trên Linux, UDP socket có thể nhận ECONNREFUSED nếu server chưa chạy
         * (ICMP port unreachable); báo lỗi nhưng vẫn tiếp tục phiên. */
        perror("recvfrom");
        return SESSION_CONTINUE;
    }
    receiveBuffer[bytesReceived] = '\0';

    /* '\r' đưa con trỏ về đầu dòng để tin nhắn in đè lên prompt đang chờ. */
    printf("\r%s\n", receiveBuffer);
    if (strncmp(receiveBuffer, MSG_FULL, strlen(MSG_FULL)) == 0) {
        return SESSION_REJECTED;
    }
    printPrompt();
    return SESSION_CONTINUE;
}

/**
 * @brief Đọc một dòng từ bàn phím và gửi tới server.
 *
 * @param[in] clientSocket  Socket UDP của client.
 * @param[in] serverAddress Địa chỉ server.
 *
 * @return SESSION_EXIT nếu người dùng nhập "@", "#" hoặc hết input (EOF),
 *         ngược lại SESSION_CONTINUE.
 */
static int handleUserInput(int clientSocket, const struct sockaddr_in *serverAddress) {
    char inputBuffer[BUFFER_SIZE];
    size_t inputLength;

    if (fgets(inputBuffer, sizeof(inputBuffer), stdin) == NULL) {
        sendToServer(clientSocket, EXIT_TOKEN_AT, strlen(EXIT_TOKEN_AT), serverAddress);
        return SESSION_EXIT;
    }

    inputLength = trimNewline(inputBuffer);
    if (inputLength == 0) {
        printPrompt();
        return SESSION_CONTINUE;
    }

    sendToServer(clientSocket, inputBuffer, inputLength, serverAddress);

    if (isExitToken(inputBuffer)) {
        printf("Disconnected from server. Goodbye!\n");
        return SESSION_EXIT;
    }
    printPrompt();
    return SESSION_CONTINUE;
}

/**
 * @brief Chương trình chính của UDP Chat Client.
 *
 * @param[in] argc Số tham số dòng lệnh (phải bằng EXPECTED_ARGC).
 * @param[in] argv argv[1] là địa chỉ IPv4 server, argv[2] là số hiệu cổng.
 *
 * @return EXIT_SUCCESS khi người dùng thoát bằng "@"/"#",
 *         EXIT_FAILURE nếu tham số sai, lỗi socket hoặc server đã đầy.
 */
int main(int argc, char *argv[]) {
    int clientSocket;
    int serverPort;
    int sessionState = SESSION_CONTINUE;
    struct sockaddr_in serverAddress;

    if (argc != EXPECTED_ARGC) {
        fprintf(stderr, "Usage: %s <IPAddress> <PortNumber>\n", argv[0]);
        return EXIT_FAILURE;
    }

    memset(&serverAddress, 0, sizeof(serverAddress));
    serverAddress.sin_family = AF_INET;
    if (!parseIpv4(argv[1], &serverAddress.sin_addr)) {
        fprintf(stderr, "Usage: %s <IPAddress> <PortNumber>\n", argv[0]);
        fprintf(stderr, "Error: Invalid IP address '%s'.\n", argv[1]);
        return EXIT_FAILURE;
    }
    serverPort = parsePort(argv[2]);
    if (serverPort < 0) {
        fprintf(stderr, "Usage: %s <IPAddress> <PortNumber>\n", argv[0]);
        fprintf(stderr, "Error: Invalid port number '%s' (must be %d-%d).\n",
                argv[2], MIN_PORT, MAX_PORT);
        return EXIT_FAILURE;
    }
    /* htons(): đổi port sang network byte order trước khi dùng trong sockaddr_in. */
    serverAddress.sin_port = htons((unsigned short)serverPort);

    /* Step 1: socket() - UDP, không cần bind: kernel tự gán port tạm khi sendto() đầu tiên. */
    if ((clientSocket = socket(AF_INET, SOCK_DGRAM, 0)) == -1) {
        perror("socket");
        return EXIT_FAILURE;
    }

    /* Step 2: sendto() CONNECT_TOKEN - UDP không có bắt tay, cần gói đầu tiên
     * để server ghi nhận IP:Port của client và cấp slot. */
    if (sendToServer(clientSocket, CONNECT_TOKEN, strlen(CONNECT_TOKEN), &serverAddress) < 0) {
        close(clientSocket);
        return EXIT_FAILURE;
    }

    /* Tắt buffer stdin: nếu stdio đọc trước nhiều dòng vào buffer nội bộ,
     * select() sẽ không báo stdin sẵn sàng nữa và các dòng còn lại bị kẹt. */
    setvbuf(stdin, NULL, _IONBF, 0);

    printf("Connected to server %s at port %d\n", argv[1], serverPort);
    printPrompt();

    /* Step 3: select() + recvfrom()/sendto() - chờ đồng thời bàn phím và socket. */
    while (sessionState == SESSION_CONTINUE) {
        fd_set readSet;
        int maxDescriptor = (clientSocket > STDIN_FILENO) ? clientSocket : STDIN_FILENO;

        /* select() sửa đổi readSet, phải khởi tạo lại mỗi vòng lặp. */
        FD_ZERO(&readSet);
        FD_SET(STDIN_FILENO, &readSet);
        FD_SET(clientSocket, &readSet);

        if (select(maxDescriptor + 1, &readSet, NULL, NULL, NULL) == -1) {
            if (errno == EINTR) {
                continue;
            }
            perror("select");
            sessionState = SESSION_ERROR;
            break;
        }

        if (FD_ISSET(clientSocket, &readSet)) {
            sessionState = handleServerMessage(clientSocket);
        }
        if (sessionState == SESSION_CONTINUE && FD_ISSET(STDIN_FILENO, &readSet)) {
            sessionState = handleUserInput(clientSocket, &serverAddress);
        }
    }

    /* Step 4: close() */
    close(clientSocket);
    return (sessionState == SESSION_EXIT) ? EXIT_SUCCESS : EXIT_FAILURE;
}
