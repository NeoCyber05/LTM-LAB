#include "md5.h"
#include <stdio.h>
#include <string.h>
#include <ctype.h>

void md5Init(MD5_CTX *ctx)
{
    if (ctx == NULL) {
        return;
    }
    // Khởi tạo ngữ cảnh băm EVP với thuật toán MD5 của OpenSSL
    ctx->context = EVP_MD_CTX_new();
    if (ctx->context != NULL) {
        EVP_DigestInit_ex(ctx->context, EVP_md5(), NULL);
    }
}

void md5Update(MD5_CTX *ctx, const void *data, size_t length)
{
    if (ctx == NULL || ctx->context == NULL || data == NULL || length == 0) {
        return;
    }
    // Nạp thêm khối dữ liệu vào ngữ cảnh băm
    EVP_DigestUpdate(ctx->context, data, length);
}

void md5Final(MD5_CTX *ctx, unsigned char digest[16])
{
    if (ctx == NULL || ctx->context == NULL) {
        memset(digest, 0, 16);
        return;
    }

    // Kết xuất mã băm MD5 16 byte (128 bit) và giải phóng ngữ cảnh OpenSSL
    unsigned int digestLength = 0;
    EVP_DigestFinal_ex(ctx->context, digest, &digestLength);
    EVP_MD_CTX_free(ctx->context);
    ctx->context = NULL;
}

void md5ToHexUpper(const unsigned char digest[16], char hexOut[33])
{
    // Chuyển 16 byte nhị phân thành chuỗi hex 32 ký tự in hoa + ký tự kết thúc '\0'
    for (int byteIndex = 0; byteIndex < 16; byteIndex++) {
        snprintf(hexOut + (byteIndex * 2), 3, "%02X", digest[byteIndex]);
    }
    hexOut[32] = '\0';
}

void md5StringUpper(const void *data, size_t length, char hexOut[33])
{
    MD5_CTX hashContext;
    unsigned char digestBytes[16];

    md5Init(&hashContext);
    md5Update(&hashContext, data, length);
    md5Final(&hashContext, digestBytes);
    md5ToHexUpper(digestBytes, hexOut);
}

void splitLettersDigits(const char *hex, char *lettersOut, char *digitsOut)
{
    size_t letterIndex = 0;
    size_t digitIndex = 0;

    // Duyệt qua từng ký tự của chuỗi hex để phân loại chữ cái và chữ số
    for (const char *characterPointer = hex; *characterPointer != '\0'; characterPointer++) {
        if (isalpha((unsigned char)*characterPointer)) {
            lettersOut[letterIndex++] = *characterPointer;
        } else if (isdigit((unsigned char)*characterPointer)) {
            digitsOut[digitIndex++] = *characterPointer;
        }
    }
    lettersOut[letterIndex] = '\0';
    digitsOut[digitIndex] = '\0';
}
