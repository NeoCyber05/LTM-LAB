#include "protocol.h"

#include <errno.h>
#include <string.h>
#include <stdlib.h>
#include <sys/socket.h>

int sendAll(int socketFd, const void *data, size_t length)
{
    const char *cursor = (const char *)data;

    // Vòng lặp đảm bảo gửi trọn vẹn toàn bộ 'length' byte,
    // giải quyết trường hợp send() chỉ đẩy được một phần dữ liệu vào kernel buffer
    while (length > 0) {
        ssize_t bytesSent = send(socketFd, cursor, length, 0);
        if (bytesSent < 0) {
            // Nếu bị ngắt bởi tín hiệu (signal interruption), tiếp tục thử lại
            if (errno == EINTR)
                continue;
            return -1;
        }
        cursor += bytesSent;
        length -= (size_t)bytesSent;
    }
    return 0;
}

int recvAll(int socketFd, void *data, size_t length)
{
    char *cursor = (char *)data;

    // Vòng lặp gom dữ liệu cho đến khi nhận đủ chính xác 'length' byte đã thỏa thuận
    while (length > 0) {
        ssize_t bytesReceived = recv(socketFd, cursor, length, 0);
        if (bytesReceived < 0) {
            // Tương tự sendAll, tiếp tục đọc lại nếu chỉ bị ngắt do tín hiệu
            if (errno == EINTR)
                continue;
            return -1;
        }
        // recv() trả về 0 nghĩa là phía đối tác đã đóng kết nối (FIN/EOF) trước khi gửi đủ
        if (bytesReceived == 0)
            return -1;

        cursor += bytesReceived;
        length -= (size_t)bytesReceived;
    }
    return 0;
}

ssize_t recvLine(int socketFd, char *lineOut, size_t bufferSize)
{
    size_t length = 0;

    // Đọc từng byte một: bắt buộc phải làm như vậy vì theo sau dòng header '\n'
    // có thể là dữ liệu file nhị phân. Nếu đọc theo khối (block read), các byte của
    // file sẽ bị nuốt vào buffer của dòng header và làm mất dữ liệu file.
    for (;;) {
        char ch;
        ssize_t bytesReceived = recv(socketFd, &ch, 1, 0);
        if (bytesReceived < 0) {
            if (errno == EINTR)
                continue;
            return -1;
        }
        if (bytesReceived == 0)
            return -1; // Socket đóng khi chưa đọc xong dòng

        if (ch == '\n')
            break; // Đã tìm thấy ký tự kết thúc dòng

        // Kiểm tra tránh tràn bộ đệm (dành 1 byte cuối cho ký tự '\0')
        if (length + 1 >= bufferSize)
            return -1;

        lineOut[length++] = ch;
    }

    // Loại bỏ ký tự '\r' phía trước '\n' nếu phía gửi dùng chuẩn xuống dòng Windows (CRLF)
    if (length > 0 && lineOut[length - 1] == '\r')
        length--;

    lineOut[length] = '\0';
    return (ssize_t)length;
}

int sendLine(int socketFd, const char *text)
{
    size_t length = strlen(text);

    // Cấp phát bộ đệm tạm thời chứa cả nội dung text và ký tự xuống dòng '\n'
    char *lineBuffer = malloc(length + 1);
    if (!lineBuffer)
        return -1;

    memcpy(lineBuffer, text, length);
    lineBuffer[length] = '\n';

    // Gửi gộp cả dòng và '\n' trong một thao tác gửi duy nhất để hạn chế phân mảnh gói tin
    int result = sendAll(socketFd, lineBuffer, length + 1);
    free(lineBuffer);
    return result;
}
