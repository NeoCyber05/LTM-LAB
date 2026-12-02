/* net.c - lop nhap/xuat tren TCP stream. SINH VIEN CAI DAT cac ham duoi day.
 * Xem mo ta khung tin trong de bai (muc 3) va khai bao trong proto.h. */
#define _GNU_SOURCE
#include "proto.h"
#include <errno.h>
#include <string.h>
#include <sys/socket.h>
#include <unistd.h>

/* Gui du n byte. Xu ly gui thieu (send tra ve < n) va EINTR.
 * Dung MSG_NOSIGNAL de khong bi SIGPIPE.
 * Tra ve n neu thanh cong, -1 neu loi. */
ssize_t send_all(int fd, const void *buf, size_t n)
{
    (void)fd; (void)buf; (void)n;
    return -1; /* TODO */
}

/* Nhan du n byte. Xu ly nhan thieu va EINTR.
 * Tra ve: n neu du; 0 neu doi phuong dong ket noi truoc khi gui byte nao;
 *         -1 neu loi hoac doi phuong dong giua chung. */
ssize_t recv_all(int fd, void *buf, size_t n)
{
    (void)fd; (void)buf; (void)n;
    return -1; /* TODO */
}

/* Dung khung vao out: header 16 byte (big-endian) + payload.
 * CRC32 tinh tren 12 byte dau cua header noi voi payload (xem de bai),
 * ghi vao byte 12..15. Tra ve tong so byte cua khung.
 * Luu y: payload co the trung vung nho voi out + HDR_LEN (dung memmove). */
size_t build_frame(uint8_t *out, uint8_t type, uint16_t wnd, uint32_t seq,
                   const void *payload, uint32_t len)
{
    (void)out; (void)type; (void)wnd; (void)seq; (void)payload; (void)len;
    return 0; /* TODO */
}

/* Dung khung roi gui bang send_all. Tra ve 0 neu thanh cong, -1 neu loi. */
int send_frame(int fd, uint8_t type, uint16_t wnd, uint32_t seq,
               const void *payload, uint32_t len)
{
    (void)fd; (void)type; (void)wnd; (void)seq; (void)payload; (void)len;
    return -1; /* TODO */
}

/* Nhan tron mot khung: doc 16 byte header, doc len byte payload (vao payload,
 * bo dem toi thieu MAX_PAYLOAD + 1 byte), kiem tra CRC32.
 * Ma tra ve: RF_OK, RF_EOF, RF_ERR, RF_CRC, RF_PROTO (xem proto.h).
 * Voi RF_CRC phai da doc het payload de luong byte khong bi lech khung. */
int recv_frame(int fd, frame_hdr_t *h, uint8_t *payload)
{
    (void)fd; (void)h; (void)payload;
    return RF_ERR; /* TODO */
}
