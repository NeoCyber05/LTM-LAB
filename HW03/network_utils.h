#ifndef NETWORK_UTILS_H
#define NETWORK_UTILS_H

#include <stddef.h>

#define DNS_SERVER_PORT 53
#define DNS_BUFFER_SIZE 512
#define DNS_TIMEOUT_SECONDS 2
#define DNS_HEADER_SIZE 12

/**
 * @brief Gửi một truy vấn DNS bằng UDP và nhận phản hồi thô.
 *
 * @param[in] serverIp Địa chỉ IPv4 của máy chủ DNS.
 * @param[in] domain Tên miền cần truy vấn.
 * @param[out] response Bộ đệm nhận phản hồi DNS.
 * @param[out] responseLength Số byte thực tế nhận được.
 * @return 1 nếu nhận được tối thiểu DNS header, ngược lại trả về 0.
 */
int sendDnsQuery(
    const char *serverIp,
    const char *domain,
    unsigned char *response,
    size_t *responseLength
);

/**
 * @brief Kiểm tra Internet bằng cách lần lượt thử DNS 8.8.8.8 và 1.1.1.1.
 *
 * @return 1 nếu một máy chủ DNS phản hồi, ngược lại trả về 0.
 */
int hasInternetConnection(void);

#endif
