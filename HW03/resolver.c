#include "resolver.h"

#include <arpa/inet.h>
#include <netdb.h>

/**
 * @brief Phân giải tên miền bằng gethostbyname() và sao chép các IPv4 trả về.
 *
 * Hàm hệ thống giúp phần hiển thị IP ngắn gọn; thứ tự địa chỉ giữ nguyên để
 * phần tử đầu là Official IP và các phần tử sau là Alias IP.
 *
 * @param[in] domain Tên miền cần phân giải.
 * @param[out] addresses Mảng nhận các địa chỉ IPv4.
 * @param[in] capacity Số phần tử tối đa của addresses.
 * @param[out] addressCount Số địa chỉ đã lưu.
 * @return 1 nếu có ít nhất một IPv4, ngược lại trả về 0.
 */
int resolveDomain(const char *domain,
                  char addresses[][DNS_IPV4_TEXT_LENGTH],
                  size_t capacity, size_t *addressCount) {
    struct hostent *host;
    size_t i;

    if (domain == NULL || addresses == NULL || addressCount == NULL) { // Kiểm tra đầu vào trước khi phân giải.
        return 0;
    }

    host = gethostbyname(domain); // Lấy các địa chỉ IPv4 của tên miền.
    if (host == NULL || host->h_addrtype != AF_INET) { // Bài tập chỉ lưu địa chỉ IPv4.
        return 0;
    }

    *addressCount = 0;
    for (i = 0; host->h_addr_list[i] != NULL && i < capacity; ++i) { // Tôn trọng sức chứa mảng.
        if (inet_ntop(AF_INET, host->h_addr_list[i],
                      addresses[i], DNS_IPV4_TEXT_LENGTH) == NULL) {
            return 0;
        }
        ++(*addressCount);
    }

    return *addressCount > 0;
}
