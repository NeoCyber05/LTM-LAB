#include "chat.h"
#include <arpa/inet.h>
#include <errno.h>
#include <pthread.h>
#include <signal.h>
#include <stdio.h>
#include <sys/time.h>
#include <unistd.h>

#define MAX_ONLINE 64
#define LISTEN_BACKLOG 16
#define SEND_TIMEOUT_SECONDS 5
#define HASH_CAPACITY 65

typedef struct {
    int connectionSocket;
    pthread_mutex_t writeMutex;
    char username[MAX_USER_LEN + 1];
    unsigned references;
} Connection;

static pthread_mutex_t stateMutex = PTHREAD_MUTEX_INITIALIZER;
static Connection *online[MAX_ONLINE];

/**
 * @brief Bỏ một tham chiếu tới kết nối; giải phóng khi không còn ai giữ.
 *
 * Luồng chuyển tiếp giữ một tham chiếu để socket và writeMutex còn sống
 * sau khi nó đã mở stateMutex.
 *
 * @param[in] connection Kết nối cần bỏ tham chiếu.
 */
static void releaseConnection(Connection *connection) {
    pthread_mutex_lock(&stateMutex);
    int last = --connection->references == 0;
    pthread_mutex_unlock(&stateMutex);
    if (last) {
        close(connection->connectionSocket);
        pthread_mutex_destroy(&connection->writeMutex);
        free(connection);
    }
}

/**
 * @brief Gửi trọn một frame dưới khóa ghi riêng của socket.
 *
 * Frame gửi dở làm lệch luồng byte của phía nhận nên socket bị shutdown khi lỗi.
 *
 * @param[in] connection Kết nối đích.
 * @param[in] header     Dòng lệnh, không chứa '
'.
 * @param[in] body       Dữ liệu kèm theo, NULL nếu không có.
 * @param[in] length     Số byte của body.
 * @return 0 nếu gửi đủ, -1 nếu lỗi socket.
 */
static int sendFrame(Connection *connection, const char *header,
                     const void *body, size_t length) {
    pthread_mutex_lock(&connection->writeMutex);
    int result = send_msg(connection->connectionSocket, header, body, length);
    if (result < 0) {
        shutdown(connection->connectionSocket, SHUT_RDWR);
    }
    pthread_mutex_unlock(&connection->writeMutex);
    return result;
}

/**
 * @brief Tìm tài khoản trong account.txt. Caller phải giữ stateMutex.
 *
 * @param[in]  username Tên tài khoản cần tìm.
 * @param[out] hash     SHA-256 hex đã lưu, sức chứa HASH_CAPACITY.
 * @return 1 nếu tìm thấy, 0 nếu chưa có, -1 nếu lỗi đọc file.
 */
static int findAccount(const char *username, char *hash) {
    FILE *file = fopen(ACCOUNT_FILE, "r");
    char line[MAX_HEADER_LEN + 1], storedName[MAX_USER_LEN + 1];
    int found = 0;
    if (!file) {
        /* Chưa có account.txt nghĩa là chưa ai đăng ký, không phải lỗi. */
        return errno == ENOENT ? 0 : -1;
    }
    while (fgets(line, sizeof line, file)) {
        /* Dòng sai định dạng: file hỏng, báo lỗi thay vì đoán. */
        if (sscanf(line, "%20s %64s", storedName, hash) != 2) {
            found = -1;
            break;
        }
        if (strcmp(storedName, username) == 0) {
            found = 1;
            break;
        }
    }
    if (ferror(file)) {
        found = -1;
    }
    fclose(file);
    return found;
}

/**
 * @brief Tìm ô trong bảng online. Caller phải giữ stateMutex.
 *
 * @param[in] name Tên user cần tìm; NULL để tìm ô trống.
 * @return Chỉ số ô, hoặc -1 nếu không có.
 */
static int findSlot(const char *name) {
    for (int index = 0; index < MAX_ONLINE; index++) {
        if (name ? online[index] && !strcmp(online[index]->username, name)
                 : !online[index]) {
            return index;
        }
    }
    return -1;
}

