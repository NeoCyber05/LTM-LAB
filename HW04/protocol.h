/*
 * protocol.h - Giao thức dùng chung giữa UDP Server và UDP Client (HW4)
 *
 * Giao thức (mỗi thông điệp là một datagram UDP, là xâu text không có '\0'):
 *   Client -> Server:
 *     - CONNECT_TOKEN      : đăng ký slot ngay khi client khởi động.
 *     - "@" hoặc "#"       : ngắt kết nối, server giải phóng slot.
 *     - Xâu bất kỳ khác    : tin nhắn cần chuyển tiếp.
 *   Server -> Client:
 *     - "[ip:port]: msg"   : tin nhắn hợp lệ của client còn lại.
 *     - MSG_INVALID        : xâu vừa gửi chứa ký tự không phải chữ cái/chữ số.
 *     - MSG_FULL           : server đã đủ MAX_CLIENTS, client bị từ chối.
 */

#ifndef PROTOCOL_H
#define PROTOCOL_H

#include <stddef.h>         /* size_t */
#include <netinet/in.h>     /* struct sockaddr_in, struct in_addr */

#define BUFFER_SIZE         1024    /* Kích thước tối đa một datagram nhận/gửi */
#define ADDRESS_STR_SIZE    32      /* Đủ chứa "255.255.255.255:65535" và '\0' */
#define MAX_CLIENTS         2       /* Số client tối đa server phục vụ cùng lúc */
#define MIN_PORT            1
#define MAX_PORT            65535

#define CONNECT_TOKEN       "__CONNECT__"
#define EXIT_TOKEN_AT       "@"
#define EXIT_TOKEN_HASH     "#"

#define MSG_INVALID  "Error: String contains invalid characters! " \
                     "Only alphanumeric characters are allowed."
#define MSG_FULL     "Error: Server is full (maximum 2 clients reached)."

/**
 * @brief Trạng thái một vị trí (slot) client phía server.
 *
 * UDP không có kết nối nên server nhận diện client bằng cặp IP:Port
 * lưu trong clientAddress.
 */
typedef struct {
    int isUsed;                         /* 1 nếu slot đang có client */
    struct sockaddr_in clientAddress;   /* Địa chỉ IP/Port của client */
} ClientSlot;

/**
 * @brief Kiểm tra xâu có phải token thoát ("@" hoặc "#").
 *
 * @param[in] message Xâu cần kiểm tra (đã bỏ ký tự xuống dòng).
 *
 * @return 1 nếu là token thoát, 0 nếu không.
 */
int isExitToken(const char *message);

/**
 * @brief Kiểm tra xâu không rỗng và chỉ gồm chữ cái hoặc chữ số.
 *
 * @param[in] message Xâu cần kiểm tra.
 *
 * @return 1 nếu hợp lệ, 0 nếu rỗng hoặc có ký tự khác chữ cái/chữ số.
 */
int isAlphanumericString(const char *message);

/**
 * @brief Chuyển xâu thành số hiệu cổng hợp lệ.
 *
 * @param[in] portText Xâu biểu diễn số hiệu cổng (ví dụ "5500").
 *
 * @return Số hiệu cổng trong khoảng [MIN_PORT, MAX_PORT],
 *         hoặc -1 nếu xâu không phải số nguyên hoặc nằm ngoài khoảng.
 */
int parsePort(const char *portText);

/**
 * @brief Kiểm tra và chuyển xâu IPv4 dạng a.b.c.d sang struct in_addr.
 *
 * @param[in]  ipText       Xâu địa chỉ IPv4 (ví dụ "127.0.0.1").
 * @param[out] ipAddress    Nhận địa chỉ ở network byte order nếu hợp lệ.
 *
 * @return 1 nếu hợp lệ, 0 nếu sai định dạng.
 */
int parseIpv4(const char *ipText, struct in_addr *ipAddress);

/**
 * @brief Xóa các ký tự '\n', '\r' ở cuối xâu (tại chỗ).
 *
 * @param[in,out] text Xâu cần xử lý.
 *
 * @return Độ dài xâu sau khi xóa.
 */
size_t trimNewline(char *text);

/**
 * @brief Định dạng địa chỉ socket thành xâu "ip:port".
 *
 * @param[in]  address      Địa chỉ cần định dạng (network byte order).
 * @param[out] buffer       Bộ đệm nhận kết quả.
 * @param[in]  bufferSize   Kích thước bộ đệm (nên >= ADDRESS_STR_SIZE).
 */
void formatAddress(const struct sockaddr_in *address, char *buffer, size_t bufferSize);

/**
 * @brief So sánh 2 địa chỉ socket theo cả IP và Port.
 *
 * @param[in] first  Địa chỉ thứ nhất.
 * @param[in] second Địa chỉ thứ hai.
 *
 * @return 1 nếu trùng cả IP lẫn Port, 0 nếu khác.
 */
int isSameAddress(const struct sockaddr_in *first, const struct sockaddr_in *second);

#endif /* PROTOCOL_H */
