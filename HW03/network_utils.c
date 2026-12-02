#include "network_utils.h"

#include <arpa/inet.h>
#include <netinet/in.h>
#include <string.h>
#include <sys/socket.h>
#include <sys/time.h>
#include <time.h>
#include <unistd.h>

/**
 * @brief Mã hóa tên miền dạng dấu chấm thành các nhãn DNS.
 *
 * DNS gửi độ dài trước mỗi nhãn và kết thúc bằng byte 0, khác với chuỗi
 * "google.com" nhận từ dòng lệnh.
 *
 * @param[out] packet Bộ đệm gói DNS cần ghi.
 * @param[in,out] offset Vị trí ghi hiện tại trong packet.
 * @param[in] domain Tên miền dạng dấu chấm.
 * @return 1 nếu tên miền vừa bộ đệm và hợp lệ, ngược lại trả về 0.
 */
static int appendDomainName(unsigned char *packet, size_t *offset,
                            const char *domain) {
    const char *labelStart = domain;
    const char *cursor = domain;

    if (domain == NULL || *domain == '\0') { // Không mã hóa tên miền rỗng.
        return 0;
    }

    while (1) {
        size_t labelLength;

        if (*cursor != '.' && *cursor != '\0') {
            ++cursor;
            continue;
        }

        labelLength = (size_t)(cursor - labelStart); // DNS giới hạn mỗi nhãn tối đa 63 byte.
        if (labelLength == 0 || labelLength > 63 ||
            *offset + labelLength + 1 >= DNS_BUFFER_SIZE) {
            return 0;
        }

        packet[(*offset)++] = (unsigned char)labelLength;
        memcpy(packet + *offset, labelStart, labelLength);
        *offset += labelLength;

        if (*cursor == '\0') { // Đóng tên miền bằng nhãn rỗng.
            packet[(*offset)++] = 0;
            return 1;
        }
        labelStart = ++cursor;
    }
}

/**
 * @brief Gửi một truy vấn DNS UDP và nhận phản hồi không phân tích nội dung.
 *
 * @param[in] serverIp Địa chỉ IPv4 của máy chủ DNS.
 * @param[in] domain Tên miền cần truy vấn.
 * @param[out] response Bộ đệm nhận phản hồi DNS.
 * @param[out] responseLength Số byte thực tế nhận được.
 * @return 1 nếu nhận được tối thiểu DNS header, ngược lại trả về 0.
 */
int sendDnsQuery(const char *serverIp, const char *domain,
                 unsigned char *response, size_t *responseLength) {
    static unsigned short sequence = 0;
    unsigned char query[DNS_BUFFER_SIZE] = {0};
    struct sockaddr_in serverAddress;
    struct timeval timeout;
    unsigned short transactionId;
    size_t queryLength = DNS_HEADER_SIZE;
    ssize_t bytesReceived;
    int socketFd;

    if (response == NULL || responseLength == NULL ||
        !appendDomainName(query, &queryLength, domain) ||
        queryLength + 4 > DNS_BUFFER_SIZE) {
        return 0;
    }

    transactionId = (unsigned short)(time(NULL) + ++sequence); // Ghép thời gian và bộ đếm để tạo ID truy vấn.
    query[0] = (unsigned char)(transactionId >> 8);
    query[1] = (unsigned char)transactionId;
    /* Cờ RD yêu cầu máy chủ DNS tự phân giải khi chưa có dữ liệu cache. */
    query[2] = 1;
    query[5] = 1;
    query[queryLength++] = 0;
    query[queryLength++] = 1;
    query[queryLength++] = 0;
    query[queryLength++] = 1;

    memset(&serverAddress, 0, sizeof(serverAddress));
    serverAddress.sin_family = AF_INET;
    /* Port phải được đổi sang network byte order trước khi gửi qua socket. */
    serverAddress.sin_port = htons(DNS_SERVER_PORT);
    if (inet_pton(AF_INET, serverIp, &serverAddress.sin_addr) != 1) { // Từ chối địa chỉ DNS sai định dạng.
        return 0;
    }

    socketFd = socket(AF_INET, SOCK_DGRAM, 0); // DNS dùng gói UDP.
    if (socketFd < 0) {
        return 0;
    }

    /* Timeout tránh chương trình treo nếu máy chủ DNS không phản hồi. */
    timeout.tv_sec = DNS_TIMEOUT_SECONDS;
    timeout.tv_usec = 0;
    if (setsockopt(socketFd, SOL_SOCKET, SO_RCVTIMEO,
                   &timeout, sizeof(timeout)) < 0 ||
        sendto(socketFd, query, queryLength, 0,
               (struct sockaddr *)&serverAddress,
               sizeof(serverAddress)) != (ssize_t)queryLength) { // Đóng socket nếu cấu hình/gửi lỗi.
        close(socketFd);
        return 0;
    }

    bytesReceived = recvfrom(socketFd, response, DNS_BUFFER_SIZE, 0, NULL, NULL); // Nhận phản hồi DNS.
    close(socketFd);
    if (bytesReceived < DNS_HEADER_SIZE) { // Phản hồi ngắn hơn header DNS là không hợp lệ.
        return 0;
    }

    *responseLength = (size_t)bytesReceived;
    return 1;
}

/**
 * @brief Kiểm tra Internet bằng hai máy chủ DNS công cộng.
 *
 * @return 1 nếu nhận phản hồi DNS hợp lệ từ ít nhất một máy chủ, ngược lại 0.
 */
int hasInternetConnection(void) {
    static const char *dnsServers[] = {"8.8.8.8", "1.1.1.1"};
    unsigned char response[DNS_BUFFER_SIZE];
    size_t responseLength;
    size_t i;

    for (i = 0; i < sizeof(dnsServers) / sizeof(dnsServers[0]); ++i) { // Thử DNS dự phòng nếu máy đầu không đáp.
        if (sendDnsQuery(dnsServers[i], "google.com", response,
                         &responseLength)) {
            return 1;
        }
    }

    return 0;
}