/**
 * @brief Thực hiện REGISTER hoặc LOGIN với tham số đã hợp lệ.
 *
 * Kiểm tra và cập nhật nằm trong cùng một vùng khóa stateMutex để hai luồng
 * không cùng thấy username chưa tồn tại.
 *
 * @param[in,out] connection Kết nối yêu cầu; được gắn username khi LOGIN thành công.
 * @param[in]     name       Tên tài khoản.
 * @param[in]     password   Mật khẩu dạng rõ.
 * @param[in]     login      Khác 0 là LOGIN, 0 là REGISTER.
 * @return 0 nếu thành công, ngược lại là mã lỗi giao thức (401, 409, 500).
 */
static int authenticate(Connection *connection, char *name, char *password, int login) {
    char hash[HASH_CAPACITY], stored[HASH_CAPACITY];
    if (sha256_hex((unsigned char *)password, strlen(password), hash) < 0) {
        return ERR_INTERNAL;
    }
    pthread_mutex_lock(&stateMutex);
    int found = findAccount(name, stored);
    int error = 0;
    if (found < 0) {
        error = ERR_INTERNAL;
    } else if (!login && !found) {
        /* REGISTER tên mới: ghi thêm dòng <user> <sha256(pass)>. */
        FILE *file = fopen(ACCOUNT_FILE, "a");
        if (!file) {
            error = ERR_INTERNAL;
        } else {
            int written = fprintf(file, "%s %s\n", name, hash);
            /* fclose mới thật sự đẩy dữ liệu xuống đĩa nên cũng phải kiểm tra. */
            if (fclose(file) != 0 || written < 0) {
                error = ERR_INTERNAL;
            }
        }
    } else if (!login) {
        /* REGISTER trùng tên: không ghi thêm dòng. */
        error = ERR_CONFLICT;
    } else if (!found || strcmp(stored, hash)) {
        /* Cùng một mã cho hai trường hợp để không lộ tài khoản nào tồn tại. */
        error = ERR_BAD_CRED;
    } else if (findSlot(name) >= 0) {
        /* Mỗi tài khoản chỉ một phiên: user đang online ở kết nối khác. */
        error = ERR_CONFLICT;
    } else {
        /* LOGIN hợp lệ: gắn user với kết nối và đưa vào bảng online. */
        int slot = findSlot(NULL);
        if (slot < 0) {
            error = ERR_INTERNAL;
        } else {
            strcpy(connection->username, name);
            online[slot] = connection;
        }
    }
    pthread_mutex_unlock(&stateMutex);
    return error;
}

/**
 * @brief Phân tích và thực thi một lệnh theo thứ tự kiểm tra ở mục 4.4 của đề.
 *
 * @param[in,out] connection Kết nối gửi lệnh.
 * @param[in,out] header     Dòng lệnh; bị sửa tại chỗ khi tách token.
 * @param[in]     body       BODY nhị phân của frame.
 * @param[in]     length     Số byte của body.
 * @param[out]    reply      Phản hồi "OK ..." khi thành công, sức chứa MAX_HEADER_LEN + 1.
 * @return 0 nếu thành công, ngược lại là mã lỗi giao thức.
 */
