// Phần dùng chung cho server và client: MD5 (thư viện OpenSSL), tách chữ/số, đọc cổng.
#ifndef COMMON_H
#define COMMON_H

#include <ctype.h>
#include <openssl/md5.h>
#include <stdio.h>
#include <string.h>

#define MAX_STRING_LENGTH 1000            // độ dài tối đa của một xâu
#define MAX_FILE_SIZE (10 * 1024 * 1024)  // file phải nhỏ hơn 10MB
#define FILE_CHUNK_SIZE 8192              // kích thước mỗi khối đọc/gửi file
#define MD5_HEX_SIZE 33                   // 32 ký tự HEX + '\0'
#define RESPONSE_SIZE 128                 // bộ đệm cho 1 dòng phản hồi của server
#define MIN_PORT 1
#define MAX_PORT 65535

// Đổi 16 byte băm sang 32 ký tự HEX in hoa (giao thức yêu cầu in hoa).
static void toHex(const unsigned char digest[MD5_DIGEST_LENGTH], char hexOut[MD5_HEX_SIZE]) {
    for (int i = 0; i < MD5_DIGEST_LENGTH; i++) {
        sprintf(hexOut + 2 * i, "%02X", digest[i]);
    }
}

static void md5OfString(const char *text, char hexOut[MD5_HEX_SIZE]) {
    unsigned char digest[MD5_DIGEST_LENGTH];
    MD5((const unsigned char *)text, strlen(text), digest);
    toHex(digest, hexOut);
}

// MD5 của file, đọc từng khối để không phải giữ cả file (tới ~10MB) trong RAM.
// Trả 0 nếu không mở được file.
static int md5OfFile(const char *filePath, char hexOut[MD5_HEX_SIZE]) {
    FILE *file = fopen(filePath, "rb");
    if (!file) {
        return 0;
    }
    MD5_CTX context;
    unsigned char chunk[FILE_CHUNK_SIZE];
    unsigned char digest[MD5_DIGEST_LENGTH];
    size_t bytesRead;
    MD5_Init(&context);
    while ((bytesRead = fread(chunk, 1, sizeof chunk, file)) > 0) {
        MD5_Update(&context, chunk, bytesRead);
    }
    MD5_Final(digest, &context);
    fclose(file);
    toHex(digest, hexOut);
    return 1;
}

// Tách chuỗi MD5 thành xâu chữ cái và xâu chữ số.
static void splitLettersDigits(const char md5Hex[MD5_HEX_SIZE],
                               char letters[MD5_HEX_SIZE],
                               char digits[MD5_HEX_SIZE]) {
    int letterCount = 0;
    int digitCount = 0;
    for (int i = 0; md5Hex[i]; i++) {
        if (isdigit((unsigned char)md5Hex[i])) {
            digits[digitCount++] = md5Hex[i];
        } else {
            letters[letterCount++] = md5Hex[i];
        }
    }
    letters[letterCount] = 0;
    digits[digitCount] = 0;
}

/**
 * @brief Đọc một số nguyên thuần trong khoảng [minValue, maxValue] từ xâu.
 *
 * Dùng cho cả số cổng lẫn IdleSec của server.
 *
 * @return Giá trị đọc được, hoặc -1 nếu không hợp lệ (minValue luôn >= 1 nên không nhập nhằng).
 */
static int parseIntInRange(const char *text, int minValue, int maxValue) {
    int value;
    int parsedChars = 0;
    int fieldsParsed = sscanf(text, "%d%n", &value, &parsedChars);
    if (fieldsParsed != 1 || text[parsedChars] != 0) {
        return -1;  // không phải số nguyên thuần (ví dụ "55a")
    }
    if (value < minValue || value > maxValue) {
        return -1;
    }
    return value;
}

// Đọc số cổng MIN_PORT..MAX_PORT từ xâu; trả -1 nếu không hợp lệ.
static int parsePort(const char *text) {
    return parseIntInRange(text, MIN_PORT, MAX_PORT);
}

#endif
