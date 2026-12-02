/**
 * @file util.c
 * @brief Tiện ích dùng chung: CRC32, đồng hồ đơn điệu, giả lập xác suất lỗi và MD5.
 *
 * MD5 dùng OpenSSL EVP nên cần liên kết với -lcrypto.
 */
#define _GNU_SOURCE     /* Bật khai báo mở rộng của glibc */
#include "proto.h"
#include <errno.h>
#include <openssl/evp.h>
#include <stdio.h>
#include <stdlib.h>
#include <time.h>
#include <unistd.h>

/**
 * @brief Tính CRC-32 chuẩn (đa thức 0xEDB88320, cho kết quả giống zlib).
 *
 * Bảng tra được dựng ở lần gọi đầu tiên nên không cần khởi tạo tường minh.
 * Có thể gọi nối tiếp: truyền kết quả của lần trước vào crc để tính CRC của dữ liệu ghép.
 * @param[in] data Dữ liệu cần tính.
 * @param[in] n Số byte.
 * @param[in] crc Kết quả CRC của phần trước, truyền 0 nếu là phần đầu.
 * @return CRC-32 của dữ liệu.
 */
uint32_t crc32_calc(const void *data, size_t n, uint32_t crc)
{
    static uint32_t table[256];
    static int ready;
    if (!ready) {
        for (uint32_t i = 0; i < 256; i++) {
            uint32_t c = i;
            for (int k = 0; k < 8; k++)
                c = (c & 1) ? (c >> 1) ^ 0xEDB88320u : c >> 1;
            table[i] = c;
        }
        ready = 1;
    }
    const uint8_t *p = data;
    crc = ~crc;     // Đảo bit đầu và cuối như chuẩn CRC-32, để kết quả khớp các công cụ chuẩn
    while (n--)
        crc = table[(crc ^ *p++) & 0xFF] ^ (crc >> 8);
    return ~crc;
}

/**
 * @brief Trả về thời gian hiện tại theo đồng hồ đơn điệu, đơn vị mili-giây.
 *
 * CLOCK_MONOTONIC không bị ảnh hưởng khi đồng hồ hệ thống bị chỉnh, nên an toàn để đo
 * timeout và RTO. Giá trị tuyệt đối không có ý nghĩa, chỉ dùng hiệu của hai lần gọi.
 * @return Số mili-giây tính từ một mốc tùy ý của hệ thống.
 */
long long now_ms(void)
{
    struct timespec ts;
    clock_gettime(CLOCK_MONOTONIC, &ts);
    return (long long)ts.tv_sec * 1000 + ts.tv_nsec / 1000000;
}

/**
 * @brief Giả lập một sự kiện xảy ra với xác suất percent%, dùng cho chế độ mất/hỏng gói.
 *
 * Khi percent <= 0 hàm trả về 0 ngay mà không gọi rand(), nên chế độ không giả lập lỗi
 * không tiêu thụ số ngẫu nhiên.
 * @param[in] percent Xác suất theo phần trăm, từ 0 đến 100.
 * @return 1 nếu sự kiện xảy ra, 0 nếu không.
 */
int chance(double percent)
{
    if (percent <= 0) return 0;
    return rand() / (RAND_MAX + 1.0) * 100.0 < percent;
}

/* ---- MD5 (OpenSSL EVP) ----
 * Dùng API EVP thay cho bộ hàm MD5_* cũ của OpenSSL, vì OpenSSL 3 khuyến nghị EVP. */

/**
 * @brief Tạo ngữ cảnh băm MD5 mới.
 * @return Ngữ cảnh đã khởi tạo; phải kết thúc bằng md5_final_hex() để giải phóng.
 */
md5_t *md5_new(void)
{
    EVP_MD_CTX *c = EVP_MD_CTX_new();
    EVP_DigestInit_ex(c, EVP_md5(), NULL);
    return (md5_t *)c;
}

/**
 * @brief Đưa thêm dữ liệu vào ngữ cảnh băm; gọi nhiều lần để băm dần.
 * @param[in,out] m Ngữ cảnh MD5.
 * @param[in] data Dữ liệu cần băm.
 * @param[in] n Số byte.
 */
void md5_update(md5_t *m, const void *data, size_t n)
{
    EVP_DigestUpdate((EVP_MD_CTX *)m, data, n);
}

/**
 * @brief Kết thúc băm, ghi kết quả dạng hex IN HOA (đúng định dạng đề bài) và giải phóng m.
 * @param[in] m Ngữ cảnh MD5; không được dùng lại sau hàm này.
 * @param[out] out Bộ đệm ít nhất 33 byte, nhận 32 ký tự và '\0'.
 */
void md5_final_hex(md5_t *m, char out[33])
{
    unsigned char d[EVP_MAX_MD_SIZE];
    unsigned int dl = 0;
    EVP_DigestFinal_ex((EVP_MD_CTX *)m, d, &dl);
    EVP_MD_CTX_free((EVP_MD_CTX *)m);
    for (unsigned i = 0; i < 16; i++)
        sprintf(out + 2 * i, "%02X", d[i]);
    out[32] = 0;
}

/**
 * @brief Băm một bộ đệm trong bộ nhớ và trả về chuỗi hex IN HOA.
 * @param[in] data Dữ liệu cần băm.
 * @param[in] n Số byte.
 * @param[out] out Bộ đệm ít nhất 33 byte.
 */
void md5_buf_hex(const void *data, size_t n, char out[33])
{
    md5_t *m = md5_new();
    md5_update(m, data, n);
    md5_final_hex(m, out);
}

/**
 * @brief Băm toàn bộ nội dung một file descriptor, đọc theo khối 64KB.
 *
 * Dùng pread() với offset tự quản lý nên không làm thay đổi vị trí đọc hiện tại của fd,
 * và không nạp cả file vào bộ nhớ.
 * @param[in] fd File descriptor đã mở ở chế độ đọc.
 * @param[out] out Bộ đệm ít nhất 33 byte nhận chuỗi MD5 hex IN HOA.
 * @return 0 nếu thành công; -1 nếu lỗi đọc, khi đó out chỉ là MD5 của phần đã đọc và không dùng được.
 */
int md5_fd_hex(int fd, char out[33])
{
    uint8_t buf[65536];
    off_t off = 0;
    md5_t *m = md5_new();
    for (;;) {
        ssize_t r = pread(fd, buf, sizeof buf, off);
        if (r < 0) {
            if (errno == EINTR) continue;
            md5_final_hex(m, out);      // Vẫn kết thúc băm để giải phóng ngữ cảnh
            return -1;
        }
        if (r == 0) break;              // Đã đọc hết file
        md5_update(m, buf, (size_t)r);
        off += r;
    }
    md5_final_hex(m, out);
    return 0;
}

/**
 * @brief Tách chuỗi MD5 hex thành chuỗi chữ cái và chuỗi chữ số theo đề bài.
 *
 * MD5 hex chỉ gồm 0-9 và A-F, nên ký tự không phải chữ số đều là chữ cái.
 * @param[in] md5 Chuỗi MD5 hex 32 ký tự.
 * @param[out] letters Bộ đệm nhận các chữ cái, ít nhất 33 byte.
 * @param[out] digits Bộ đệm nhận các chữ số, ít nhất 33 byte.
 */
void split_md5(const char md5[33], char *letters, char *digits)
{
    int l = 0, d = 0;
    for (int i = 0; md5[i]; i++) {
        if (md5[i] >= '0' && md5[i] <= '9') digits[d++] = md5[i];
        else letters[l++] = md5[i];
    }
    letters[l] = 0;
    digits[d] = 0;
}
