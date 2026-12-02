/*
 * HW1 - Chương trình quản lý tài khoản người dùng
 * Sinh viên : Nguyen Thanh Bach
 * MSSV      : 20235660
 * Môn học   : IT4062 / IT4062E
 */

#ifndef USER_MANAGER_H
#define USER_MANAGER_H

#include <stddef.h>

#define USERNAME_MAX          64
#define PASSWORD_MAX          64
#define LINE_MAX              256
#define MAX_FAILED_ATTEMPTS   3
#define SCORE_THRESHOLD       5.0
#define DEFAULT_DATA_FILE     "user.txt"

/*
 * Trạng thái tài khoản được lưu trong file user.txt:
 *   0 - tài khoản đang hoạt động (active)
 *   1 - tài khoản đang bị khóa (blocked)
 */
typedef enum {
    ACCOUNT_ACTIVE  = 0,
    ACCOUNT_BLOCKED = 1
} AccountStatus;

/*
 * Mã kết quả khi đăng ký tài khoản mới.
 */
typedef enum {
    REG_SUCCESS   = 0,  /* Đăng ký thành công và đã ghi file */
    REG_EXISTS    = 1,  /* Username đã tồn tại */
    REG_INVALID   = 2,  /* Tham số không hợp lệ */
    REG_NO_MEMORY = 3,  /* Không cấp phát được bộ nhớ */
    REG_IO_ERROR  = 4   /* Lỗi ghi file */
} RegisterResult;

/*
 * Mã kết quả khi xác thực đăng nhập.
 */
typedef enum {
    AUTH_SUCCESS         = 0,  /* Đăng nhập thành công */
    AUTH_NOT_FOUND       = 1,  /* Không tìm thấy tài khoản */
    AUTH_BLOCKED         = 2,  /* Tài khoản đã bị khóa từ trước */
    AUTH_WRONG_PASSWORD  = 3,  /* Sai mật khẩu (chưa đủ số lần để khóa) */
    AUTH_NOW_BLOCKED     = 4,  /* Sai mật khẩu lần thứ 3, tài khoản vừa bị khóa */
    AUTH_INVALID         = 5   /* Tham số không hợp lệ */
} AuthResult;

/*
 * Một nút trong danh sách liên kết đơn, lưu thông tin một tài khoản.
 * failed_attempts chỉ tồn tại trong bộ nhớ (không ghi ra file).
 */
typedef struct Account {
    char username[USERNAME_MAX];
    char password[PASSWORD_MAX];
    AccountStatus status;
    double score;
    int failed_attempts;
    struct Account *next;
} Account;

/*
 * Danh sách liên kết đơn có con trỏ tail để thêm cuối O(1),
 * giữ nguyên thứ tự đọc từ file.
 */
typedef struct {
    Account *head;
    Account *tail;
    int count;
} AccountList;

/*
 * Chức năng: Cắt khoảng trắng đầu/cuối chuỗi (trim tại chỗ).
 * Đầu vào:
 *   - s (char*): chuỗi cần cắt; có thể là NULL.
 * Đầu ra:
 *   - char*: con trỏ tới chuỗi đã trim, hoặc NULL nếu s == NULL.
 */
char *str_trim(char *s);

/*
 * Chức năng: Khởi tạo danh sách liên kết rỗng.
 * Đầu vào:
 *   - list (AccountList*): con trỏ tới danh sách cần khởi tạo.
 * Đầu ra:
 *   - void: không trả về giá trị; list->head/tail = NULL, count = 0.
 */
void account_list_init(AccountList *list);

/*
 * Chức năng: Giải phóng toàn bộ nút đã cấp phát trong danh sách.
 * Đầu vào:
 *   - list (AccountList*): con trỏ tới danh sách cần giải phóng.
 * Đầu ra:
 *   - void: không trả về giá trị; danh sách trở thành rỗng.
 */
void account_list_free(AccountList *list);

/*
 * Chức năng: Đọc file văn bản và nạp tài khoản vào danh sách liên kết.
 *            Định dạng mỗi dòng: username:password:status:score
 * Đầu vào:
 *   - list (AccountList*): danh sách đích (nên đang rỗng).
 *   - path (const char*): đường dẫn file dữ liệu (ví dụ: "user.txt").
 * Đầu ra:
 *   - int: số tài khoản đọc thành công (>= 0);
 *          -1 nếu không mở được file; -2 nếu tham số không hợp lệ.
 */
int account_list_load(AccountList *list, const char *path);

/*
 * Chức năng: Ghi đè toàn bộ danh sách ra file (fopen mode "w").
 *            Dùng khi cập nhật tài khoản đã có (ví dụ khóa tài khoản).
 * Đầu vào:
 *   - list (const AccountList*): danh sách nguồn.
 *   - path (const char*): đường dẫn file cần ghi.
 * Đầu ra:
 *   - int: 0 nếu ghi thành công; -1 nếu lỗi mở/ghi file; -2 nếu tham số sai.
 */
