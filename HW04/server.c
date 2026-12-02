/*
 * server.c - UDP Chat Server (HW4)
 *
 * Mô tả:
 *   Server UDP chạy ở cổng truyền qua tham số dòng lệnh, phục vụ tối đa
 *   MAX_CLIENTS client.
 *   - Xâu hợp lệ (chỉ chữ cái/chữ số): hiển thị lên server và chuyển tiếp
 *     cho client còn lại kèm IP:Port của client gửi.
 *   - Xâu không hợp lệ: KHÔNG hiển thị trên server (theo đề bài), gửi
 *     MSG_INVALID về client gửi.
 *   - "@" hoặc "#": giải phóng slot và báo cho client còn lại.
 *   - Client mới khi đã đủ MAX_CLIENTS: nhận MSG_FULL.
 *
 * Cú pháp: ./server PortNumber   (Ví dụ: ./server 5500)
 */

#include <stdio.h>          /* printf, perror, fprintf, snprintf */
#include <stdlib.h>         /* EXIT_SUCCESS, EXIT_FAILURE */
#include <string.h>         /* memset, strcmp, strlen */
#include <errno.h>          /* errno, EINTR */
#include <signal.h>         /* sigaction, SIGINT, SIGTERM */
#include <unistd.h>         /* close */
#include <sys/types.h>      /* ssize_t */
#include <sys/socket.h>     /* socket, bind, recvfrom, sendto */
#include <netinet/in.h>     /* sockaddr_in, INADDR_ANY */
#include <arpa/inet.h>      /* htons, htonl */

#include "protocol.h"

#define EXPECTED_ARGC       2
#define NO_SLOT             (-1)
#define FORWARD_BUFFER_SIZE (BUFFER_SIZE + ADDRESS_STR_SIZE + 16)   /* "[ip:port]: " + xâu */

static ClientSlot clientSlots[MAX_CLIENTS];

/* Chỉ ghi kiểu sig_atomic_t trong signal handler mới an toàn (async-signal-safe). */
static volatile sig_atomic_t isStopRequested = 0;

/**
 * @brief Signal handler cho SIGINT/SIGTERM: bật cờ để vòng lặp chính dừng.
 *
 * @param[in] signalNumber Số hiệu tín hiệu (không dùng).
 */
static void handleStopSignal(int signalNumber) {
    (void)signalNumber;
    isStopRequested = 1;
}

/**
 * @brief Cài handler dừng server cho SIGINT và SIGTERM.
 *
 * Cần thiết vì khi server chạy nền trong shell non-interactive (như script chấm),
 * SIGINT mặc định bị ignore -> kill -INT không dừng được server.
 * Không đặt SA_RESTART để recvfrom() đang block bị ngắt với EINTR,
 * nhờ đó vòng lặp chính kiểm tra được cờ dừng.
 *
 * @return 0 nếu thành công, -1 nếu sigaction() lỗi.
 */
static int installStopHandler(void) {
    struct sigaction stopAction;

    memset(&stopAction, 0, sizeof(stopAction));
    stopAction.sa_handler = handleStopSignal;
    sigemptyset(&stopAction.sa_mask);
    stopAction.sa_flags = 0;

    if (sigaction(SIGINT, &stopAction, NULL) == -1) {
        return -1;
    }
    if (sigaction(SIGTERM, &stopAction, NULL) == -1) {
        return -1;
    }
    return 0;
}

/**
 * @brief Tìm slot đang giữ địa chỉ client cho trước.
 *
 * @param[in] clientAddress Địa chỉ IP:Port của client gửi datagram.
 *
 * @return Chỉ số slot, hoặc NO_SLOT nếu client chưa đăng ký.
 */
static int findClientSlot(const struct sockaddr_in *clientAddress) {
    int slotIndex;

    for (slotIndex = 0; slotIndex < MAX_CLIENTS; slotIndex++) {
        if (clientSlots[slotIndex].isUsed
            && isSameAddress(&clientSlots[slotIndex].clientAddress, clientAddress)) {
            return slotIndex;
        }
    }
    return NO_SLOT;
}

/**
 * @brief Đăng ký client mới vào slot trống đầu tiên.
 *
 * @param[in] clientAddress Địa chỉ IP:Port của client mới.
 *
 * @return Chỉ số slot vừa cấp, hoặc NO_SLOT nếu server đã đầy.
 */
