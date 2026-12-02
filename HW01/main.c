/*
 * HW1 - Chương trình quản lý tài khoản người dùng
 * Sinh viên : Nguyen Thanh Bach
 * MSSV      : 20235660
 * Môn học   : IT4062 / IT4062E
 */

#include "user_manager.h"

#include <stdio.h>
#include <stdlib.h>
#include <string.h>

/*
 * Chức năng: In menu chính đúng mẫu đề bài ra màn hình.
 * Đầu vào:
 *   - không có.
 * Đầu ra:
 *   - void: không trả về giá trị (chỉ in ra stdout).
 */
static void print_menu(void)
{
    printf("USER MANAGEMENT PROGRAM\n"
           "-----------------------------------\n"
           "1. Register\n"
           "2. Sign in\n"
           "3. Search\n"
           "4. Sort\n"
           "Your choice (1-4, other to quit): ");
    fflush(stdout);
}

/*
 * Chức năng: Đọc một dòng từ bàn phím, xóa ký tự xuống dòng rồi trim.
 *            Nếu dòng dài hơn buffer thì bỏ phần còn lại của dòng.
 * Đầu vào:
 *   - prompt (const char*): câu nhắc hiển thị; NULL nếu không in prompt.
 *   - buffer (char*): bộ đệm lưu chuỗi nhập.
 *   - size (size_t): kích thước bộ đệm.
 * Đầu ra:
 *   - int: 1 nếu đọc được dòng; 0 nếu gặp EOF hoặc tham số không hợp lệ.
 */
static int read_line(const char *prompt, char *buffer, size_t size)
{
    size_t len;
    int got_newline = 0;

    if (prompt != NULL) {
        printf("%s", prompt);
        fflush(stdout);
    }
    if (buffer == NULL || size == 0) {
        return 0;
    }
    if (fgets(buffer, (int)size, stdin) == NULL) {
        buffer[0] = '\0';
        return 0;
    }

    len = strlen(buffer);
    while (len > 0 && (buffer[len - 1] == '\n' || buffer[len - 1] == '\r')) {
        got_newline = 1;
        buffer[--len] = '\0';
    }
    if (!got_newline && !feof(stdin)) {
        int c;
        while ((c = getchar()) != '\n' && c != EOF) {
        }
    }

    str_trim(buffer);
    return 1;
}

/*
 * Chức năng: Xử lý chức năng 1 - Đăng ký tài khoản mới.
 *            Kiểm tra trùng username ngay sau khi nhập tên.
 * Đầu vào:
 *   - list (AccountList*): danh sách tài khoản.
 *   - data_file (const char*): đường dẫn file dữ liệu để ghi.
 * Đầu ra:
 *   - void: không trả về giá trị; in thông báo kết quả ra màn hình.
 */
static void handle_register(AccountList *list, const char *data_file)
{
    char username[USERNAME_MAX];
    char password[PASSWORD_MAX];
    char score_str[64];
    double score = 0.0;
    RegisterResult result;

    if (!read_line("Username: ", username, sizeof(username))) {
        return;
    }
    if (username[0] == '\0') {
        printf("Username cannot be empty\n");
        return;
    }
    if (account_list_find(list, username) != NULL) {
        printf("Account existed\n");
        return;
    }

    if (!read_line("Password: ", password, sizeof(password)) ||
        !read_line("Score: ", score_str, sizeof(score_str))) {
        return;
    }
    if (score_str[0] != '\0') {
        score = atof(score_str);
    }

    result = account_register(list, username, password, score, data_file);
    if (result == REG_SUCCESS) {
        printf("Successful registration\n");
    } else if (result == REG_EXISTS) {
        printf("Account existed\n");
    } else if (result == REG_IO_ERROR) {
        printf("Error: cannot write file %s\n", data_file);
    } else {
        printf("Error: cannot register account\n");
    }
}

/*
 * Chức năng: Xử lý chức năng 2 - Đăng nhập.
 *            Không hỏi mật khẩu nếu tài khoản không tồn tại hoặc đã bị khóa.
 * Đầu vào:
 *   - list (AccountList*): danh sách tài khoản.
 *   - signed_in (int*): cờ phiên; gán 1 khi đăng nhập thành công.
 *   - data_file (const char*): đường dẫn file để ghi khi khóa tài khoản.
 * Đầu ra:
 *   - void: không trả về giá trị; in thông báo đăng nhập ra màn hình.
 */
