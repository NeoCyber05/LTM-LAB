/*
 * HW1 - Chương trình quản lý tài khoản người dùng
 * Sinh viên : Nguyen Thanh Bach
 * MSSV      : 20235660
 * Môn học   : IT4062 / IT4062E
 */

#include "user_manager.h"

#include <ctype.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>

/* ========================= Tiện ích chuỗi ========================= */

/*
 * Chức năng: Cắt khoảng trắng đầu/cuối chuỗi (trim tại chỗ).
 * Đầu vào:
 *   - s (char*): chuỗi cần cắt; có thể là NULL.
 * Đầu ra:
 *   - char*: con trỏ tới chuỗi đã trim, hoặc NULL nếu s == NULL.
 */
char *str_trim(char *s)
{
    char *start;
    char *end;
    size_t len;

    if (s == NULL) {
        return NULL;
    }

    start = s;
    while (*start != '\0' && isspace((unsigned char)*start)) {
        start++;
    }
    if (*start == '\0') {
        s[0] = '\0';
        return s;
    }

    end = start + strlen(start);
    while (end > start && isspace((unsigned char)*(end - 1))) {
        end--;
    }
    *end = '\0';

    len = (size_t)(end - start);
    if (start != s) {
        memmove(s, start, len + 1);
    }
    return s;
}

/*
 * Chức năng: Đưa điểm số thành chuỗi (in số nguyên nếu không có phần thập phân).
 * Đầu vào:
 *   - score (double): điểm số cần định dạng.
 *   - buf (char*): bộ đệm đích.
 *   - buf_size (size_t): kích thước bộ đệm.
 * Đầu ra:
 *   - char*: chính buf (luôn kết thúc bằng '\0' nếu buf_size > 0).
 */
char *format_score(double score, char *buf, size_t buf_size)
{
    if (buf == NULL || buf_size == 0) {
        return buf;
    }
    if (score == (long)score) {
        snprintf(buf, buf_size, "%ld", (long)score);
    } else {
        snprintf(buf, buf_size, "%.2f", score);
    }
    return buf;
}

/*
 * Chức năng: Sao chép chuỗi có giới hạn, luôn kết thúc bằng '\0'.
 * Đầu vào:
 *   - dst (char*): bộ đệm đích.
 *   - src (const char*): chuỗi nguồn.
 *   - size (size_t): kích thước dst.
 * Đầu ra:
 *   - void: không trả về giá trị.
 */
static void copy_field(char *dst, const char *src, size_t size)
{
    strncpy(dst, src, size - 1);
    dst[size - 1] = '\0';
}

/* ========================= Danh sách liên kết ========================= */

/*
 * Chức năng: Khởi tạo danh sách liên kết rỗng.
 * Đầu vào:
 *   - list (AccountList*): con trỏ tới danh sách cần khởi tạo.
 * Đầu ra:
 *   - void: không trả về giá trị; list->head/tail = NULL, count = 0.
 */
void account_list_init(AccountList *list)
{
    if (list == NULL) {
        return;
    }
    list->head = NULL;
    list->tail = NULL;
    list->count = 0;
}

/*
 * Chức năng: Giải phóng toàn bộ nút đã cấp phát trong danh sách.
 * Đầu vào:
 *   - list (AccountList*): con trỏ tới danh sách cần giải phóng.
 * Đầu ra:
 *   - void: không trả về giá trị; danh sách trở thành rỗng.
 */
void account_list_free(AccountList *list)
{
    Account *curr;
    Account *next;

    if (list == NULL) {
        return;
    }

    curr = list->head;
    while (curr != NULL) {
        next = curr->next;
        free(curr);
        curr = next;
    }
    account_list_init(list);
}

