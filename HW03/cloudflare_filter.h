#ifndef CLOUDFLARE_FILTER_H
#define CLOUDFLARE_FILTER_H

/**
 * @brief Kiểm tra tên miền có bị Cloudflare Family DNS chặn hay không.
 *
 * @param[in] domain Tên miền cần kiểm tra.
 * @return 1 nếu phản hồi có bản ghi A là 0.0.0.0, ngược lại trả về 0.
 */
int cloudflareDomainIsBlocked(const char *domain);

#endif