int account_list_save(const AccountList *list, const char *path);

/*
 * Chức năng: Tìm tài khoản theo tên (phân biệt hoa/thường: "Hust" khác "hust").
 * Đầu vào:
 *   - list (const AccountList*): danh sách cần tìm.
 *   - username (const char*): tên tài khoản cần tìm.
 * Đầu ra:
 *   - Account*: con trỏ tới nút tìm thấy, hoặc NULL nếu không có.
 */
Account *account_list_find(const AccountList *list, const char *username);

/*
 * Chức năng: Đăng ký tài khoản mới (trạng thái mặc định là active)
 *            và ghi thêm một dòng vào file (fopen mode "a").
 * Đầu vào:
 *   - list (AccountList*): danh sách tài khoản.
 *   - username (const char*): tên tài khoản mới.
 *   - password (const char*): mật khẩu tài khoản mới.
 *   - score (double): điểm số tài khoản mới.
 *   - path (const char*): đường dẫn file để ghi thêm dữ liệu.
 * Đầu ra:
 *   - RegisterResult: REG_SUCCESS, REG_EXISTS, REG_INVALID,
 *                     REG_NO_MEMORY hoặc REG_IO_ERROR.
 */
RegisterResult account_register(AccountList *list,
                                const char *username,
                                const char *password,
                                double score,
                                const char *path);

/*
 * Chức năng: Xác thực đăng nhập. Nếu sai mật khẩu liên tiếp
 *            MAX_FAILED_ATTEMPTS lần thì khóa tài khoản và ghi đè file (mode "w").
 * Đầu vào:
 *   - list (AccountList*): danh sách tài khoản.
 *   - username (const char*): tên tài khoản người dùng nhập.
 *   - password (const char*): mật khẩu người dùng nhập.
 *   - path (const char*): đường dẫn file để cập nhật khi bị khóa.
 * Đầu ra:
 *   - AuthResult: AUTH_SUCCESS, AUTH_NOT_FOUND, AUTH_BLOCKED,
 *                 AUTH_WRONG_PASSWORD, AUTH_NOW_BLOCKED hoặc AUTH_INVALID.
 */
AuthResult account_authenticate(AccountList *list,
                                const char *username,
                                const char *password,
                                const char *path);

/*
 * Chức năng: Xuất mảng con trỏ tới các nút, phục vụ sắp xếp và tìm kiếm nhị phân.
 *            Người gọi phải free() mảng (không free các nút).
 * Đầu vào:
 *   - list (const AccountList*): danh sách nguồn.
 *   - out_array (Account***): địa chỉ nhận mảng được cấp phát động.
 *   - out_count (int*): địa chỉ nhận số phần tử.
 * Đầu ra:
 *   - int: 0 nếu thành công; -1 nếu lỗi cấp phát bộ nhớ hoặc tham số không hợp lệ.
 */
int account_list_to_array(const AccountList *list,
                          Account ***out_array,
                          int *out_count);

/*
 * Chức năng: Sắp xếp nổi bọt (bubble sort) mảng tài khoản theo điểm giảm dần.
 * Đầu vào:
 *   - array (Account**): mảng con trỏ tài khoản cần sắp xếp.
 *   - count (int): số phần tử trong mảng.
 * Đầu ra:
 *   - void: không trả về giá trị; mảng được sắp xếp tại chỗ (in-place).
 */
void account_bubble_sort_desc(Account **array, int count);

/*
 * Chức năng: Tìm kiếm nhị phân trên mảng đã sắp xếp GIẢM dần,
 *            trả về chỉ số cuối cùng có score > threshold.
 * Đầu vào:
 *   - array (Account**): mảng đã sắp xếp giảm dần theo điểm.
 *   - count (int): số phần tử trong mảng.
 *   - threshold (double): ngưỡng điểm (đề bài dùng 5.0).
 * Đầu ra:
 *   - int: chỉ số cuối cùng thỏa mãn, hoặc -1 nếu không có phần tử nào.
 */
int account_bsearch_last_gt(Account **array, int count, double threshold);

/*
 * Chức năng: Đưa điểm số thành chuỗi (in số nguyên nếu không có phần thập phân).
 * Đầu vào:
 *   - score (double): điểm số cần định dạng.
 *   - buf (char*): bộ đệm đích.
 *   - buf_size (size_t): kích thước bộ đệm.
 * Đầu ra:
 *   - char*: chính buf (luôn kết thúc bằng '\0' nếu buf_size > 0).
 */
char *format_score(double score, char *buf, size_t buf_size);

#endif /* USER_MANAGER_H */