static int handleCommand(Connection *connection, char *header, const unsigned char *body,
                         size_t length, char *reply) {
    char *command = nextToken(&header);
    int login = !strcmp(command, "LOGIN");
    /* REGISTER và LOGIN chung cú pháp, chỉ khác bước xử lý tài khoản. */
    if (login || !strcmp(command, "REGISTER")) {
        /* Kết nối đã đăng nhập: 403 phải xét trước lỗi cú pháp. */
        if (*connection->username) {
            return ERR_FORBIDDEN;
        }
        char *name = nextToken(&header);
        char *password = nextToken(&header);
        /* Token thứ tư khác rỗng nghĩa là thừa tham số. */
        if (length || !validUser(name) || strlen(password) < MIN_PASS_LEN ||
            strlen(password) > MAX_PASS_LEN || *nextToken(&header)) {
            return ERR_BAD_REQUEST;
        }
        strcpy(reply, login ? "OK LOGGED IN" : "OK REGISTERED");
        return authenticate(connection, name, password, login);
    }
    /* QUIT không cần đăng nhập. */
    if (!strcmp(command, "QUIT")) {
        strcpy(reply, "OK BYE");
        return length || *nextToken(&header) ? ERR_BAD_REQUEST : 0;
    }
    int list = !strcmp(command, "LIST");
    int message = !strcmp(command, "MSG");
    /* Lệnh lạ trả 400 trước, kể cả khi chưa đăng nhập. */
    if (!list && !message && strcmp(command, "FILE")) {
        return ERR_BAD_REQUEST;
    }
    /* LIST, MSG, FILE đều cần đăng nhập. */
    if (!*connection->username) {
        return ERR_FORBIDDEN;
    }
    if (list) {
        if (length || *nextToken(&header)) {
            return ERR_BAD_REQUEST;
        }
        _Static_assert(sizeof("OK USERS") + MAX_ONLINE * (1 + MAX_USER_LEN)
                       <= MAX_HEADER_LEN + 1, "LIST must fit one header");
        /* Chụp bảng online dưới khóa để danh sách nhất quán. */
        strcpy(reply, "OK USERS");
        pthread_mutex_lock(&stateMutex);
        for (int index = 0; index < MAX_ONLINE; index++) {
            if (online[index]) {
                strcat(reply, " ");
                strcat(reply, online[index]->username);
            }
        }
        pthread_mutex_unlock(&stateMutex);
        return 0;
    }
    char *name = nextToken(&header);
    char relay[MAX_HEADER_LEN + 1];
    if (!validUser(name)) {
        return ERR_BAD_REQUEST;
    }
    if (message) {
        /* MSG: phần còn lại của dòng là nội dung, giữ nguyên dấu cách. */
        if (length || !*header || strlen(header) > MAX_TEXT_LEN) {
            return ERR_BAD_REQUEST;
        }
        snprintf(relay, sizeof relay, "MSG %s %s", connection->username, header);
    } else {
        /* FILE: tên file, size khai báo, rồi BODY đúng size byte. */
        char *filename = nextToken(&header);
        char *sizeText = nextToken(&header);
        if (!validName(filename) || !decimal(sizeText) || *nextToken(&header)) {
            return ERR_BAD_REQUEST;
        }
        unsigned long size = strtoul(sizeText, NULL, 10);
        /* 413 xét trước việc so khớp size với BODY (thứ tự mục 4.4). */
        if (size > MAX_FILE_SIZE) {
            return ERR_TOO_LARGE;
        }
        if (!size || size != length) {
            return ERR_BAD_REQUEST;
        }
        snprintf(relay, sizeof relay, "FILE %s %s %zu", connection->username, filename, length);
    }
    pthread_mutex_lock(&stateMutex);
    int slot = findSlot(name);
    Connection *target = slot < 0 ? NULL : online[slot];
    if (target) {
        /* Giữ tham chiếu để người nhận không bị free khi ta gửi ngoài stateMutex. */
        target->references++;
    }
    pthread_mutex_unlock(&stateMutex);
    if (!target) {
        return ERR_NOT_FOUND;
    }
    int result = sendFrame(target, relay, body, length);
    releaseConnection(target);
    strcpy(reply, "OK SENT");
    /* Gửi thất bại nghĩa là người nhận vừa ngắt: coi như không online. */
    return result == 0 ? 0 : ERR_NOT_FOUND;
}

/**
 * @brief Hàm luồng: phục vụ một kết nối cho tới EOF, QUIT hoặc frame quá lớn.
 *
 * Frame vượt 12 MiB không được đọc phần thân nên phải đóng kết nối sau ERR 413.
 * User được gỡ khỏi bảng online trước khi bỏ tham chiếu cuối.
 *
 * @param[in] argument Con trỏ Connection do main cấp phát.
 * @return Luôn NULL.
 */
