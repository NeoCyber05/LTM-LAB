/**
 * @file protocol.c
 * @brief Hiện thực các hàm tiện ích phân tích cổng, kiểm tra xâu và cắt tỉa ký tự xuống dòng.
 */

#include <ctype.h>
#include <errno.h>
#include <stdlib.h>
#include <string.h>
#include "protocol.h"

/**
 * @brief Phân tích và kiểm tra tính hợp lệ của chuỗi cổng mạng.
 *
 * Sử dụng hàm strtol() kết hợp kiểm tra errno và endPointer để phát hiện triệt để
 * các lỗi nhập liệu như chuỗi chứa chữ cái hoặc tràn số nguyên.
 *
 * @param[in] portString Chuỗi chứa số hiệu cổng.
 * @return Số hiệu cổng hợp lệ (1..65535), hoặc -1 nếu cổng không hợp lệ.
 */
int parsePort(const char *portString) {
    char *endPointer;
    long parsedPort;

    if (portString == NULL || *portString == '\0') {
        return -1;
    }

    errno = 0;
    parsedPort = strtol(portString, &endPointer, 10);

    /* Cổng phải là số nguyên thuần túy và nằm trong dải cổng hợp lệ 1 - 65535 */
    if (errno != 0 || *endPointer != '\0' || parsedPort < 1 || parsedPort > 65535) {
        return -1;
    }

    return (int)parsedPort;
}

/**
 * @brief Kiểm tra xâu ký tự chỉ gồm chữ cái và chữ số ([a-zA-Z0-9]).
 *
 * Ép kiểu ký tự sang (unsigned char) trước khi truyền vào isalnum() nhằm ngăn ngừa
 * hành vi không xác định (undefined behavior) khi gặp ký tự có giá trị âm.
 *
 * @param[in] inputString Chuỗi cần kiểm tra.
 * @return 1 nếu chuỗi hợp lệ; 0 nếu chuỗi rỗng hoặc chứa ký tự đặc biệt/khoảng trắng.
 */
int isAlnumString(const char *inputString) {
    if (inputString == NULL || *inputString == '\0') {
        return 0;
    }

    for (; *inputString != '\0'; inputString++) {
        if (!isalnum((unsigned char)*inputString)) {
            return 0;
        }
    }

    return 1;
}

/**
 * @brief Loại bỏ ký tự xuống dòng '\n' và '\r' ở cuối chuỗi ký tự.
 *
 * @param[in,out] targetString Chuỗi cần cắt tỉa ký tự xuống dòng.
 */
void trimNewline(char *targetString) {
    size_t length;

    if (targetString == NULL) {
        return;
    }

    length = strlen(targetString);
    while (length > 0 && (targetString[length - 1] == '\n' || targetString[length - 1] == '\r')) {
        targetString[--length] = '\0';
    }
}
