#include <stdio.h>

#include "cloudflare_filter.h"
#include "network_utils.h"
#include "resolver.h"

/**
 * @brief Nhận tên miền từ dòng lệnh, phân giải IP và kiểm tra Cloudflare.
 *
 * @param[in] argc Số lượng đối số dòng lệnh.
 * @param[in] argv Danh sách đối số dòng lệnh.
 * @return 0 khi chương trình xử lý xong, 1 khi nhập sai hoặc mất Internet.
 */
int main(int argc, char *argv[]) {
    char addresses[DNS_MAX_ADDRESSES][DNS_IPV4_TEXT_LENGTH];
    size_t addressCount;
    size_t i;

    if (argc != 2) {
        fprintf(stderr, "Usage: %s <domain>\n", argv[0]);
        return 1;
    }

    if (!hasInternetConnection()) {
        puts("No internet connection");
        return 1;
    }

    if (!resolveDomain(argv[1], addresses, DNS_MAX_ADDRESSES, &addressCount)) {
        puts("Not found information");
        return 0;
    }

    printf("Official IP: %s\n", addresses[0]);
    if (addressCount > 1) {
        puts("Alias IP:");
        for (i = 1; i < addressCount; ++i) {
            puts(addresses[i]);
        }
    }

    if (cloudflareDomainIsBlocked(argv[1])) {
        puts("This site is not for you!");
    }

    return 0;
}