static void *serveConnection(void *argument) {
    Connection *connection = argument;
    for (;;) {
        char header[MAX_HEADER_LEN + 1], reply[MAX_HEADER_LEN + 1] = "";
        unsigned char *plain = NULL;
        const unsigned char *body;
        size_t length, bodyLength;
        int status = recv_msg(connection->connectionSocket, &plain, &length);
        /* Client đóng hoặc lỗi socket: kết thúc luồng. */
        if (status == RECV_IO) {
            break;
        }
        /* Mặc định là lỗi; chỉ frame giải mã và tách header được mới chạy lệnh. */
        int error = status == RECV_TOO_BIG ? ERR_TOO_LARGE : ERR_BAD_REQUEST;
        if (status == RECV_OK && readHeader(plain, length, header, &body, &bodyLength)) {
            error = handleCommand(connection, header, body, bodyLength, reply);
        }
        free(plain);
        if (error) {
            snprintf(reply, sizeof reply, "ERR %d Yeu cau that bai", error);
        }
        /* Dừng khi không gửi được, sau ERR 413 (thân frame chưa đọc) hoặc sau QUIT. */
        if (sendFrame(connection, reply, NULL, 0) < 0 ||
            status == RECV_TOO_BIG || !strcmp(reply, "OK BYE")) {
            break;
        }
    }
    pthread_mutex_lock(&stateMutex);
    /* Gỡ khỏi bảng online trước khi free để luồng khác không chuyển tiếp tới con trỏ treo. */
    int slot = findSlot(connection->username);
    if (slot >= 0) {
        online[slot] = NULL;
    }
    pthread_mutex_unlock(&stateMutex);
    shutdown(connection->connectionSocket, SHUT_RDWR);
    releaseConnection(connection);
    return NULL;
}

/**
 * @brief Mở listening socket IPv4 và giao mỗi kết nối mới cho một pthread detached.
 *
 * @return Khác 0 nếu tham số sai hoặc không mở được cổng; bình thường không trả về.
 */
int main(int argc, char **argv) {
    unsigned long port = argc == 2 && decimal(argv[1]) ? strtoul(argv[1], NULL, 10) : 0;
    /* decimal() loại dấu âm và chữ; 0 đại diện cho mọi tham số sai. */
    if (!port || port > UINT16_MAX) {
        fprintf(stderr, "Usage: %s PortNumber (1..65535)\n", argv[0]);
        return EXIT_FAILURE;
    }
    setlocale(LC_CTYPE, "C.UTF-8");
    /* Ghi vào socket đã đóng phải trả lỗi thay vì giết server bằng SIGPIPE. */
    signal(SIGPIPE, SIG_IGN);
    struct sockaddr_in address = {.sin_family = AF_INET, .sin_port = htons(port),
                                  .sin_addr.s_addr = htonl(INADDR_ANY)};
    int listenSocket = socket(AF_INET, SOCK_STREAM, 0);
    /* SO_REUSEADDR cho phép khởi động lại ngay khi cổng còn ở TIME_WAIT. */
    int reuse = 1;
    if (listenSocket < 0 || setsockopt(listenSocket, SOL_SOCKET, SO_REUSEADDR,
                                      &reuse, sizeof reuse) < 0 ||
        bind(listenSocket, (struct sockaddr *)&address, sizeof address) < 0 ||
        listen(listenSocket, LISTEN_BACKLOG) < 0) {
        perror("server");
        return EXIT_FAILURE;
    }
    printf("Server dang lang nghe tren cong %lu\n", port);
    fflush(stdout);
    for (;;) {
        int connectionSocket = accept(listenSocket, NULL, NULL);
        /* accept lỗi tạm thời (EINTR, hết fd) không được làm server dừng. */
        if (connectionSocket < 0) {
            if (errno != EINTR) {
                perror("accept");
            }
            continue;
        }
        /* Giới hạn thời gian send để client không chịu đọc không giữ writeMutex mãi. */
        struct timeval timeout = {.tv_sec = SEND_TIMEOUT_SECONDS};
        Connection *connection = calloc(1, sizeof *connection);
        if (!connection || setsockopt(connectionSocket, SOL_SOCKET, SO_SNDTIMEO,
                                      &timeout, sizeof timeout) < 0 ||
            pthread_mutex_init(&connection->writeMutex, NULL) != 0) {
            close(connectionSocket);
            free(connection);
            continue;
        }
        connection->connectionSocket = connectionSocket;
        connection->references = 1;
        pthread_t thread;
        /* Detached: luồng tự thu hồi tài nguyên, không cần join. */
        if (pthread_create(&thread, NULL, serveConnection, connection) == 0) {
            pthread_detach(thread);
        } else {
            releaseConnection(connection);
        }
    }
}
