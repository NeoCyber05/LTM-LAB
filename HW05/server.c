/**
 * @file server.c
 * @brief Chương trình máy chủ UDP phục vụ xác thực người dùng và mã hóa mật khẩu SHA-256.
 *
 * Cú pháp chạy: ./server <PortNumber>
 *
 * Mỗi Client được định danh độc lập bởi cặp địa chỉ (IP, Port) thu nhận từ recvfrom().
 * Máy chủ duy trì phiên làm việc riêng cho từng Client trong bảng phiên, nhờ đó
 * có thể phục vụ nhiều Client đồng thời trên một socket UDP duy nhất.
 */

#include <arpa/inet.h>
#include <netinet/in.h>
#include <signal.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include <sys/socket.h>
#include <time.h>
#include <unistd.h>

#include "account.h"
#include "protocol.h"

/* Tên tệp tin lưu trữ cơ sở dữ liệu tài khoản */
#define ACCOUNT_FILE "account.txt"

/* Số lượng phiên Client tối đa máy chủ hỗ trợ lưu trữ đồng thời */
#define MAX_SESSIONS 1024

/**
 * @enum SessionState
 * @brief Trạng thái phiên xác thực của một Client đối với máy chủ.
 */
typedef enum {
    STATE_WAIT_USER = 0, /* Đang chờ Client gửi tên đăng nhập (username) */
    STATE_WAIT_PASS,     /* Đã nhận username hợp lệ, đang chờ mật khẩu (password) */
    STATE_LOGGED_IN      /* Đã xác thực thành công, sẵn sàng nhận xâu ký tự để băm SHA-256 */
} SessionState;

/**
 * @struct ClientSession
 * @brief Bản ghi lưu trữ trạng thái phiên làm việc riêng của từng Client.
 */
typedef struct {
    int inUse;                          /* Cờ đánh dấu slot đang hoạt động (1) hay còn trống (0) */
    struct sockaddr_in clientAddress;   /* Địa chỉ mạng (IP, Port) dùng làm khóa định danh Client */
    SessionState sessionState;          /* Trạng thái xác thực hiện thời của phiên */
    char username[MAX_FIELD_LENGTH];    /* Tên tài khoản liên kết với phiên */
    time_t lastActiveTime;              /* Dấu thời gian hoạt động gần nhất để thu hồi slot cũ (LRU) */
} ClientSession;

/* Danh sách phiên làm việc của các Client đang kết nối */
static ClientSession sessionList[MAX_SESSIONS];

/* Socket UDP chính của máy chủ */
static int serverSocket = -1;

/* Cờ điều khiển vòng lặp chạy của máy chủ */
static volatile sig_atomic_t isRunning = 1;

/**
 * @brief Bộ xử lý tín hiệu ngắt (SIGINT, SIGTERM) cho Server.
 *
 * Đặt cờ isRunning = 0 để thoát vòng lặp chính của server một cách êm thuận (graceful shutdown),
 * đóng socket và dọn dẹp tài nguyên trước khi kết thúc tiến trình.
 *
 * @param[in] signalNumber Mã định danh tín hiệu nhận được từ hệ điều hành.
 */
static void handleSignal(int signalNumber) {
    (void)signalNumber;
    isRunning = 0;
}

/**
 * @brief So sánh hai địa chỉ socket IPv4 xem có cùng thuộc một Client hay không.
 *
 * Hai địa chỉ coi là trùng nhau nếu có cùng IPv4 và cùng số hiệu cổng (sin_port).
 *
 * @param[in] firstAddress Con trỏ tới địa chỉ sockaddr_in thứ nhất.
 * @param[in] secondAddress Con trỏ tới địa chỉ sockaddr_in thứ hai.
 * @return 1 nếu hai địa chỉ giống nhau hoàn toàn, 0 nếu khác nhau.
 */
