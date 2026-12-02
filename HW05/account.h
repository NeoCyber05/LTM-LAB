/**
 * @file account.h
 * @brief Định nghĩa cấu trúc dữ liệu và các hàm quản lý tài khoản người dùng.
 *
 * File cung cấp các cấu trúc, hằng số trạng thái và nguyên mẫu hàm dùng để tải,
 * lưu trữ và tra cứu thông tin tài khoản phục vụ quá trình xác thực mạng UDP.
 */

#ifndef ACCOUNT_H
#define ACCOUNT_H

/* Số lượng tài khoản tối đa lưu trong bộ nhớ */
#define MAX_ACCOUNTS        1000

/* Độ dài tối đa cho mỗi trường (username, password) */
#define MAX_FIELD_LENGTH    128
#define MAX_FIELD_LEN       MAX_FIELD_LENGTH  /* Hằng số tương thích */

/* Số lần nhập sai mật khẩu tối đa liên tiếp trước khi tài khoản bị khóa */
#define MAX_WRONG_ATTEMPTS  3
#define MAX_WRONG           MAX_WRONG_ATTEMPTS  /* Hằng số tương thích */

/* Định nghĩa trạng thái hoạt động của tài khoản */
#define STATUS_ACTIVE       1   /* Tài khoản đang hoạt động bình thường */
#define STATUS_BLOCKED      0   /* Tài khoản bị khóa hoặc chưa kích hoạt */

/**
 * @struct Account
 * @brief Cấu trúc biểu diễn thông tin một tài khoản người dùng.
 */
typedef struct {
    char username[MAX_FIELD_LENGTH];    /* Tên đăng nhập của người dùng */
    char password[MAX_FIELD_LENGTH];    /* Mật khẩu của tài khoản */
    int  status;                        /* Trạng thái: STATUS_ACTIVE hoặc STATUS_BLOCKED */
    int  wrongCount;                    /* Số lần nhập sai mật khẩu liên tiếp */
} Account;

/**
 * @brief Đọc danh sách tài khoản từ tệp tin cơ sở dữ liệu vào bộ nhớ.
 *
 * Phân tích tệp tin văn bản định dạng: "<username> <password> <status>".
 * Khởi tạo số lần nhập sai (wrongCount) của mỗi tài khoản về 0.
 *
 * @param[in] fileName Đường dẫn tới tệp tin cơ sở dữ liệu (vd: "account.txt").
 * @return Số lượng tài khoản tải thành công, hoặc -1 nếu không thể mở tệp.
 */
int loadAccounts(const char *fileName);

/**
 * @brief Ghi đè toàn bộ danh sách tài khoản hiện tại vào tệp tin.
 *
 * Đồng bộ các thay đổi về trạng thái tài khoản (ví dụ bị khóa khi sai 3 lần) xuống tệp.
 *
 * @param[in] fileName Đường dẫn tới tệp tin cần ghi.
 * @return 0 nếu ghi tệp thành công, hoặc -1 nếu xảy ra lỗi mở tệp.
 */
int saveAccounts(const char *fileName);

/**
 * @brief Tra cứu thông tin tài khoản trong bộ nhớ theo tên đăng nhập.
 *
 * @param[in] username Tên đăng nhập cần tìm.
 * @return Con trỏ tới cấu trúc Account tương ứng, hoặc NULL nếu không tìm thấy.
 */
Account *findAccount(const char *username);

/* Macro tương thích ngược với mã nguồn cũ */
#define load_accounts loadAccounts
#define save_accounts saveAccounts
#define find_account  findAccount

#endif /* ACCOUNT_H */