/*
 * Chức năng: Cấp phát và khởi tạo một nút tài khoản mới.
 * Đầu vào:
 *   - username (const char*): tên tài khoản.
 *   - password (const char*): mật khẩu.
 *   - status (AccountStatus): trạng thái (active/blocked).
 *   - score (double): điểm số.
 * Đầu ra:
 *   - Account*: con trỏ nút mới, hoặc NULL nếu tham số sai / hết bộ nhớ.
 */
static Account *account_create(const char *username,
                               const char *password,
                               AccountStatus status,
                               double score)
{
    Account *node;

    if (username == NULL || password == NULL || username[0] == '\0') {
        return NULL;
    }

    node = (Account *)calloc(1, sizeof(Account));
    if (node == NULL) {
        return NULL;
    }

    copy_field(node->username, username, USERNAME_MAX);
    copy_field(node->password, password, PASSWORD_MAX);
    node->status = status;
    node->score = score;
    return node;
}

/*
 * Chức năng: Thêm nút vào cuối danh sách (O(1) nhờ con trỏ tail).
 * Đầu vào:
 *   - list (AccountList*): danh sách đích.
 *   - node (Account*): nút đã được cấp phát, chưa gắn vào danh sách.
 * Đầu ra:
 *   - void: không trả về giá trị; list->count tăng thêm 1.
 */
static void account_list_append(AccountList *list, Account *node)
{
    if (list == NULL || node == NULL) {
        return;
    }

    if (list->head == NULL) {
        list->head = node;
    } else {
        list->tail->next = node;
    }
    list->tail = node;
    list->count++;
}

/*
 * Chức năng: Tìm tài khoản theo tên (phân biệt hoa/thường: "Hust" khác "hust").
 * Đầu vào:
 *   - list (const AccountList*): danh sách cần tìm.
 *   - username (const char*): tên tài khoản cần tìm.
 * Đầu ra:
 *   - Account*: con trỏ tới nút tìm thấy, hoặc NULL nếu không có.
 */
Account *account_list_find(const AccountList *list, const char *username)
{
    Account *curr;

    if (list == NULL || username == NULL) {
        return NULL;
    }

    for (curr = list->head; curr != NULL; curr = curr->next) {
        if (strcmp(curr->username, username) == 0) {
            return curr;
        }
    }
    return NULL;
}

/* ========================= File I/O ========================= */

/*
 * Chức năng: Xóa ký tự xuống dòng '\n' / '\r' ở cuối chuỗi.
 * Đầu vào:
 *   - line (char*): một dòng đọc từ file.
 * Đầu ra:
 *   - void: không trả về giá trị; chuỗi được cắt tại chỗ.
 */
static void strip_newline(char *line)
{
    size_t len;

    if (line == NULL) {
        return;
    }
    len = strlen(line);
    while (len > 0 && (line[len - 1] == '\n' || line[len - 1] == '\r')) {
        line[--len] = '\0';
    }
}

/*
 * Chức năng: Bỏ phần còn lại của dòng khi fgets không đọc hết (tránh cắt lệch trường).
 * Đầu vào:
 *   - fp (FILE*): file đang đọc.
 * Đầu ra:
 *   - void: không trả về giá trị.
 */
static void discard_rest_of_file_line(FILE *fp)
{
    int c;

    if (fp == NULL) {
        return;
    }
    while ((c = fgetc(fp)) != '\n' && c != EOF) {
    }
}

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
int account_list_load(AccountList *list, const char *path)
{
    FILE *fp;
    char line[LINE_MAX];
    int loaded = 0;

    if (list == NULL || path == NULL) {
        return -2;
    }

    fp = fopen(path, "r");
    if (fp == NULL) {
        return -1;
    }

    while (fgets(line, sizeof(line), fp) != NULL) {
        char username[USERNAME_MAX];
        char password[PASSWORD_MAX];
        int status_val = 0;
        double score = 0.0;
        size_t n = strlen(line);
        Account *node;

        if (n == sizeof(line) - 1 && line[n - 1] != '\n' && line[n - 1] != '\r') {
            discard_rest_of_file_line(fp);
            continue;
        }

        strip_newline(line);
        if (line[0] == '\0') {
            continue;
        }

        /* %63 tương ứng USERNAME_MAX/PASSWORD_MAX = 64 (trừ ký tự '\0'). */
        if (sscanf(line, "%63[^:]:%63[^:]:%d:%lf",
                   username, password, &status_val, &score) != 4) {
            continue;
        }

        node = account_create(username, password,
                              (status_val == ACCOUNT_BLOCKED)
                                  ? ACCOUNT_BLOCKED
                                  : ACCOUNT_ACTIVE,
                              score);
        if (node == NULL) {
            fclose(fp);
            return loaded;
        }
        account_list_append(list, node);
        loaded++;
    }

    fclose(fp);
    return loaded;
}

