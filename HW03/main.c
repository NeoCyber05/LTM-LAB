#include <locale.h>
#include <stdio.h>

#include "cloudflare_filter.h"
#include "crawler.h"
#include "network_utils.h"
#include "resolver.h"

/**
 * @brief Phân giải tên miền và thu thập dữ liệu nếu tên miền an toàn.
 *
 * @param[in] argc Số lượng đối số dòng lệnh.
 * @param[in] argv Danh sách đối số dòng lệnh.
 * @return 0 nếu xử lý thành công, 1 nếu đầu vào hoặc thao tác mạng thất bại.
 */
int main(int argc, char *argv[]) {
    char addresses[DNS_MAX_ADDRESSES][DNS_IPV4_TEXT_LENGTH];
    size_t addressCount;
    size_t i;

    setlocale(LC_COLLATE, ""); // Dùng locale hệ thống khi sắp xếp CSV.
    if (argc != 2) { // Chương trình cần đúng một tên miền.
        fprintf(stderr, "Usage: %s <domain>\n", argv[0]);
        return 1;
    }

    if (!hasInternetConnection()) { // Dừng sớm nếu không truy cập được mạng.
        puts("No internet connection");
        return 1;
    }

    if (!resolveDomain(argv[1], addresses, DNS_MAX_ADDRESSES,
                       &addressCount)) {
        puts("Not found information");
        return 0;
    }

    printf("Official IP: %s\n", addresses[0]); // Địa chỉ đầu tiên là IP chính.
    if (addressCount > 1) {
        puts("Alias IP:");
        for (i = 1; i < addressCount; ++i) {
            puts(addresses[i]);
        }
    }

    if (cloudflareDomainIsBlocked(argv[1])) { // Chỉ crawl tên miền an toàn.
        puts("This site is not for you!");
        return 0;
    }

    return crawlWebsite(argv[1]) ? 0 : 1; // Trả mã lỗi nếu crawl thất bại.
}
