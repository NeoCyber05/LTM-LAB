#ifndef CRAWLER_H
#define CRAWLER_H

#include <stddef.h>

/**
 * @brief Tải trang chủ của tên miền và lưu link, text, video thành CSV.
 *
 * Hàm chỉ xử lý trang được chỉ định, không lần theo các liên kết con.
 *
 * @param[in] domain Tên miền đã được phân giải và kiểm tra an toàn.
 * @return 1 nếu tải và lưu đủ ba tệp CSV, ngược lại trả về 0.
 */
int crawlWebsite(const char *domain);

/**
 * @brief Phân tích HTML và lưu link, text, video vào ba tệp CSV.
 *
 * Tách bước phân tích khỏi tải mạng để có thể kiểm tra bằng HTML mẫu offline.
 *
 * @param[in] html Nội dung HTML UTF-8.
 * @param[in] htmlLength Số byte hợp lệ trong html.
 * @param[in] pageUrl URL gốc dùng để chuyển liên kết tương đối thành tuyệt đối.
 * @return 1 nếu phân tích và ghi đủ các tệp CSV, ngược lại trả về 0.
 */
int parseHtmlToCsv(const char *html, size_t htmlLength, const char *pageUrl);

#endif