static int registerClient(const struct sockaddr_in *clientAddress) {
    int slotIndex;

    for (slotIndex = 0; slotIndex < MAX_CLIENTS; slotIndex++) {
        if (!clientSlots[slotIndex].isUsed) {
            clientSlots[slotIndex].isUsed = 1;
            clientSlots[slotIndex].clientAddress = *clientAddress;
            return slotIndex;
        }
    }
    return NO_SLOT;
}

/**
 * @brief Tìm client còn lại (khác client gửi) đang kết nối.
 *
 * @param[in] senderSlot Slot của client gửi.
 *
 * @return Chỉ số slot của client còn lại, hoặc NO_SLOT nếu không có.
 */
static int findPeerSlot(int senderSlot) {
    int slotIndex;

    for (slotIndex = 0; slotIndex < MAX_CLIENTS; slotIndex++) {
        if (slotIndex != senderSlot && clientSlots[slotIndex].isUsed) {
            return slotIndex;
        }
    }
    return NO_SLOT;
}

/**
 * @brief Gửi một xâu tới địa chỉ đích dưới dạng một datagram UDP.
 *
 * UDP giữ nguyên ranh giới datagram: sendto() gửi trọn gói hoặc lỗi,
 * không có partial send như TCP nên không cần vòng lặp gửi lại.
 *
 * @param[in] serverSocket          Socket UDP của server.
 * @param[in] message               Xâu cần gửi (không gửi kèm '\0').
 * @param[in] destinationAddress    Địa chỉ client nhận.
 */
static void sendMessage(int serverSocket, const char *message,
                        const struct sockaddr_in *destinationAddress) {
    ssize_t bytesSent = sendto(serverSocket, message, strlen(message), 0,
                               (const struct sockaddr *)destinationAddress,
                               sizeof(*destinationAddress));
    if (bytesSent < 0) {
        perror("sendto");
    }
}

/**
 * @brief Xử lý client gửi token thoát: giải phóng slot và báo cho client còn lại.
 *
 * @param[in] serverSocket  Socket UDP của server.
 * @param[in] senderSlot    Slot của client thoát.
 * @param[in] senderText    Xâu "ip:port" của client thoát.
 * @param[in] exitToken     Token thoát nhận được ("@" hoặc "#").
 */
static void handleDisconnect(int serverSocket, int senderSlot,
                             const char *senderText, const char *exitToken) {
    char noticeBuffer[FORWARD_BUFFER_SIZE];
    int peerSlot;

    printf("[Server] Client %d (%s) disconnected (exit token '%s').\n",
           senderSlot + 1, senderText, exitToken);
    fflush(stdout);
    clientSlots[senderSlot].isUsed = 0;

    peerSlot = findPeerSlot(senderSlot);
    if (peerSlot != NO_SLOT) {
        snprintf(noticeBuffer, sizeof(noticeBuffer),
                 "[Server] Client %s has left the chat.", senderText);
        sendMessage(serverSocket, noticeBuffer, &clientSlots[peerSlot].clientAddress);
    }
}

/**
 * @brief Xử lý tin nhắn thường: lọc ký tự, hiển thị và chuyển tiếp.
 *
 * @param[in] serverSocket  Socket UDP của server.
 * @param[in] senderSlot    Slot của client gửi.
 * @param[in] senderText    Xâu "ip:port" của client gửi.
 * @param[in] message       Nội dung tin nhắn (đã bỏ ký tự xuống dòng, không rỗng).
 */
static void handleChatMessage(int serverSocket, int senderSlot,
                              const char *senderText, const char *message) {
    char forwardBuffer[FORWARD_BUFFER_SIZE];
    int peerSlot;

    /* Đề bài yêu cầu không hiển thị xâu không hợp lệ phía server, chỉ báo lỗi về client gửi. */
    if (!isAlphanumericString(message)) {
        sendMessage(serverSocket, MSG_INVALID, &clientSlots[senderSlot].clientAddress);
        return;
    }

    printf("[Client %d (%s)]: %s\n", senderSlot + 1, senderText, message);
    fflush(stdout);

    peerSlot = findPeerSlot(senderSlot);
    if (peerSlot != NO_SLOT) {
        snprintf(forwardBuffer, sizeof(forwardBuffer), "[%s]: %s", senderText, message);
        sendMessage(serverSocket, forwardBuffer, &clientSlots[peerSlot].clientAddress);
    }
}

/**
 * @brief Chương trình chính của UDP Chat Server.
 *
 * @param[in] argc Số tham số dòng lệnh (phải bằng EXPECTED_ARGC).
 * @param[in] argv argv[1] là số hiệu cổng server.
 *
 * @return EXIT_SUCCESS khi dừng bằng SIGINT/SIGTERM,
 *         EXIT_FAILURE nếu tham số sai hoặc khởi tạo socket lỗi.
 */
