/**
 * @file net.c
 * @brief Lớp nhập/xuất trên TCP stream: gửi/nhận đủ byte và đóng/mở khung tin.
 *
 * TCP là luồng byte, không giữ ranh giới thông điệp. Bên nhận phải đọc đủ 16 byte header
 * rồi đúng len byte payload theo header, không thể coi mỗi lần recv() là một khung.
 * Mô tả khung tin: xem đề bài (mục 3) và proto.h.
 */
#define _GNU_SOURCE     /* Bật khai báo mở rộng của glibc */
#include "proto.h"
#include <errno.h>
#include <string.h>
#include <sys/socket.h>
#include <unistd.h>

/**
 * @brief Gửi đủ n byte, lặp lại khi send() chỉ đẩy được một phần vào bộ đệm kernel.
 *
 * Dùng MSG_NOSIGNAL để khi đối phương đã đóng, send() trả về -1 (EPIPE) thay vì gửi
 * SIGPIPE làm kết thúc tiến trình.
 * @param[in] fd Socket đã kết nối.
 * @param[in] buf Dữ liệu cần gửi.
 * @param[in] n Số byte cần gửi.
 * @return n nếu gửi đủ, -1 nếu lỗi socket.
 */
ssize_t send_all(int fd, const void *buf, size_t n)
{
    const uint8_t *cursor = buf;
    size_t remaining = n;

    // send() có thể chỉ đẩy một phần dữ liệu vào kernel buffer nên phải lặp
    while (remaining > 0) {
        ssize_t bytesSent = send(fd, cursor, remaining, MSG_NOSIGNAL);
        if (bytesSent < 0) {
            if (errno == EINTR)
                continue;
            return -1;
        }
        cursor += bytesSent;
        remaining -= (size_t)bytesSent;
    }
    return (ssize_t)n;
}

/**
 * @brief Nhận đủ n byte, lặp khi nhận thiếu và bỏ qua EINTR.
 * @param[in] fd Socket đã kết nối.
 * @param[out] buf Bộ đệm nhận, phải có ít nhất n byte.
 * @param[in] n Số byte cần nhận.
 * @return n nếu đủ; 0 nếu đối phương đóng kết nối trước khi gửi byte nào (đúng ranh giới
 *         khung, là đóng bình thường); -1 nếu lỗi hoặc đối phương đóng giữa chừng.
 */
ssize_t recv_all(int fd, void *buf, size_t n)
{
    uint8_t *cursor = buf;
    size_t received = 0;

    while (received < n) {
        ssize_t bytesReceived = recv(fd, cursor + received, n - received, 0);
        if (bytesReceived < 0) {
            if (errno == EINTR)
                continue;
            return -1;
        }
        // EOF đúng ranh giới (chưa nhận byte nào) là đóng kết nối bình thường;
        // EOF giữa khung nghĩa là khung bị cắt dở, coi như lỗi
        if (bytesReceived == 0)
            return received == 0 ? 0 : -1;
        received += (size_t)bytesReceived;
    }
    return (ssize_t)n;
}

/**
 * @brief Dựng khung vào out: header 16 byte (big-endian) rồi đến payload.
 *
 * CRC32 phủ 12 byte đầu của header (type, flags, wnd, seq, len) và payload, rồi ghi vào
 * byte 12..15. Chính 4 byte CRC đó không nằm trong phạm vi tính.
 * @param[out] out Bộ đệm đích, phải có ít nhất HDR_LEN + len byte.
 * @param[in] type Loại khung (enum frame_type).
 * @param[in] wnd Cửa sổ nhận công bố; chỉ ACK dùng, các khung khác truyền 0.
 * @param[in] seq Số thứ tự hoặc chỉ số chunk, tùy loại khung.
 * @param[in] payload Dữ liệu; có thể đã nằm sẵn tại out + HDR_LEN để tránh sao chép.
 * @param[in] len Độ dài payload.
 * @return Tổng số byte của khung.
 */
