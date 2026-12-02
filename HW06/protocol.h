#ifndef PROTOCOL_H
#define PROTOCOL_H

#include <stddef.h>
#include <sys/types.h>

/**
 * Giao thức tầng ứng dụng được thiết kế trên nền dòng byte TCP (stream-oriented).
 * Do TCP không bảo toàn ranh giới thông điệp (message boundary), giao thức dùng header
 * kết thúc bằng ký tự '\n' và quy định rõ số byte payload truyền ngay sau đó:
 *
 *   Client -> Server : "STR <length>\n"            tiếp theo là <length> byte chuỗi
 *   Client -> Server : "FILE <size> <name>\n"      tiếp theo là <size> byte dữ liệu file
 *   Server -> Client : "<chuỗi chữ>\n" rồi "<chuỗi số>\n"  (phản hồi Mode 1, 2 lần gửi riêng biệt)
 *   Server -> Client : "<chuỗi MD5 32 ký tự hex in hoa>\n" (phản hồi Mode 2)
 *   Server -> Client : "Error: <thông báo lỗi>\n"          (khi yêu cầu không hợp lệ)
 */

#define CHUNK_SIZE      8192                   // Kích thước khối truyền/nhận I/O (8KB, đúng yêu cầu đề bài)
#define MAX_LINE        4096                   // Kích thước tối đa cho 1 dòng header hoặc dòng phản hồi
#define MAX_STR_LEN     65536                  // Giới hạn độ dài an toàn cho chuỗi ở Mode 1
#define MAX_FILE_SIZE   (10LL * 1024 * 1024)   // Kích thước file tối đa: nghiêm ngặt dưới 10MB

#define ERR_NON_ALNUM   "Error: String contains non-alphanumeric characters"

/**
 * @brief Gửi chính xác 'length' byte qua socket.
 * Do hàm send() có thể chỉ gửi được một phần dữ liệu (partial send), hàm này lặp lại
 * cho đến khi toàn bộ dữ liệu đã được đẩy vào socket buffer.
 * @param socketFd Descriptor của socket kết nối.
 * @param data Vùng nhớ chứa dữ liệu cần gửi.
 * @param length Số byte cần gửi.
 * @return 0 nếu gửi thành công đủ số byte, -1 nếu gặp lỗi socket.
 */
int sendAll(int socketFd, const void *data, size_t length);

/**
 * @brief Nhận chính xác 'length' byte từ socket.
 * Lặp lại lệnh recv() để gom đủ số byte yêu cầu, xử lý vấn đề phân mảnh gói tin TCP (partial recv).
 * @param socketFd Descriptor của socket kết nối.
 * @param data Vùng nhớ đệm nhận dữ liệu.
 * @param length Số byte cần nhận đủ.
 * @return 0 nếu nhận đủ, -1 nếu gặp lỗi hoặc kết nối bị đóng sớm (EOF).
 */
int recvAll(int socketFd, void *data, size_t length);

/**
 * @brief Đọc một dòng văn bản kết thúc bằng ký tự '\n' từ socket.
 * Đọc từng byte một để tránh nuốt mất phần payload nhị phân theo ngay sau dòng header.
 * Tự động loại bỏ ký tự '\r' nếu có (hỗ trợ cả chuẩn kết thúc dòng CRLF lẫn LF).
 * @param socketFd Descriptor của socket.
 * @param lineOut Bộ đệm nhận dòng ký tự (kèm ký tự kết thúc '\0').
 * @param bufferSize Dung lượng tối đa của bộ đệm lineOut.
 * @return Số ký tự đọc được (>= 0), hoặc -1 nếu lỗi, tràn bộ đệm hoặc socket bị đóng.
 */
ssize_t recvLine(int socketFd, char *lineOut, size_t bufferSize);

/**
 * @brief Gửi một chuỗi văn bản kèm theo ký tự xuống dòng '\n' qua socket.
 * @param socketFd Descriptor của socket.
 * @param text Chuỗi văn bản cần gửi (kết thúc bằng '\0').
 * @return 0 nếu thành công, -1 nếu gặp lỗi.
 */
int sendLine(int socketFd, const char *text);

#endif