int main(int argc, char *argv[]) {
    int serverSocket;
    int serverPort;
    struct sockaddr_in serverAddress;
    struct sockaddr_in clientAddress;
    socklen_t clientAddressLength;
    char receiveBuffer[BUFFER_SIZE];
    char senderText[ADDRESS_STR_SIZE];
    ssize_t bytesReceived;

    if (argc != EXPECTED_ARGC) {
        fprintf(stderr, "Usage: %s <PortNumber>\n", argv[0]);
        return EXIT_FAILURE;
    }
    serverPort = parsePort(argv[1]);
    if (serverPort < 0) {
        fprintf(stderr, "Usage: %s <PortNumber>\n", argv[0]);
        fprintf(stderr, "Error: Invalid port number '%s' (must be %d-%d).\n",
                argv[1], MIN_PORT, MAX_PORT);
        return EXIT_FAILURE;
    }

    /* Step 1: socket() - SOCK_DGRAM: UDP, không kết nối, một socket phục vụ mọi client. */
    if ((serverSocket = socket(AF_INET, SOCK_DGRAM, 0)) == -1) {
        perror("socket");
        return EXIT_FAILURE;
    }

    /* Step 2: bind() - htons()/htonl() đổi port và địa chỉ sang network byte order.
     * INADDR_ANY: nhận datagram trên mọi interface của máy. */
    memset(&serverAddress, 0, sizeof(serverAddress));
    serverAddress.sin_family = AF_INET;
    serverAddress.sin_port = htons((unsigned short)serverPort);
    serverAddress.sin_addr.s_addr = htonl(INADDR_ANY);

    if (bind(serverSocket,
             (struct sockaddr *)&serverAddress,
             sizeof(serverAddress)) == -1) {
        perror("bind");
        close(serverSocket);
        return EXIT_FAILURE;
    }

    if (installStopHandler() == -1) {
        perror("sigaction");
        close(serverSocket);
        return EXIT_FAILURE;
    }

    memset(clientSlots, 0, sizeof(clientSlots));
    printf("[Server] UDP Server is running on port %d...\n", serverPort);
    /* fflush sau mỗi printf: stdout bị full-buffered khi chuyển hướng ra file/pipe
     * (script chấm đọc log), không flush thì log trống khi server bị kill. */
    fflush(stdout);

    /* Step 3: recvfrom()/sendto() - vòng lặp nhận datagram và xử lý theo giao thức. */
    while (!isStopRequested) {
        int senderSlot;
        size_t messageLength;

        clientAddressLength = sizeof(clientAddress);
        /* Đọc tối đa BUFFER_SIZE - 1 byte để chừa chỗ cho '\0'.
         * recvfrom() block cho tới khi có datagram hoặc bị tín hiệu ngắt (EINTR). */
        bytesReceived = recvfrom(serverSocket, receiveBuffer, BUFFER_SIZE - 1, 0,
                                 (struct sockaddr *)&clientAddress, &clientAddressLength);
        if (bytesReceived < 0) {
            if (errno != EINTR) {
                perror("recvfrom");
            }
            continue;
        }
        receiveBuffer[bytesReceived] = '\0';
        messageLength = trimNewline(receiveBuffer);
        formatAddress(&clientAddress, senderText, sizeof(senderText));

        /* UDP không có accept(): client mới được nhận diện qua IP:Port lần đầu gửi tới. */
        senderSlot = findClientSlot(&clientAddress);
        if (senderSlot == NO_SLOT) {
            senderSlot = registerClient(&clientAddress);
            if (senderSlot == NO_SLOT) {
                sendMessage(serverSocket, MSG_FULL, &clientAddress);
                continue;
            }
            printf("[Server] Client %d connected from %s\n", senderSlot + 1, senderText);
            fflush(stdout);
        }

        /* CONNECT_TOKEN chỉ dùng để đăng ký slot, không phải tin nhắn chat. */
        if (strcmp(receiveBuffer, CONNECT_TOKEN) == 0 || messageLength == 0) {
            continue;
        }

        if (isExitToken(receiveBuffer)) {
            handleDisconnect(serverSocket, senderSlot, senderText, receiveBuffer);
        } else {
            handleChatMessage(serverSocket, senderSlot, senderText, receiveBuffer);
        }
    }

    /* Step 4: close() - giải phóng socket khi nhận SIGINT/SIGTERM. */
    printf("[Server] Shutting down.\n");
    fflush(stdout);
    close(serverSocket);
    return EXIT_SUCCESS;
}
