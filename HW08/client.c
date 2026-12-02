/*
 * client.c - Client chat TCP hai luồng (IT4062 - HW8).
 *
 * Cú pháp: ./client IPAddress PortNumber
 * Luồng chính đọc stdin và gửi lệnh; luồng nhận giải mã frame từ server và in ra.
 */
#include "chat.h"
#include <arpa/inet.h>
#include <pthread.h>
#include <signal.h>
#include <stdarg.h>
#include <stdio.h>
#include <strings.h>
#include <sys/socket.h>
#include <sys/stat.h>
#include <unistd.h>

#define INPUT_LINE_SIZE 4096
#define PATH_CAPACITY (sizeof(DOWNLOAD_DIR) + MAX_HEADER_LEN + 2)

static int connectionSocket = -1;
/* Hai luồng dùng chung socket và stdout nên mỗi tài nguyên có một khóa. */
static pthread_mutex_t writeMutex = PTHREAD_MUTEX_INITIALIZER;
static pthread_mutex_t printMutex = PTHREAD_MUTEX_INITIALIZER;

/**
 * @brief In một dòng ra stdout và flush ngay.
 *
 * Bộ chấm đọc stdout qua pipe (đệm toàn phần), không flush thì dòng in bị giữ lại.
 *
 * @param[in] format Chuỗi định dạng kiểu printf, không kèm '\n'.
 */
static void printLine(const char *format, ...) {
    va_list arguments;
    pthread_mutex_lock(&printMutex);
    va_start(arguments, format);
    vprintf(format, arguments);
    va_end(arguments);
    putchar('\n');
    fflush(stdout);
    pthread_mutex_unlock(&printMutex);
}

/**
 * @brief Mã hóa và gửi một frame lên server.
 *
 * @param[in] header     Dòng lệnh, không chứa '\n'.
 * @param[in] body       Dữ liệu kèm theo, NULL nếu không có.
 * @param[in] bodyLength Số byte của body.
 * @return 0 nếu gửi đủ frame, -1 nếu lỗi socket.
 */
static int sendCommand(const char *header, const void *body, size_t bodyLength) {
    /* send_msg không an toàn đa luồng: frame phải đi liền mạch trên socket. */
    pthread_mutex_lock(&writeMutex);
    int result = send_msg(connectionSocket, header, body, bodyLength);
    pthread_mutex_unlock(&writeMutex);
    return result;
}

/**
 * @brief Lưu file nhận được vào downloads/<người_gửi>_<tên_file>.
 *
 * @param[in]  sender     Tên người gửi (đã kiểm tra không chứa '/' hay '\\').
 * @param[in]  filename   Tên file (đã kiểm tra tương tự).
 * @param[in]  data       Nội dung file.
 * @param[in]  dataLength Số byte của data.
 * @param[out] path       Đường dẫn đã ghi, sức chứa PATH_CAPACITY.
 * @return 0 nếu ghi đủ, -1 nếu lỗi.
 */
static int saveDownload(const char *sender, const char *filename,
                        const unsigned char *data, size_t dataLength, char *path) {
    /* Bỏ qua lỗi mkdir: thư mục đã có là bình thường, lỗi khác lộ ra ở fopen. */
    mkdir(DOWNLOAD_DIR, 0755);
    snprintf(path, PATH_CAPACITY, "%s/%s_%s", DOWNLOAD_DIR, sender, filename);
    FILE *file = fopen(path, "wb");
    if (!file) {
        return -1;
    }
    size_t written = fwrite(data, 1, dataLength, file);
    return fclose(file) == 0 && written == dataLength ? 0 : -1;
}

/**
 * @brief Nhận dạng và hiển thị một frame đã giải mã từ server.
 *
 * @param[in] plain  Bản rõ HEADER + '\n' + BODY (caller giải phóng).
 * @param[in] length Số byte của plain.
 */