static void handle_sign_in(AccountList *list, int *signed_in, const char *data_file)
{
    char username[USERNAME_MAX];
    char password[PASSWORD_MAX];
    Account *user;
    AuthResult result;

    if (!read_line("Username: ", username, sizeof(username))) {
        return;
    }
    if (username[0] == '\0') {
        printf("Cannot find account\n");
        return;
    }

    user = account_list_find(list, username);
    if (user == NULL) {
        printf("Cannot find account\n");
        return;
    }
    if (user->status == ACCOUNT_BLOCKED) {
        printf("Account is blocked\n");
        return;
    }

    if (!read_line("Password: ", password, sizeof(password))) {
        return;
    }

    result = account_authenticate(list, username, password, data_file);
    if (result == AUTH_SUCCESS) {
        printf("Hello %s\n", username);
        *signed_in = 1;
    } else if (result == AUTH_WRONG_PASSWORD) {
        printf("Password is incorrect\n");
    } else if (result == AUTH_NOW_BLOCKED) {
        printf("Password is incorrect. Account is blocked\n");
    } else if (result == AUTH_NOT_FOUND) {
        printf("Cannot find account\n");
    } else if (result == AUTH_BLOCKED) {
        printf("Account is blocked\n");
    } else {
        printf("Error: authentication failed\n");
    }
}

/*
 * Chức năng: Xử lý chức năng 3 - Tìm trạng thái một tài khoản.
 *            Yêu cầu người dùng đã đăng nhập trước.
 * Đầu vào:
 *   - list (const AccountList*): danh sách tài khoản.
 *   - signed_in (int): 1 nếu đã Sign in thành công trong phiên này.
 * Đầu ra:
 *   - void: không trả về giá trị; in trạng thái active/blocked hoặc lỗi.
 */
static void handle_search(const AccountList *list, int signed_in)
{
    char username[USERNAME_MAX];
    Account *found;

    if (!signed_in) {
        printf("Please sign in first\n");
        return;
    }

    if (!read_line("Username: ", username, sizeof(username))) {
        return;
    }

    found = account_list_find(list, username);
    if (found == NULL) {
        printf("Cannot find account\n");
        return;
    }

    printf("%s: Account is %s\n",
           found->username,
           (found->status == ACCOUNT_ACTIVE) ? "active" : "blocked");
}

/*
 * Chức năng: Xử lý chức năng 4 - Sắp xếp nổi bọt giảm dần theo điểm,
 *            sau đó tìm kiếm nhị phân các tài khoản có score > 5.
 * Đầu vào:
 *   - list (const AccountList*): danh sách tài khoản.
 * Đầu ra:
 *   - void: không trả về giá trị; in danh sách đã sắp xếp và kết quả tìm kiếm.
 */
static void handle_sort_and_search(const AccountList *list)
{
    Account **array = NULL;
    int count = 0;
    int last_idx;
    int i;
    char score_buf[32];

    if (account_list_to_array(list, &array, &count) != 0 || count == 0) {
        printf("List is empty\n");
        return;
    }

    account_bubble_sort_desc(array, count);

    printf("Sắp xếp:\n");
    for (i = 0; i < count; i++) {
        format_score(array[i]->score, score_buf, sizeof(score_buf));
        printf("%s:%s\n", array[i]->username, score_buf);
    }

    last_idx = account_bsearch_last_gt(array, count, SCORE_THRESHOLD);
    printf("\nTìm kiếm:\n");
    if (last_idx >= 0) {
        /* Mảng đang giảm dần: in ngược để ra thứ tự điểm tăng dần. */
        for (i = last_idx; i >= 0; i--) {
            format_score(array[i]->score, score_buf, sizeof(score_buf));
            printf("%-10s%s\n", array[i]->username, score_buf);
        }
    }

    free(array);
}

/*
 * Chức năng: Hàm main - nạp dữ liệu, vòng lặp menu và điều phối 4 chức năng.
 * Đầu vào:
 *   - argc (int): số tham số dòng lệnh.
 *   - argv (char*[]): argv[1] (nếu có) là đường dẫn file dữ liệu;
 *                     mặc định dùng "user.txt".
 * Đầu ra:
 *   - int: 0 khi chương trình kết thúc bình thường.
 */
int main(int argc, char *argv[])
{
    const char *data_file = (argc > 1) ? argv[1] : DEFAULT_DATA_FILE;
    AccountList list;
    int signed_in = 0;
    char choice_line[16];
    int loaded;
    int running = 1;

    account_list_init(&list);
    loaded = account_list_load(&list, data_file);
    if (loaded < 0) {
        fprintf(stderr,
                "[INFO] Cannot open '%s'. Starting with empty database.\n",
                data_file);
    }

    while (running) {
        int choice;

        print_menu();
        if (!read_line(NULL, choice_line, sizeof(choice_line))) {
            break;
        }
        if (sscanf(choice_line, "%d", &choice) != 1) {
            break;
        }

        switch (choice) {
            case 1:
                handle_register(&list, data_file);
                break;
            case 2:
                handle_sign_in(&list, &signed_in, data_file);
                break;
            case 3:
                handle_search(&list, signed_in);
                break;
            case 4:
                handle_sort_and_search(&list);
                break;
            default:
                running = 0;
                break;
        }
        if (running) {
            printf("\n");
        }
    }

    account_list_free(&list);
    return 0;
}