size_t build_frame(uint8_t *out, uint8_t type, uint16_t wnd, uint32_t seq,
                   const void *payload, uint32_t len)
{
    // memmove vì vùng payload và vùng đích có thể chồng lấn nhau
    if (len > 0 && payload != out + HDR_LEN)
        memmove(out + HDR_LEN, payload, len);

    out[0] = type;
    out[1] = 0;     // flags: dự trữ, luôn gửi 0
    put16(out + 2, wnd);
    put32(out + 4, seq);
    put32(out + 8, len);

    // Tính CRC nối tiếp: header trước, payload sau (crc32_calc hỗ trợ nối tiếp)
    uint32_t crc = crc32_calc(out, 12, 0);
    crc = crc32_calc(out + HDR_LEN, len, crc);
    put32(out + 12, crc);
    return HDR_LEN + len;
}

/**
 * @brief Dựng một khung rồi gửi bằng send_all().
 * @param[in] fd Socket đã kết nối.
 * @param[in] type Loại khung (enum frame_type).
 * @param[in] wnd Cửa sổ nhận công bố; chỉ ACK dùng, các khung khác truyền 0.
 * @param[in] seq Số thứ tự hoặc chỉ số chunk, tùy loại khung.
 * @param[in] payload Dữ liệu của khung, có thể NULL nếu len = 0.
 * @param[in] len Độ dài payload, không được vượt MAX_PAYLOAD.
 * @return 0 nếu gửi thành công; -1 nếu len > MAX_PAYLOAD (không gửi gì) hoặc lỗi socket.
 */
int send_frame(int fd, uint8_t type, uint16_t wnd, uint32_t seq,
               const void *payload, uint32_t len)
{
    uint8_t frame[HDR_LEN + MAX_PAYLOAD];

    if (len > MAX_PAYLOAD)
        return -1;
    size_t frameLength = build_frame(frame, type, wnd, seq, payload, len);
    return send_all(fd, frame, frameLength) < 0 ? -1 : 0;
}

/**
 * @brief Nhận trọn một khung: đọc header, đọc đủ len byte payload rồi mới kiểm tra CRC.
 *
 * Payload luôn được kết thúc bằng '\0' để dùng trực tiếp như chuỗi C cho khung ERR và STR.
 * @param[in] fd Socket đã kết nối.
 * @param[out] h Header đã giải mã.
 * @param[out] payload Bộ đệm nhận, phải có ít nhất MAX_PAYLOAD + 1 byte.
 * @return RF_OK nếu hợp lệ;
 *         RF_EOF nếu đối phương đóng đúng ranh giới khung;
 *         RF_ERR nếu lỗi I/O hoặc đứt giữa chừng;
 *         RF_CRC nếu sai CRC (payload đã đọc hết nên luồng vẫn đồng bộ);
 *         RF_PROTO nếu len > MAX_PAYLOAD (chưa đọc payload, luồng đã mất đồng bộ).
 */
int recv_frame(int fd, frame_hdr_t *h, uint8_t *payload)
{
    uint8_t header[HDR_LEN];

    ssize_t result = recv_all(fd, header, HDR_LEN);
    if (result == 0)
        return RF_EOF;
    if (result < 0)
        return RF_ERR;

    h->type = header[0];
    h->flags = header[1];
    h->wnd = get16(header + 2);
    h->seq = get32(header + 4);
    h->len = get32(header + 8);

    // len quá lớn thì không biết ranh giới khung tiếp theo nằm ở đâu -> lỗi giao thức
    if (h->len > MAX_PAYLOAD)
        return RF_PROTO;
    if (h->len > 0 && recv_all(fd, payload, h->len) != (ssize_t)h->len)
        return RF_ERR;
    payload[h->len] = 0;    // Kết thúc bằng '\0' để payload dùng được như chuỗi C

    // Phải đọc hết payload trước khi kiểm CRC, nếu không luồng byte sẽ lệch khung
    uint32_t crc = crc32_calc(header, 12, 0);
    crc = crc32_calc(payload, h->len, crc);
    return crc == get32(header + 12) ? RF_OK : RF_CRC;
}
