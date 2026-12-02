/*
 * protocol.c - Cài đặt các hàm tiện ích dùng chung giữa server và client (HW4)
 */

#include "protocol.h"

#include <stdio.h>          /* snprintf */
#include <stdlib.h>         /* strtol */
#include <string.h>         /* strcmp, strlen */
#include <ctype.h>          /* isalnum */
#include <errno.h>          /* errno */
#include <arpa/inet.h>      /* inet_pton, inet_ntop, ntohs */

#define DECIMAL_BASE 10

int isExitToken(const char *message) {
    return strcmp(message, EXIT_TOKEN_AT) == 0 || strcmp(message, EXIT_TOKEN_HASH) == 0;
}

int isAlphanumericString(const char *message) {
    const char *cursor;

    if (*message == '\0') {
        return 0;
    }
    for (cursor = message; *cursor != '\0'; cursor++) {
        /* Ép sang unsigned char: isalnum() có hành vi không xác định với giá trị âm
         * (byte UTF-8 như chữ tiếng Việt có dấu sẽ âm nếu char là signed). */
        if (!isalnum((unsigned char)*cursor)) {
            return 0;
        }
    }
    return 1;
}

int parsePort(const char *portText) {
    char *parseEnd;
    long portValue;

    /* Dùng strtol thay atoi để phát hiện được "abc", "55ab" và tràn số. */
    errno = 0;
    portValue = strtol(portText, &parseEnd, DECIMAL_BASE);
    if (errno != 0 || parseEnd == portText || *parseEnd != '\0') {
        return -1;
    }
    if (portValue < MIN_PORT || portValue > MAX_PORT) {
        return -1;
    }
    return (int)portValue;
}

int parseIpv4(const char *ipText, struct in_addr *ipAddress) {
    /* inet_pton chặt hơn inet_addr: từ chối "999.999.999.999", "1.2.3",
     * và không nhầm "255.255.255.255" với giá trị lỗi INADDR_NONE. */
    return inet_pton(AF_INET, ipText, ipAddress) == 1;
}

size_t trimNewline(char *text) {
    size_t length = strlen(text);

    /* Xóa cả '\r' để xử lý đúng khi input đến từ terminal/tệp kiểu Windows. */
    while (length > 0 && (text[length - 1] == '\n' || text[length - 1] == '\r')) {
        text[--length] = '\0';
    }
    return length;
}

void formatAddress(const struct sockaddr_in *address, char *buffer, size_t bufferSize) {
    char ipText[INET_ADDRSTRLEN];

    /* inet_ntop thay inet_ntoa: inet_ntoa trả về buffer tĩnh dùng chung,
     * gọi 2 lần trong cùng một biểu thức sẽ ghi đè kết quả của nhau. */
    if (inet_ntop(AF_INET, &address->sin_addr, ipText, sizeof(ipText)) == NULL) {
        snprintf(ipText, sizeof(ipText), "?");
    }
    /* ntohs(): port trong sockaddr_in ở network byte order, đổi về host để in. */
    snprintf(buffer, bufferSize, "%s:%d", ipText, ntohs(address->sin_port));
}

int isSameAddress(const struct sockaddr_in *first, const struct sockaddr_in *second) {
    /* So sánh trực tiếp ở network byte order, không cần đổi thứ tự byte. */
    return first->sin_addr.s_addr == second->sin_addr.s_addr
           && first->sin_port == second->sin_port;
}