/*
 * Chức năng: Ghi một dòng tài khoản theo định dạng username:password:status:score.
 * Đầu vào:
 *   - fp (FILE*): file đang mở để ghi.
 *   - acc (const Account*): tài khoản cần ghi.
 * Đầu ra:
 *   - int: 0 nếu ghi thành công; -1 nếu lỗi.
 */
static int write_account_line(FILE *fp, const Account *acc)
{
    char score_buf[32];

    if (fp == NULL || acc == NULL) {
        return -1;
    }
    format_score(acc->score, score_buf, sizeof(score_buf));
    if (fprintf(fp, "%s:%s:%d:%s\n",
                acc->username, acc->password,
                (int)acc->status, score_buf) < 0) {
        return -1;
    }
    return 0;
}

/*
 * Chức năng: Ghi thêm một tài khoản mới vào cuối file (fopen mode "a").
 *            Không đụng các dòng cũ. Nếu file chưa kết thúc bằng '\n' thì bổ sung.
 * Đầu vào:
 *   - node (const Account*): tài khoản vừa tạo.
 *   - path (const char*): đường dẫn file dữ liệu.
 * Đầu ra:
 *   - int: 0 nếu ghi thành công; -1 nếu lỗi mở/ghi file.
 */
static int account_append_to_file(const Account *node, const char *path)
{
    FILE *fp;
    int need_newline = 0;

    if (node == NULL || path == NULL) {
        return -1;
    }

    /* Đọc byte cuối (nếu file đã có) để khỏi dính dòng khi thiếu '\n'. */
    fp = fopen(path, "rb");
    if (fp != NULL) {
        if (fseek(fp, 0, SEEK_END) == 0) {
            long size = ftell(fp);
            if (size > 0 && fseek(fp, -1L, SEEK_END) == 0) {
                int last = fgetc(fp);
                if (last != '\n' && last != EOF) {
                    need_newline = 1;
                }
            }
        }
        fclose(fp);
    }

    fp = fopen(path, "a");
    if (fp == NULL) {
        return -1;
    }
    if (need_newline && fputc('\n', fp) == EOF) {
        fclose(fp);
        return -1;
    }
    if (write_account_line(fp, node) != 0) {
        fclose(fp);
        return -1;
    }
    if (fclose(fp) != 0) {
        return -1;
    }
    return 0;
}

/*
 * Chức năng: Ghi đè toàn bộ danh sách ra file (fopen mode "w").
 *            Dùng khi cập nhật tài khoản đã có (ví dụ khóa tài khoản).
 * Đầu vào:
 *   - list (const AccountList*): danh sách nguồn.
 *   - path (const char*): đường dẫn file cần ghi.
 * Đầu ra:
 *   - int: 0 nếu ghi thành công; -1 nếu lỗi mở/ghi file; -2 nếu tham số sai.
 */
int account_list_save(const AccountList *list, const char *path)
{
    FILE *fp;
    const Account *curr;

    if (list == NULL || path == NULL) {
        return -2;
    }

    fp = fopen(path, "w");
    if (fp == NULL) {
        return -1;
    }

    for (curr = list->head; curr != NULL; curr = curr->next) {
        if (write_account_line(fp, curr) != 0) {
            fclose(fp);
            return -1;
        }
    }

    if (fclose(fp) != 0) {
        return -1;
    }
    return 0;
}