static int isSameAddress(const struct sockaddr_in *firstAddress, const struct sockaddr_in *secondAddress) {
    return firstAddress->sin_addr.s_addr == secondAddress->sin_addr.s_addr &&
           firstAddress->sin_port == secondAddress->sin_port;
}

/**
 * @brief Tra cứu hoặc cấp phát một phiên làm việc mới cho Client theo địa chỉ mạng.
 *
 * Trong giao thức không kết nối UDP, Server không có kết nối TCP liên tục. Do đó,
 * Server sử dụng cặp (IP, Ephemeral Port) để quản lý phiên độc lập. Nếu danh sách phiên
 * bị đầy, vị trí có thời gian hoạt động cũ nhất (Least Recently Used) sẽ được tái sử dụng.
 *
 * @param[in] clientAddress Địa chỉ mạng sockaddr_in của Client gửi gói tin tới.
 * @return Con trỏ tới cấu trúc ClientSession của Client đó.
 */
static ClientSession *getClientSession(const struct sockaddr_in *clientAddress) {
    ClientSession *freeSlot = NULL;
    ClientSession *oldestSession = NULL;
    int index;

    for (index = 0; index < MAX_SESSIONS; index++) {
        ClientSession *current = &sessionList[index];
        if (current->inUse) {
            if (isSameAddress(&current->clientAddress, clientAddress)) {
                return current;
            }
            if (oldestSession == NULL || current->lastActiveTime < oldestSession->lastActiveTime) {
                oldestSession = current;
            }
        } else if (freeSlot == NULL) {
            freeSlot = current;
        }
    }

    /* Nếu hết slot trống, thu hồi lại slot của Client đã lâu nhất không hoạt động */
    if (freeSlot == NULL) {
        freeSlot = oldestSession;
    }

    memset(freeSlot, 0, sizeof(*freeSlot));
    freeSlot->inUse = 1;
    freeSlot->clientAddress = *clientAddress;
    freeSlot->sessionState = STATE_WAIT_USER;
    return freeSlot;
}

/**
 * @brief Xử lý khi Client đang ở trạng thái chờ gửi tên đăng nhập.
 *
 * @param[in,out] session Con trỏ phiên làm việc của Client.
 * @param[in] message Nội dung thông điệp Client gửi lên (username).
 * @param[out] replyBuffer Bộ đệm chứa chuỗi phản hồi gửi về cho Client.
 * @param[in] bufferSize Kích thước tối đa của bộ đệm phản hồi.
 */
static void handleWaitUsername(ClientSession *session, const char *message, char *replyBuffer, size_t bufferSize) {
    if (message[0] == '\0') {
        snprintf(replyBuffer, bufferSize, "%s", MSG_NOT_OK);
        return;
    }

    /* Lưu username và chuyển phiên sang trạng thái chờ nhận mật khẩu */
    strncpy(session->username, message, sizeof(session->username) - 1);
    session->username[sizeof(session->username) - 1] = '\0';
    session->sessionState = STATE_WAIT_PASS;
    snprintf(replyBuffer, bufferSize, "%s", MSG_INSERT_PASS);
}

/**
 * @brief Xử lý khi Client đang ở trạng thái chờ gửi mật khẩu.
 *
 * Kiểm tra tài khoản trong cơ sở dữ liệu:
 * - Tài khoản không tồn tại: phản hồi Not OK.
 * - Tài khoản bị khóa (status = 0): phản hồi Account not ready.
 * - Mật khẩu đúng: phản hồi OK và chuyển sang trạng thái đã đăng nhập.
 * - Mật khẩu sai: tăng số lần sai. Nếu đạt MAX_WRONG_ATTEMPTS (3 lần liên tiếp),
 *   tài khoản sẽ bị chuyển status = 0, lưu lại tệp và phản hồi Account is blocked.
 *
 * @param[in,out] session Con trỏ phiên làm việc của Client.
 * @param[in] message Nội dung thông điệp Client gửi lên (password).
 * @param[out] replyBuffer Bộ đệm chứa chuỗi phản hồi.
 * @param[in] bufferSize Kích thước bộ đệm.
 */
