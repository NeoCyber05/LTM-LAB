/**
 * @file account.c
 * @brief Hiện thực các chức năng tải, lưu và tìm kiếm thông tin tài khoản.
 */

#include <stdio.h>
#include <string.h>
#include "account.h"

/* Danh sách tài khoản được tải vào bộ nhớ đệm của máy chủ */
static Account accountList[MAX_ACCOUNTS];
static int accountCount = 0;

/**
 * @brief Đọc danh sách tài khoản từ tệp tin cơ sở dữ liệu vào bộ nhớ.
 *
 * Hàm mở tệp văn bản ở chế độ đọc, phân tích từng dòng định dạng:
 *   <username> <password> <status>
 * Mỗi tài khoản khi nạp vào sẽ được khởi tạo số lần nhập sai liên tiếp về 0.
 *
 * @param[in] fileName Đường dẫn tới tệp tin cơ sở dữ liệu.
 * @return Số lượng tài khoản tải thành công, hoặc -1 nếu không thể mở tệp.
 */
int loadAccounts(const char *fileName) {
    FILE *filePointer = fopen(fileName, "r");
    char lineBuffer[512];

    if (filePointer == NULL) {
        return -1;
    }

    accountCount = 0;
    while (accountCount < MAX_ACCOUNTS && fgets(lineBuffer, sizeof(lineBuffer), filePointer) != NULL) {
        Account *accountPtr = &accountList[accountCount];
        /* Giới hạn độ dài đọc tối đa 127 ký tự để tránh tràn bộ đệm username và password */
        if (sscanf(lineBuffer, "%127s %127s %d",
                   accountPtr->username,
                   accountPtr->password,
                   &accountPtr->status) == 3) {
            accountPtr->wrongCount = 0;
            accountCount++;
        }
    }

    fclose(filePointer);
    return accountCount;
}

/**
 * @brief Ghi đè toàn bộ danh sách tài khoản hiện tại vào tệp tin.
 *
 * Dùng để đồng bộ các thay đổi trạng thái (ví dụ khi tài khoản bị khóa sau 3 lần
 * nhập sai mật khẩu liên tiếp) xuống bộ lưu trữ cố định.
 *
 * @param[in] fileName Đường dẫn tới tệp tin cần ghi.
 * @return 0 nếu ghi tệp thành công, hoặc -1 nếu xảy ra lỗi mở tệp.
 */
int saveAccounts(const char *fileName) {
    FILE *filePointer = fopen(fileName, "w");
    int index;

    if (filePointer == NULL) {
        return -1;
    }

    for (index = 0; index < accountCount; index++) {
        fprintf(filePointer, "%s %s %d\n",
                accountList[index].username,
                accountList[index].password,
                accountList[index].status);
    }

    fclose(filePointer);
    return 0;
}

/**
 * @brief Tra cứu thông tin tài khoản trong bộ nhớ dựa theo tên đăng nhập.
 *
 * Duyệt tuần tự danh sách tài khoản và so khớp chính xác tên người dùng.
 *
 * @param[in] username Tên đăng nhập cần tìm kiếm.
 * @return Con trỏ tới cấu trúc Account tương ứng, hoặc NULL nếu không tìm thấy.
 */
Account *findAccount(const char *username) {
    int index;
    for (index = 0; index < accountCount; index++) {
        if (strcmp(accountList[index].username, username) == 0) {
            return &accountList[index];
        }
    }
    return NULL;
}
