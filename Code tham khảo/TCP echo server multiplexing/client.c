/*
 * client.c - TCP client đơn giản để thử nghiệm select_server / poll_server
 *
 * Client cũng dùng select() để theo dõi ĐỒNG THỜI 2 nguồn:
 *   - bàn phím (STDIN_FILENO): người dùng gõ dòng chữ cần gửi
 *   - socket: dữ liệu server gửi về (echo)
 * Nhờ vậy client không bị chặn ở scanf/fgets khi server gửi dữ liệu tới.
 *
 * Biên dịch: gcc -Wall -o client client.c
 * Chạy:      ./client 127.0.0.1 5500
 * Thoát:     gõ Ctrl+D (EOF) hoặc "quit"
 */

#include <stdio.h>       /* printf, perror, fprintf */
#include <stdlib.h>      /* exit, atoi */
#include <string.h>      /* memset, strncmp */
#include <unistd.h>      /* close, STDIN_FILENO */
#include <sys/types.h>
#include <sys/socket.h>  /* socket, connect, send, recv */
#include <sys/select.h>  /* select, fd_set, FD_* */
#include <netinet/in.h>  /* struct sockaddr_in, htons */
#include <arpa/inet.h>   /* inet_pton */

#define BUF_SIZE 1024    /* kích thước bộ đệm gửi/nhận */

int main(int argc, char *argv[])
{
    /* ---- 0. Kiểm tra tham số: cần IP và cổng của server ---- */
    if (argc != 3) {
        fprintf(stderr, "Usage: %s <server_ip> <port>\n", argv[0]);
        exit(EXIT_FAILURE);
    }

    /* ---- 1. Tạo socket TCP (IPv4, SOCK_STREAM) ---- */
    int sock = socket(AF_INET, SOCK_STREAM, 0);
    if (sock < 0) {
        perror("socket");
        exit(EXIT_FAILURE);
    }

    /* ---- 2. Điền địa chỉ server cần kết nối ---- */
    struct sockaddr_in serv_addr;
    memset(&serv_addr, 0, sizeof(serv_addr));   /* xóa struct về 0 */
    serv_addr.sin_family = AF_INET;             /* IPv4 */
    serv_addr.sin_port   = htons(atoi(argv[2])); /* cổng, đổi sang network byte order */
    /* inet_pton: đổi chuỗi "a.b.c.d" sang dạng nhị phân; trả về 1 nếu hợp lệ */
    if (inet_pton(AF_INET, argv[1], &serv_addr.sin_addr) != 1) {
        fprintf(stderr, "Dia chi IP khong hop le: %s\n", argv[1]);
        close(sock);
        exit(EXIT_FAILURE);
    }

    /* ---- 3. connect(): thực hiện bắt tay 3 bước với server ---- */
    if (connect(sock, (struct sockaddr *)&serv_addr, sizeof(serv_addr)) < 0) {
        perror("connect");
        close(sock);
        exit(EXIT_FAILURE);
    }
    printf("Da ket noi toi %s:%s. Go chu roi Enter de gui (Ctrl+D de thoat)\n",
           argv[1], argv[2]);

    /* ---- 4. Vòng lặp: chờ đồng thời bàn phím và socket ---- */
    fd_set rset;
    char buf[BUF_SIZE];
    /* nfds của select = fd lớn nhất + 1; stdin = 0 nên socket luôn lớn hơn */
    int maxfd = sock;

    for (;;) {
        FD_ZERO(&rset);                  /* xóa rỗng tập fd */
        FD_SET(STDIN_FILENO, &rset);     /* theo dõi bàn phím */
        FD_SET(sock, &rset);             /* theo dõi socket */

        /* select() chặn cho tới khi bàn phím HOẶC socket có dữ liệu */
        if (select(maxfd + 1, &rset, NULL, NULL, NULL) < 0) {
            perror("select");
            break;
        }

        /* ---- 4a. Người dùng vừa gõ dòng chữ => gửi lên server ---- */
        if (FD_ISSET(STDIN_FILENO, &rset)) {
            /* fgets đọc 1 dòng (kèm '\n'); trả về NULL khi gặp EOF (Ctrl+D) */
            if (fgets(buf, sizeof(buf), stdin) == NULL) {
                printf("EOF, dong ket noi.\n");
                break;
            }
            if (strncmp(buf, "quit", 4) == 0)     /* lệnh thoát */
                break;
            /* send(): gửi đúng số byte của chuỗi (không gồm '\0') */
            if (send(sock, buf, strlen(buf), 0) < 0) {
                perror("send");
                break;
            }
        }

        /* ---- 4b. Server gửi dữ liệu về => in ra màn hình ---- */
        if (FD_ISSET(sock, &rset)) {
            /* recv(): trả về >0 số byte; 0 = server đóng kết nối; <0 = lỗi */
            ssize_t n = recv(sock, buf, sizeof(buf) - 1, 0);
            if (n <= 0) {
                printf("Server da dong ket noi.\n");
                break;
            }
            buf[n] = '\0';               /* kết thúc chuỗi để in */
            printf("Echo tu server: %s", buf);
        }
    }

    /* ---- 5. Đóng socket, gửi FIN cho server ---- */
    close(sock);
    return 0;
}