static void handleWaitPassword(ClientSession *session, const char *message, char *replyBuffer, size_t bufferSize) {
    Account *accountPtr = findAccount(session->username);

    /* Dù kết quả thế nào thì nếu chưa đăng nhập thành công cũng quay về chờ username mới */
    session->sessionState = STATE_WAIT_USER;

    if (accountPtr == NULL) {
        snprintf(replyBuffer, bufferSize, "%s", MSG_NOT_OK);
        return;
    }

    /* Tài khoản bị khóa (status = 0) thì từ chối ngay mà không cần kiểm tra mật khẩu */
    if (accountPtr->status != STATUS_ACTIVE) {
        snprintf(replyBuffer, bufferSize, "%s", MSG_NOT_READY);
        return;
    }

    if (strcmp(accountPtr->password, message) == 0) {
        /* Đăng nhập thành công: đặt lại số lần nhập sai và chuyển sang STATE_LOGGED_IN */
        accountPtr->wrongCount = 0;
        session->sessionState = STATE_LOGGED_IN;
        snprintf(replyBuffer, bufferSize, "%s", MSG_OK);
        return;
    }

    /* Đăng nhập sai: tăng bộ đếm số lần sai liên tiếp của tài khoản */
    accountPtr->wrongCount++;
    if (accountPtr->wrongCount >= MAX_WRONG_ATTEMPTS) {
        accountPtr->status = STATUS_BLOCKED;
        accountPtr->wrongCount = 0;
        if (saveAccounts(ACCOUNT_FILE) != 0) {
            perror("[Server] saveAccounts");
        }
        printf("[Server] Account '%s' has been blocked.\n", accountPtr->username);
        snprintf(replyBuffer, bufferSize, "%s", MSG_BLOCKED);
    } else {
        snprintf(replyBuffer, bufferSize, "%s", MSG_NOT_OK);
    }
}

/**
 * @brief Tính toán mã băm SHA-256 bằng lệnh hệ thống Linux (sha256sum) qua popen().
 *
 * Do chuỗi inputString đã được sàng lọc chặt chẽ qua hàm isAlnumString() (chỉ gồm [a-zA-Z0-9]),
 * nên việc thực thi lệnh shell hoàn toàn an toàn, không có nguy cơ Command Injection.
 *
 * @param[in] inputString Chuỗi ký tự cần băm.
 * @param[out] outputHex Bộ đệm nhận kết quả chuỗi hex 64 ký tự chữ thường.
 * @param[in] bufferSize Kích thước tối đa của bộ đệm outputHex (tối thiểu 65 bytes).
 * @return 0 nếu băm thành công, -1 nếu xảy ra lỗi thực thi lệnh.
 */
static int computeSha256Linux(const char *inputString, char *outputHex, size_t bufferSize) {
    char command[BUFFER_SIZE + 64];
    FILE *pipeFile;

    if (outputHex == NULL || bufferSize < 65) {
        return -1;
    }

    /* Sử dụng printf '%s' để không tự động thêm ký tự xuống dòng '\n' vào nội dung cần băm */
    snprintf(command, sizeof(command), "printf '%%s' '%s' | sha256sum", inputString);
    pipeFile = popen(command, "r");
    if (pipeFile == NULL) {
        return -1;
    }

    /* Lệnh sha256sum trả về chuỗi định dạng: "<64_hex_chars>  -\n" */
    if (fscanf(pipeFile, "%64s", outputHex) != 1) {
        pclose(pipeFile);
        return -1;
    }

    pclose(pipeFile);
    outputHex[64] = '\0';
    return 0;
}