/* ========================= Nghiệp vụ ========================= */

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
                                const char *path)
{
    Account *node;

    if (list == NULL || username == NULL || password == NULL ||
        path == NULL || username[0] == '\0') {
        return REG_INVALID;
    }
    if (account_list_find(list, username) != NULL) {
        return REG_EXISTS;
    }

    node = account_create(username, password, ACCOUNT_ACTIVE, score);
    if (node == NULL) {
        return REG_NO_MEMORY;
    }

    /* Ghi file trước, rồi mới gắn vào list để tránh lệch bộ nhớ / file. */
    if (account_append_to_file(node, path) != 0) {
        free(node);
        return REG_IO_ERROR;
    }
    account_list_append(list, node);
    return REG_SUCCESS;
}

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
                                const char *path)
{
    Account *user;

    if (list == NULL || username == NULL || password == NULL || path == NULL) {
        return AUTH_INVALID;
    }

    user = account_list_find(list, username);
    if (user == NULL) {
        return AUTH_NOT_FOUND;
    }
    if (user->status == ACCOUNT_BLOCKED) {
        return AUTH_BLOCKED;
    }

    /* Mật khẩu phân biệt hoa/thường. */
    if (strcmp(user->password, password) == 0) {
        user->failed_attempts = 0;
        return AUTH_SUCCESS;
    }

    user->failed_attempts++;
    if (user->failed_attempts >= MAX_FAILED_ATTEMPTS) {
        user->status = ACCOUNT_BLOCKED;
        user->failed_attempts = 0;
        account_list_save(list, path);
        return AUTH_NOW_BLOCKED;
    }
    return AUTH_WRONG_PASSWORD;
}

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
                          int *out_count)
{
    Account **array;
    Account *curr;
    int i;

    if (list == NULL || out_array == NULL || out_count == NULL) {
        return -1;
    }

    *out_array = NULL;
    *out_count = 0;
    if (list->count <= 0) {
        return 0;
    }

    array = (Account **)malloc(sizeof(Account *) * (size_t)list->count);
    if (array == NULL) {
        return -1;
    }

    i = 0;
    for (curr = list->head; curr != NULL && i < list->count; curr = curr->next) {
        array[i++] = curr;
    }

    *out_array = array;
    *out_count = i;
    return 0;
}

/*
 * Chức năng: Sắp xếp nổi bọt (bubble sort) mảng tài khoản theo điểm giảm dần.
 * Đầu vào:
 *   - array (Account**): mảng con trỏ tài khoản cần sắp xếp.
 *   - count (int): số phần tử trong mảng.
 * Đầu ra:
 *   - void: không trả về giá trị; mảng được sắp xếp tại chỗ (in-place).
 */
void account_bubble_sort_desc(Account **array, int count)
{
    int i;
    int j;

    if (array == NULL || count <= 1) {
        return;
    }

    for (i = 0; i < count - 1; i++) {
        int swapped = 0;
        for (j = 0; j < count - i - 1; j++) {
            if (array[j]->score < array[j + 1]->score) {
                Account *tmp = array[j];
                array[j] = array[j + 1];
                array[j + 1] = tmp;
                swapped = 1;
            }
        }
        if (!swapped) {
            break;
        }
    }
}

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
int account_bsearch_last_gt(Account **array, int count, double threshold)
{
    int low;
    int high;
    int last = -1;

    if (array == NULL || count <= 0) {
        return -1;
    }

    low = 0;
    high = count - 1;
    while (low <= high) {
        int mid = low + (high - low) / 2;
        if (array[mid]->score > threshold) {
            last = mid;
            low = mid + 1;   /* Mảng giảm dần: tìm tiếp bên phải. */
        } else {
            high = mid - 1;
        }
    }
    return last;
}
