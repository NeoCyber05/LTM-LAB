/* Các kiểm tra dùng chung ở hai đầu giao thức. */
#ifndef CHAT_H
#define CHAT_H
#include "common.h"
#include <stdlib.h>
#include <string.h>
#include <wchar.h>
#include <locale.h>

/* Tách tại đúng một space để giữ khoảng trắng đầu nội dung MSG. */
static inline char *nextToken(char **cursor) {
    char *start = *cursor + strspn(*cursor, " ");
    char *end = start + strcspn(start, " ");
    if (*end) {
        *end++ = '\0';
    }
    *cursor = end;
    return start;
}

/* Chỉ cho phép các ký tự ASCII thuộc bảng tên tài khoản. */
static inline int validUser(const char *name) {
    size_t length = strlen(name);
    return length >= MIN_USER_LEN && length <= MAX_USER_LEN &&
        strspn(name, "ABCDEFGHIJKLMNOPQRSTUVWXYZabcdefghijklmnopqrstuvwxyz0123456789_") == length;
}

/* Chỉ nhận một thành phần đường dẫn. */
static inline int validName(const char *name) {
    return *name && strlen(name) <= MAX_FNAME_LEN && !strpbrk(name, "/\\");
}

/* Tránh việc strtoul chấp nhận dấu âm hoặc dấu cộng. */
static inline int decimal(const char *value) {
    return *value && !value[strspn(value, "0123456789")];
}

/* split_msg sao chép header, kiểm tra cả NUL ẩn và UTF-8 trước khi tách token. */
static inline int readHeader(unsigned char *plain, size_t length, char *header,
                             const unsigned char **body, size_t *bodyLength) {
    return split_msg(plain, length, header, MAX_HEADER_LEN + 1, body, bodyLength) == 0 &&
        strlen(header) + 1 + *bodyLength == length &&
        mbstowcs(NULL, header, 0) != (size_t)-1;
}
#endif