/**
 * @brief Xử lý khi Client đã đăng nhập thành công.
 *
 * Cho phép Client gửi:
 * - Chuỗi rỗng hoặc "bye": Đăng xuất, phản hồi "Goodbye <username>".
 * - Chuỗi chữ và số ([a-zA-Z0-9]): Tính toán mã băm SHA-256 qua lệnh Linux sha256sum.
 * - Chuỗi chứa ký tự đặc biệt hoặc khoảng trắng: Phản hồi "Error".
 *
 * @param[in,out] session Con trỏ phiên làm việc của Client.
 * @param[in] message Nội dung chuỗi người dùng gửi lên.
 * @param[out] replyBuffer Bộ đệm phản hồi.
 * @param[in] bufferSize Kích thước bộ đệm phản hồi.
 */
static void handleLoggedIn(ClientSession *session, const char *message, char *replyBuffer, size_t bufferSize) {
    if (message[0] == '\0' || strcmp(message, CMD_BYE) == 0) {
        snprintf(replyBuffer, bufferSize, "%s %s", MSG_GOODBYE, session->username);
        session->sessionState = STATE_WAIT_USER;
        session->username[0] = '\0';
        return;
    }

    if (isAlnumString(message)) {
        char hashHex[65];
        if (computeSha256Linux(message, hashHex, sizeof(hashHex)) == 0) {
            snprintf(replyBuffer, bufferSize, "%s", hashHex);
        } else {
            snprintf(replyBuffer, bufferSize, "%s", MSG_ERROR);
        }
    } else {
        snprintf(replyBuffer, bufferSize, "%s", MSG_ERROR);
    }
}

/**
 * @brief Điều phối xử lý gói tin từ Client tùy theo trạng thái phiên làm việc hiện tại.
 *
 * @param[in,out] session Con trỏ phiên làm việc của Client gửi gói tin.
 * @param[in] message Nội dung gói tin đã cắt tỉa khoảng trắng cuối.
 * @param[out] replyBuffer Bộ đệm chứa thông điệp phản hồi.
 * @param[in] bufferSize Kích thước bộ đệm phản hồi.
 */
static void processClientMessage(ClientSession *session, const char *message, char *replyBuffer, size_t bufferSize) {
    switch (session->sessionState) {
    case STATE_WAIT_USER:
        handleWaitUsername(session, message, replyBuffer, bufferSize);
        break;
    case STATE_WAIT_PASS:
        handleWaitPassword(session, message, replyBuffer, bufferSize);
        break;
    case STATE_LOGGED_IN:
        handleLoggedIn(session, message, replyBuffer, bufferSize);
        break;
    }
}