static void handleIncoming(unsigned char *plain, size_t length) {
    char header[MAX_HEADER_LEN + 1];
    const unsigned char *body;
    size_t bodyLength;
    /* Thiếu '
', header quá dài hoặc không phải UTF-8. */
    if (!readHeader(plain, length, header, &body, &bodyLength)) {
        printLine("[ERR] Frame tu server khong hop le");
        return;
    }
    char *cursor = header;
    char *kind = nextToken(&cursor);
    if (!strcmp(kind, "OK")) {
        /* Phản hồi thành công: bỏ tiền tố "OK ". */
        printLine("[OK] %s", cursor);
    } else if (!strcmp(kind, "ERR")) {
        /* Phản hồi lỗi: tách mã để in dạng [ERR <mã>]. */
        char *code = nextToken(&cursor);
        printLine("[ERR %s] %s", code, cursor);
    } else if (!strcmp(kind, "MSG")) {
        /* Tin chuyển tiếp: phần sau tên người gửi là nội dung nguyên văn. */
        char *sender = nextToken(&cursor);
        printLine("[MSG] %s: %s", sender, cursor);
    } else if (!strcmp(kind, "FILE")) {
        /* File chuyển tiếp: BODY là dữ liệu, phải dài đúng size khai báo. */
        char *sender = nextToken(&cursor);
        char *filename = nextToken(&cursor);
        char *sizeText = nextToken(&cursor);
        char path[PATH_CAPACITY];
        /* Tên do phía bên kia quyết định: chặn '/' và '\\' để không ghi ra ngoài downloads/. */
        if (!validName(sender) || !validName(filename) || !decimal(sizeText) ||
            strtoul(sizeText, NULL, 10) != bodyLength) {
            printLine("[ERR] Frame FILE tu server khong hop le");
        } else if (saveDownload(sender, filename, body, bodyLength, path) < 0) {
            printLine("[ERR] Khong ghi duoc file %s", path);
        } else {
            printLine("[FILE] %s: %s (%zu bytes) -> %s", sender, filename, bodyLength, path);
        }
    } else {
        printLine("[ERR] Frame tu server khong hop le");
    }
}

/**
 * @brief Luồng nhận: đọc frame từ server cho tới khi mất kết nối.
 *
 * @param[in] argument Không dùng.
 * @return Không trả về: thoát cả chương trình với mã 1 khi mất kết nối.
 */
static void *receiveLoop(void *argument) {
    (void)argument;
    for (;;) {
        unsigned char *plain = NULL;
        size_t length;
        int status = recv_msg(connectionSocket, &plain, &length);
        if (status == RECV_OK) {
            handleIncoming(plain, length);
            free(plain);
        } else if (status == RECV_BAD) {
            /* Frame hỏng đã được đọc hết nên luồng byte vẫn đồng bộ, nhận tiếp được. */
            printLine("[ERR] Khong giai ma duoc frame tu server");
        } else {
            printLine("[ERR] Mat ket noi toi server");
            /* exit() kết thúc cả luồng chính đang chờ stdin. */
            exit(EXIT_FAILURE);
        }
    }
}

/**
 * @brief Đọc file ảnh cục bộ và gửi lệnh FILE.
 *
 * @param[in] receiver Tên người nhận.
 * @param[in] path     Đường dẫn file ảnh.
 * @return 0 nếu đã gửi hoặc bị từ chối cục bộ, -1 nếu mất kết nối.
 */
static int sendImage(const char *receiver, const char *path) {
    static const char *const imageExtensions[] = {"png", "jpg", "jpeg", "gif", "bmp"};
    const char *slash = strrchr(path, '/');
    const char *filename = slash ? slash + 1 : path;
    const char *dot = strrchr(filename, '.');
    int isImage = 0;
    for (size_t index = 0; dot && index < sizeof imageExtensions / sizeof *imageExtensions; index++) {
        isImage |= !strcasecmp(dot + 1, imageExtensions[index]);
    }
    /* Từ chối cục bộ, không gửi gì lên server. */
    if (!isImage) {
        printLine("[ERR] Chi gui duoc anh png/jpg/jpeg/gif/bmp");
        return 0;
    }
    if (!validName(filename)) {
        printLine("[ERR] Ten file khong hop le");
        return 0;
    }
    FILE *file = fopen(path, "rb");
    /* Đọc thừa 1 byte để phân biệt file đúng 10 MiB với file lớn hơn. */
    unsigned char *data = file ? malloc(MAX_FILE_SIZE + 1) : NULL;
    size_t size = data ? fread(data, 1, MAX_FILE_SIZE + 1, file) : 0;
    if (file) {
        fclose(file);
    }
    int result = 0;
    char header[MAX_HEADER_LEN + 1];
    /* size == 0 gộp cả không mở được, hết bộ nhớ và file rỗng. */
    if (size == 0) {
        printLine("[ERR] Khong doc duoc file hoac file rong: %s", path);
    } else if (size > MAX_FILE_SIZE) {
        printLine("[ERR] File lon hon 10 MiB");
    } else if ((size_t)snprintf(header, sizeof header, "FILE %s %s %zu",
                                receiver, filename, size) >= sizeof header) {
        printLine("[ERR] Lenh qua dai");
    } else {
        result = sendCommand(header, data, size);
    }
    free(data);
    return result;
}

/**
 * @brief Xử lý một dòng lệnh nhập từ bàn phím (đã bỏ '\n').
 *
 * Lỗi cú pháp được báo cục bộ bằng "[ERR] ..." và không gửi gì lên server.
 *
 * @param[in,out] line Dòng lệnh; bị sửa tại chỗ khi tách token.
 * @return 1 nếu cần thoát chương trình (/quit hoặc mất kết nối), 0 nếu tiếp tục.
 */
