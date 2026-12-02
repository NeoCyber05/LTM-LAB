#ifndef MD5_H
#define MD5_H

#include <stddef.h>
#include <openssl/evp.h>

/**
 * @brief Cấu trúc ngữ cảnh tính toán mã băm MD5 dựa trên OpenSSL EVP API.
 * Giúp mã nguồn gọn gàng, tận dụng thư viện mật mã chuẩn của Linux.
 */
typedef struct {
    EVP_MD_CTX *context;
} MD5_CTX;

/**
 * @brief Khởi tạo ngữ cảnh băm MD5 qua OpenSSL EVP API.
 * @param[out] ctx Con trỏ tới cấu trúc MD5_CTX cần khởi tạo.
 */
void md5Init(MD5_CTX *ctx);

/**
 * @brief Nạp dữ liệu vào luồng băm MD5.
 * @param[in,out] ctx Con trỏ ngữ cảnh MD5.
 * @param[in] data Vùng nhớ chứa dữ liệu cần băm.
 * @param[in] length Độ dài dữ liệu (tính bằng byte).
 */
void md5Update(MD5_CTX *ctx, const void *data, size_t length);

/**
 * @brief Hoàn tất băm MD5 và xuất mã băm 16 byte (128 bit).
 * Tự động giải phóng ngữ cảnh OpenSSL bên trong.
 * @param[in,out] ctx Con trỏ ngữ cảnh MD5.
 * @param[out] digest Mảng 16 byte nhận kết quả mã băm.
 */
void md5Final(MD5_CTX *ctx, unsigned char digest[16]);

/**
 * @brief Chuyển đổi mã băm 16 byte sang chuỗi ký tự hex in hoa 32 ký tự.
 * @param[in] digest Mảng 16 byte mã băm MD5.
 * @param[out] hexOut Bộ đệm nhận kết quả (tối thiểu 33 byte: 32 ký tự hex + '\0').
 */
void md5ToHexUpper(const unsigned char digest[16], char hexOut[33]);

/**
 * @brief Hàm tiện ích tính trực tiếp MD5 cho một khối dữ liệu và trả về chuỗi hex in hoa.
 * @param[in] data Vùng nhớ dữ liệu cần tính băm.
 * @param[in] length Số byte dữ liệu.
 * @param[out] hexOut Bộ đệm nhận chuỗi hex 32 ký tự in hoa + '\0'.
 */
void md5StringUpper(const void *data, size_t length, char hexOut[33]);

/**
 * @brief Tách chuỗi hex MD5 thành 2 chuỗi: chỉ chứa chữ cái và chỉ chứa chữ số.
 * Theo yêu cầu đề bài (ví dụ "E5F9..." -> chuỗi chữ "EF...", chuỗi số "59...").
 * @param[in] hex Chuỗi hex đầu vào (kết thúc bằng '\0').
 * @param[out] lettersOut Bộ đệm nhận các ký tự chữ cái (tối thiểu 33 byte).
 * @param[out] digitsOut Bộ đệm nhận các ký tự chữ số (tối thiểu 33 byte).
 */
void splitLettersDigits(const char *hex, char *lettersOut, char *digitsOut);

#endif