int main(int argc, char *argv[]) {
    struct sockaddr_in serverAddress;
    struct sockaddr_in clientAddress;
    socklen_t clientAddressLength;
    char receiveBuffer[BUFFER_SIZE];
    char replyBuffer[BUFFER_SIZE];
    struct sigaction signalAction;
    int serverPort;

    /* Kiểm tra số lượng và tính hợp lệ của tham số dòng lệnh */
    if (argc != 2 || (serverPort = parsePort(argv[1])) < 0) {
        fprintf(stderr, "Usage: %s <PortNumber>\n", argv[0]);
        fprintf(stderr, "  PortNumber must be an integer in range 1 - 65535\n");
        return 1;
    }

    /* Thiết lập đệm theo dòng cho stdout để nhật ký console xuất hiện ngay lập tức */
    setvbuf(stdout, NULL, _IOLBF, 0);

    /* Nạp danh sách tài khoản từ tệp cơ sở dữ liệu vào bộ nhớ */
    if (loadAccounts(ACCOUNT_FILE) < 0) {
        fprintf(stderr, "[Server] Cannot open '%s'\n", ACCOUNT_FILE);
        return 1;
    }

    /*
     * Bước 1: Khởi tạo socket UDP (SOCK_DGRAM) trên nền IPv4 (AF_INET).
     * Socket này sẽ được dùng để vừa nhận datagram vừa gửi trả kết quả.
     */
    serverSocket = socket(AF_INET, SOCK_DGRAM, 0);
    if (serverSocket < 0) {
        perror("socket");
        return 1;
    }

    /*
     * Bước 2: Thiết lập cấu trúc địa chỉ máy chủ và gắn (bind) socket vào cổng.
     * htons() chuyển đổi port sang Network Byte Order trước khi gán.
     * htonl(INADDR_ANY) cho phép server chấp nhận gói tin từ mọi card mạng khả dụng.
     */
    memset(&serverAddress, 0, sizeof(serverAddress));
    serverAddress.sin_family = AF_INET;
    serverAddress.sin_addr.s_addr = htonl(INADDR_ANY);
    serverAddress.sin_port = htons((unsigned short)serverPort);

    if (bind(serverSocket, (struct sockaddr *)&serverAddress, sizeof(serverAddress)) < 0) {
        perror("bind");
        close(serverSocket);
        return 1;
    }

    /*
     * Bước 3: Đăng ký hàm xử lý tín hiệu ngắt SIGINT, SIGTERM.
     * Không sử dụng cờ SA_RESTART để lệnh recvfrom() bị ngắt (trả về EINTR)
     * khi người dùng bấm Ctrl+C, giúp vòng lặp kết thúc sạch sẽ.
     */
    memset(&signalAction, 0, sizeof(signalAction));
    signalAction.sa_handler = handleSignal;
    sigemptyset(&signalAction.sa_mask);
    sigaction(SIGINT, &signalAction, NULL);
    sigaction(SIGTERM, &signalAction, NULL);

    printf("[Server] UDP server is running on port %d...\n", serverPort);

    /*
     * Bước 4: Vòng lặp nhận dữ liệu datagram từ Client, xử lý và gửi phản hồi.
     */
    while (isRunning) {
        ClientSession *currentSession;
        ssize_t bytesReceived;
        ssize_t bytesSent;
        char clientIpString[INET_ADDRSTRLEN];

        clientAddressLength = sizeof(clientAddress);
        bytesReceived = recvfrom(serverSocket, receiveBuffer, BUFFER_SIZE - 1, 0,
                                 (struct sockaddr *)&clientAddress, &clientAddressLength);
        if (bytesReceived < 0) {
            if (isRunning) {
                perror("recvfrom");
            }
            continue;
        }

        /* Đảm bảo xâu kết thúc bằng ký tự null và loại bỏ ký tự xuống dòng thừa */
        receiveBuffer[bytesReceived] = '\0';
        trimNewline(receiveBuffer);

        /* Tra cứu phiên làm việc của Client theo địa chỉ IP và Port */
        currentSession = getClientSession(&clientAddress);
        currentSession->lastActiveTime = time(NULL);

        /* Xử lý nội dung gói tin dựa trên trạng thái phiên */
        processClientMessage(currentSession, receiveBuffer, replyBuffer, sizeof(replyBuffer));

        /* Ghi log hoạt động ra màn hình server */
        inet_ntop(AF_INET, &clientAddress.sin_addr, clientIpString, sizeof(clientIpString));
        printf("[%s:%d] recv: \"%s\" -> send: \"%s\"\n",
               clientIpString, ntohs(clientAddress.sin_port), receiveBuffer, replyBuffer);

        /*
         * Bước 5: Gửi thông điệp phản hồi về cho Client tương ứng qua sendto().
         */
        bytesSent = sendto(serverSocket, replyBuffer, strlen(replyBuffer), 0,
                           (struct sockaddr *)&clientAddress, clientAddressLength);
        if (bytesSent < 0) {
            perror("sendto");
        }
    }

    /*
     * Bước 6: Đóng socket và giải phóng tài nguyên hệ thống khi tắt máy chủ.
     */
    printf("\n[Server] Shutting down...\n");
    close(serverSocket);
    return 0;
}
