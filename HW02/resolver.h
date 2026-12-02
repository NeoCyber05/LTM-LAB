#ifndef RESOLVER_H
#define RESOLVER_H

#include <stddef.h>

#include "network_utils.h"

#define DNS_MAX_ADDRESSES 32
#define DNS_IPV4_TEXT_LENGTH 16

/**
 * @brief Phân giải tên miền bằng bộ phân giải DNS của hệ điều hành.
 *
 * @param[in] domain Tên miền cần phân giải.
 * @param[out] addresses Mảng nhận các địa chỉ IPv4 theo thứ tự trả về.
 * @param[in] capacity Số phần tử tối đa của addresses.
 * @param[out] addressCount Số địa chỉ IPv4 đã lưu.
 * @return 1 nếu có ít nhất một địa chỉ IPv4, ngược lại trả về 0.
 */
int resolveDomain(
    const char *domain,
    char addresses[][DNS_IPV4_TEXT_LENGTH],
    size_t capacity,
    size_t *addressCount
);

#endif
