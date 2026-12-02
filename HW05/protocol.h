/**
 * @file protocol.h
 * @brief Định nghĩa các thông điệp giao thức và hàm tiện ích phân tích chuỗi, cổng mạng.
 */

#ifndef PROTOCOL_H
#define PROTOCOL_H

/* Kích thước bộ đệm truyền nhận mạng */
#define BUFFER_SIZE       2048
#define BUFF_SIZE         BUFFER_SIZE  /* Hằng số tương thích */

/* Các chuỗi thông điệp phản hồi từ Server gửi tới Client */
#define MSG_INSERT_PASS   "Insert password"
#define MSG_OK            "OK"
#define MSG_NOT_OK        "Not OK"
#define MSG_BLOCKED       "Account is blocked"
#define MSG_NOT_READY     "Account not ready"
#define MSG_ERROR         "Error"
#define MSG_GOODBYE       "Goodbye"

/* Lệnh yêu cầu đăng xuất từ Client gửi tới Server */
#define CMD_BYE           "bye"

/**
 * @brief Phân tích và kiểm tra tính hợp lệ của chuỗi cổng mạng.
 *
 * Hàm chuyển đổi chuỗi thành số nguyên và kiểm tra nằm trong dải cổng hợp lệ [1, 65535].
 *
 * @param[in] portString Chuỗi chứa số hiệu cổng.
 * @return Số hiệu cổng hợp lệ (1..65535), hoặc -1 nếu cổng không hợp lệ.
 */
int parsePort(const char *portString);

/**
 * @brief Kiểm tra chuỗi chỉ chứa các ký tự chữ và số (alphanumeric [a-zA-Z0-9]).
 *
 * Theo quy định đề bài, sau khi đăng nhập thành công chỉ cho phép mã hóa chuỗi
 * chữ/số, từ chối chuỗi có khoảng trắng hoặc ký tự đặc biệt.
 *
 * @param[in] inputString Chuỗi ký tự cần kiểm tra.
 * @return 1 nếu chuỗi không rỗng và chỉ gồm chữ và số; 0 nếu ngược lại.
 */
int isAlnumString(const char *inputString);

/**
 * @brief Loại bỏ ký tự xuống dòng ('\n' hoặc '\r') ở cuối chuỗi ký tự.
 *
 * Thường dùng để làm sạch chuỗi thu được từ fgets() hoặc nhận qua socket.
 *
 * @param[in,out] targetString Chuỗi cần cắt tỉa ký tự xuống dòng.
 */
void trimNewline(char *targetString);

/* Macro tương thích ngược với mã nguồn cũ */
#define parse_port      parsePort
#define is_alnum_string isAlnumString
#define trim_newline    trimNewline

#endif /* PROTOCOL_H */