static int handleCommand(char *line) {
    char header[MAX_HEADER_LEN + 1];
    char *cursor = line;
    char *command = nextToken(&cursor);
    int sent = 0;
    /* /msg xử lý riêng vì nội dung chứa dấu cách, không tách hết thành token được. */
    if (!strcmp(command, "/msg")) {
        char *receiver = nextToken(&cursor);
        /* cursor là phần còn lại của dòng: nội dung được giữ nguyên dấu cách. */
        if (!*cursor || strlen(cursor) > MAX_TEXT_LEN ||
            (size_t)snprintf(header, sizeof header, "MSG %s %s", receiver, cursor) >= sizeof header) {
            printLine("[ERR] Cu phap: /msg <user> <noi dung 1..%d byte>", MAX_TEXT_LEN);
            return 0;
        }
        sent = sendCommand(header, NULL, 0);
    } else {
        /* Các lệnh còn lại có tối đa hai tham số; token rỗng nghĩa là thiếu. */
        char *first = nextToken(&cursor);
        char *second = nextToken(&cursor);
        int extra = *nextToken(&cursor) != '\0';
        int isRegister = !strcmp(command, "/register");
        if (!strcmp(command, "/quit") && !*first) {
            return 1;
        } else if (!strcmp(command, "/list") && !*first) {
            sent = sendCommand("LIST", NULL, 0);
        } else if ((isRegister || !strcmp(command, "/login")) && *second && !extra &&
                   (size_t)snprintf(header, sizeof header, "%s %s %s",
                                    isRegister ? "REGISTER" : "LOGIN", first, second) < sizeof header) {
            sent = sendCommand(header, NULL, 0);
        } else if (!strcmp(command, "/file") && *second && !extra) {
            sent = sendImage(first, second);
        } else {
            printLine("[ERR] Lenh khong hop le. Dung: /register /login /list /msg /file /quit");
            return 0;
        }
    }
    /* Gửi lỗi nghĩa là socket đã hỏng: thoát vòng lặp nhập lệnh. */
    if (sent < 0) {
        printLine("[ERR] Mat ket noi toi server");
        return 1;
    }
    return 0;
}

/**
 * @brief Kết nối tới server, tạo luồng nhận rồi đọc lệnh từ stdin.
 *
 * @return 0 khi /quit hoặc hết stdin; khác 0 nếu tham số sai hay không kết nối được.
 */
int main(int argc, char **argv) {
    if (argc != 3) {
        fprintf(stderr, "Usage: %s IPAddress PortNumber\n", argv[0]);
        return EXIT_FAILURE;
    }
    unsigned long port = decimal(argv[2]) ? strtoul(argv[2], NULL, 10) : 0;
    if (!port || port > UINT16_MAX) {
        printLine("[ERR] Cong khong hop le: %s", argv[2]);
        return EXIT_FAILURE;
    }
    /* htons() đổi cổng sang network byte order trước khi connect. */
    struct sockaddr_in serverAddress = {.sin_family = AF_INET, .sin_port = htons(port)};
    if (inet_pton(AF_INET, argv[1], &serverAddress.sin_addr) != 1) {
        printLine("[ERR] Dia chi IPv4 khong hop le: %s", argv[1]);
        return EXIT_FAILURE;
    }
    setlocale(LC_CTYPE, "C.UTF-8");
    /* Ghi vào socket đã đóng phải trả lỗi thay vì giết tiến trình bằng SIGPIPE. */
    signal(SIGPIPE, SIG_IGN);
    connectionSocket = socket(AF_INET, SOCK_STREAM, 0);
    if (connectionSocket < 0 || connect(connectionSocket, (struct sockaddr *)&serverAddress,
                                        sizeof serverAddress) < 0) {
        printLine("[ERR] Khong ket noi duoc toi %s:%s", argv[1], argv[2]);
        return EXIT_FAILURE;
    }
    printLine("[INFO] Da ket noi toi %s:%s", argv[1], argv[2]);

    pthread_t receiveThread;
    if (pthread_create(&receiveThread, NULL, receiveLoop, NULL) != 0) {
        printLine("[ERR] Khong tao duoc luong nhan");
        return EXIT_FAILURE;
    }
    pthread_detach(receiveThread);

    char line[INPUT_LINE_SIZE];
    while (fgets(line, sizeof line, stdin)) {
        line[strcspn(line, "\r\n")] = '\0';
        /* Bỏ qua dòng rỗng; handleCommand trả 1 khi cần thoát. */
        if (*line && handleCommand(line)) {
            break;
        }
    }
    return EXIT_SUCCESS;
}
