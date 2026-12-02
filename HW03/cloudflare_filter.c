#include "cloudflare_filter.h"

#include "network_utils.h"

#define CLOUDFLARE_FAMILY_DNS "1.1.1.3"

/**
 * @brief Đọc số nguyên 16-bit được lưu theo network byte order.
 *
 * @param[in] data Con trỏ đến byte đầu của trường DNS.
 * @return Giá trị 16-bit theo thứ tự byte của máy hiện tại.
 */
static unsigned short readU16(const unsigned char *data) {
    return (unsigned short)((data[0] << 8) | data[1]);
}

/**
 * @brief Bỏ qua một tên DNS thường hoặc tên được nén bằng con trỏ.
 *
 * @param[in] packet Gói DNS nhận được.
 * @param[in] length Số byte hợp lệ trong packet.
 * @param[in,out] offset Vị trí đọc hiện tại trong packet.
 * @return 1 nếu bỏ qua tên thành công, ngược lại trả về 0.
 */
static int skipDnsName(const unsigned char *packet, size_t length,
                       size_t *offset) {
    while (*offset < length) {
        unsigned char labelLength = packet[*offset];

        if ((labelLength & 0xc0) == 0xc0) { // Hai byte này là con trỏ nén tên DNS.
            if (*offset + 1 >= length) {
                return 0;
            }
            *offset += 2;
            return 1;
        }
        if (labelLength == 0) { // Byte 0 đánh dấu kết thúc tên.
            ++(*offset);
            return 1;
        }
        if (labelLength > 63 || *offset + labelLength + 1 > length) {
            return 0;
        }
        *offset += labelLength + 1;
    }

    return 0;
}

/**
 * @brief Kiểm tra A record 0.0.0.0 do Cloudflare Family DNS trả về.
 *
 * @param[in] domain Tên miền cần kiểm tra.
 * @return 1 nếu tên miền bị chặn, ngược lại trả về 0.
 */
int cloudflareDomainIsBlocked(const char *domain) {
    unsigned char response[DNS_BUFFER_SIZE];
    size_t responseLength;
    size_t offset = DNS_HEADER_SIZE;
    unsigned short questionCount;
    unsigned short answerCount;
    size_t i;

    if (!sendDnsQuery(CLOUDFLARE_FAMILY_DNS, domain,
                      response, &responseLength)) {
        return 0;
    }

    questionCount = readU16(response + 4); // Bỏ phần câu hỏi trước khi đọc answer.
    answerCount = readU16(response + 6);
    for (i = 0; i < questionCount; ++i) { // Mỗi câu hỏi có tên, type và class.
        if (!skipDnsName(response, responseLength, &offset) ||
            offset + 4 > responseLength) { // Không đọc vượt gói DNS.
            return 0;
        }
        offset += 4;
    }

    for (i = 0; i < answerCount; ++i) { // Kiểm tra lần lượt các bản ghi trả về.
        unsigned short type;
        unsigned short classCode;
        unsigned short dataLength;

        if (!skipDnsName(response, responseLength, &offset) ||
            offset + 10 > responseLength) { // Header answer cần đủ 10 byte.
            return 0;
        }

        type = readU16(response + offset);
        classCode = readU16(response + offset + 2);
        dataLength = readU16(response + offset + 8);
        offset += 10;

        if (offset + dataLength > responseLength) { // Kiểm tra chiều dài trước khi đọc.
            return 0;
        }
        if (type == 1 && classCode == 1 && dataLength == 4 &&
            response[offset] == 0 && response[offset + 1] == 0 &&
            response[offset + 2] == 0 && response[offset + 3] == 0) { // 0.0.0.0 báo tên miền bị chặn.
            return 1;
        }
        offset += dataLength;
    }

    return 0;
}
