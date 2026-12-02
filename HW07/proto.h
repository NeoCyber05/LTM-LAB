#ifndef PROTO_H
#define PROTO_H

/*
 * Giao thức truyền file tin cậy trên TCP (HW7 - IT4062).
 * Mọi khung có header HDR_LEN byte (big-endian) theo sau là payload dài len byte.
 * CRC32 ở byte 12..15 phủ header byte 0..11 và payload, dùng để phát hiện khung hỏng.
 */

#include <stddef.h>
#include <stdint.h>
#include <sys/types.h>

/* ---- Tham số giao thức ---- */

// Chunk có kích thước cố định nên vị trí ghi file tính được trực tiếp từ seq: offset = seq * CHUNK_SIZE
#define CHUNK_SIZE    4096              /* Số byte dữ liệu tối đa trong một khung DATA */
#define HDR_LEN       16                /* Độ dài header cố định của mọi khung */
// Dư 512 byte so với chunk cho các khung khác (FBEGIN: 8 byte kích thước + tên file, STR, ERR).
// Khung có len lớn hơn MAX_PAYLOAD bị coi là lỗi giao thức.
#define MAX_PAYLOAD   (CHUNK_SIZE + 512)
#define MAX_STR       1024              /* Độ dài tối đa của xâu ở Chế độ 1 */
#define MAX_NAME      255               /* Độ dài tối đa của tên file */
#define DEFAULT_BUF   16                /* Số ô bộ đệm nhận mặc định của server, đổi được bằng tham số dòng lệnh */
// Giới hạn số chunk đã gửi nhưng chưa được ACK. Không có giới hạn này, client có thể
// gửi quá nhiều khi server xử lý chậm.
#define MAX_INFLIGHT  256
// RTO (retransmission timeout): giá trị khởi điểm và trần khi nhân đôi sau mỗi lần hết giờ, như TCP.
#define RTO_INIT_MS   200
#define RTO_MAX_MS    3000
#define PERSIST_MS    200               /* Chu kỳ gửi PROBE khi cửa sổ của server bằng 0 */
#define IDLE_MS       30000             /* Server bỏ giao dịch nếu không nhận được khung nào trong thời gian này */

// Loại khung. C->S: client gửi server; S->C: server gửi client.
enum frame_type {
    T_STR     = 0x01,  /* C->S  xâu ký tự cần băm                        */
    T_LETTERS = 0x02,  /* S->C  xâu chữ cái của MD5                      */
    T_DIGITS  = 0x03,  /* S->C  xâu chữ số của MD5                       */
    T_ERR     = 0x04,  /* S->C  thông báo lỗi (văn bản)                  */
    T_FBEGIN  = 0x10,  /* C->S  kích thước (8 byte) + tên file           */
    T_DATA    = 0x11,  /* C->S  seq = chỉ số chunk                       */
    T_ACK     = 0x12,  /* S->C  seq = chunk cần nhận tiếp, wnd = ô trống */
    T_PROBE   = 0x13,  /* C->S  thăm dò khi cửa sổ của server bằng 0     */
    T_FEND    = 0x14,  /* C->S  seq = tổng số chunk                      */
    T_FMD5    = 0x15   /* S->C  32 ký tự hex IN HOA                      */
};

/* Mã trả về của recv_frame() */
#define RF_OK     0
#define RF_EOF   (-1)   /* Đối phương đóng kết nối đúng ranh giới khung */
#define RF_ERR   (-2)   /* Lỗi I/O hoặc đứt kết nối giữa chừng khung */
#define RF_CRC   (-3)   /* Khung đủ độ dài nhưng sai CRC32, luồng byte vẫn đồng bộ */
#define RF_PROTO (-4)   /* len vượt MAX_PAYLOAD, không biết ranh giới khung tiếp theo */

/* Header đã giải mã sang kiểu số của máy (không còn big-endian) */
typedef struct {
    uint8_t  type;
    uint8_t  flags;
    uint16_t wnd;
    uint32_t seq;
    uint32_t len;
} frame_hdr_t;

/* ---- Đọc/ghi số nguyên big-endian (thứ tự byte mạng) ----
 * Tự viết theo từng byte thay vì htons/htonl để ghi được tại offset bất kỳ trong buffer,
 * không bị lỗi căn chỉnh (alignment) khi offset không chia hết cho kích thước kiểu. */
static inline void put16(uint8_t *p, uint16_t v) { p[0] = v >> 8; p[1] = v; }
static inline void put32(uint8_t *p, uint32_t v) { put16(p, v >> 16); put16(p + 2, v); }
static inline void put64(uint8_t *p, uint64_t v) { put32(p, v >> 32); put32(p + 4, v); }
static inline uint16_t get16(const uint8_t *p) { return (uint16_t)(p[0] << 8 | p[1]); }
static inline uint32_t get32(const uint8_t *p) { return (uint32_t)get16(p) << 16 | get16(p + 2); }
static inline uint64_t get64(const uint8_t *p) { return (uint64_t)get32(p) << 32 | get32(p + 4); }

/* ---- Khai báo hàm, định nghĩa trong net.c và util.c ---- */

/* net.c: gửi/nhận đủ byte và đóng/mở khung */
ssize_t   send_all(int fd, const void *buf, size_t n);
ssize_t   recv_all(int fd, void *buf, size_t n);
size_t    build_frame(uint8_t *out, uint8_t type, uint16_t wnd, uint32_t seq,
                      const void *payload, uint32_t len);
int       send_frame(int fd, uint8_t type, uint16_t wnd, uint32_t seq,
                     const void *payload, uint32_t len);
int       recv_frame(int fd, frame_hdr_t *h, uint8_t *payload);

/* util.c: CRC32, đồng hồ, giả lập lỗi, MD5 */
uint32_t  crc32_calc(const void *data, size_t n, uint32_t crc);
long long now_ms(void);
int       chance(double percent);

// Ngữ cảnh MD5 được che sau kiểu opaque (thực chất là EVP_MD_CTX của OpenSSL)
// để header không phải include openssl.
typedef struct md5_s md5_t;
md5_t *md5_new(void);
void   md5_update(md5_t *m, const void *data, size_t n);
void   md5_final_hex(md5_t *m, char out[33]);          /* IN HOA, giải phóng m */
void   md5_buf_hex(const void *data, size_t n, char out[33]);
int    md5_fd_hex(int fd, char out[33]);               /* băm file, đọc theo khối */
void   split_md5(const char md5[33], char *letters, char *digits);

#endif /* PROTO_H */
