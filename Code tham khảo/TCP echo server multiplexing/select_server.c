/*
 * select_server.c - TCP echo server đa client dùng select() (I/O Multiplexing)
 *
 * Ý tưởng: chỉ 1 tiến trình, 1 luồng nhưng phục vụ được nhiều client cùng lúc.
 * Thay vì blocking ở accept() hoặc recv() của 1 socket, ta nhờ kernel theo dõi
 * TẬP HỢP nhiều socket bằng select(); khi có ít nhất 1 socket "sẵn sàng"
 * (có kết nối mới / có dữ liệu để đọc / client đóng) select() mới trả về.
 *
 * Biên dịch: gcc -Wall -o select_server select_server.c
 * Chạy:      ./select_server 5500
 * Thử:       nc 127.0.0.1 5500   (mở nhiều cửa sổ để thử nhiều client)
 */

#include <stdio.h>       /* printf, perror, fprintf */
#include <stdlib.h>      /* exit, atoi */
#include <string.h>      /* memset, strlen */
#include <unistd.h>      /* close, read/write */
#include <sys/types.h>   /* các kiểu dữ liệu hệ thống */
#include <sys/socket.h>  /* socket, bind, listen, accept, recv, send */
#include <sys/select.h>  /* select, fd_set, FD_ZERO, FD_SET, FD_CLR, FD_ISSET, FD_SETSIZE */
#include <netinet/in.h>  /* struct sockaddr_in, htons, htonl, INADDR_ANY */
#include <arpa/inet.h>   /* inet_ntop, ntohs */

#define BACKLOG 10       /* độ dài hàng đợi các kết nối đã hoàn tất bắt tay 3 bước */
#define BUF_SIZE 1024    /* kích thước bộ đệm nhận dữ liệu */

int main(int argc, char *argv[])
{
    /* ---- 0. Kiểm tra tham số dòng lệnh: cần số cổng ---- */
    if (argc != 2) {
        fprintf(stderr, "Usage: %s <port>\n", argv[0]);
        exit(EXIT_FAILURE);
    }
    int port = atoi(argv[1]);   /* đổi chuỗi sang số nguyên */

    /* ---- 1. Tạo socket lắng nghe (listening socket) ----
     * AF_INET     : họ địa chỉ IPv4
     * SOCK_STREAM : socket hướng kết nối => giao thức TCP
     * 0           : để hệ thống tự chọn giao thức mặc định (TCP)
     * Trả về file descriptor (số nguyên >= 0), hoặc -1 nếu lỗi. */
    int listen_fd = socket(AF_INET, SOCK_STREAM, 0);
    if (listen_fd < 0) {
        perror("socket");
        exit(EXIT_FAILURE);
    }

    /* ---- 2. Bật SO_REUSEADDR ----
     * Cho phép bind lại cổng ngay cả khi cổng còn ở trạng thái TIME_WAIT
     * (tránh lỗi "Address already in use" khi chạy lại server nhanh). */
    int opt = 1;
    setsockopt(listen_fd, SOL_SOCKET, SO_REUSEADDR, &opt, sizeof(opt));

    /* ---- 3. Chuẩn bị địa chỉ server ---- */
    struct sockaddr_in serv_addr;
    memset(&serv_addr, 0, sizeof(serv_addr));       /* xóa sạch struct về 0 */
    serv_addr.sin_family      = AF_INET;            /* IPv4 */
    serv_addr.sin_addr.s_addr = htonl(INADDR_ANY);  /* nhận kết nối trên mọi card mạng; htonl: đổi host->network byte order */
    serv_addr.sin_port        = htons(port);        /* htons: đổi số cổng sang network byte order (big-endian) */

    /* ---- 4. bind(): gắn socket với địa chỉ IP + cổng ---- */
    if (bind(listen_fd, (struct sockaddr *)&serv_addr, sizeof(serv_addr)) < 0) {
        perror("bind");
        close(listen_fd);
        exit(EXIT_FAILURE);
    }

    /* ---- 5. listen(): chuyển socket sang trạng thái lắng nghe ----
     * Từ đây kernel tự hoàn tất bắt tay 3 bước và xếp kết nối vào hàng đợi (tối đa BACKLOG). */
    if (listen(listen_fd, BACKLOG) < 0) {
        perror("listen");
        close(listen_fd);
        exit(EXIT_FAILURE);
    }
    printf("[select-server] Dang lang nghe tai cong %d ...\n", port);

    /* ---- 6. Chuẩn bị dữ liệu cho select() ----
     * client[]  : mảng lưu các socket của client đang kết nối; -1 nghĩa là ô trống.
     * maxfd     : giá trị fd lớn nhất đang theo dõi (select cần maxfd + 1).
     * allset    : tập "gốc" chứa mọi fd cần theo dõi (không bị select sửa).
     * rset      : bản sao của allset đưa vào select, vì select SẼ GHI ĐÈ tập này
     *             (chỉ giữ lại các fd sẵn sàng) => mỗi vòng lặp phải copy lại từ allset. */
    int client[FD_SETSIZE];             /* FD_SETSIZE thường = 1024: giới hạn của select */
    for (int i = 0; i < FD_SETSIZE; i++)
        client[i] = -1;                 /* ban đầu chưa có client nào */

    fd_set allset, rset;
    FD_ZERO(&allset);                   /* FD_ZERO: xóa rỗng tập fd */
    FD_SET(listen_fd, &allset);         /* FD_SET : thêm listen_fd vào tập (theo dõi kết nối mới) */
    int maxfd = listen_fd;              /* hiện chỉ có listen_fd */
    int maxi  = -1;                     /* chỉ số lớn nhất đang dùng trong client[] (để duyệt cho nhanh) */

    /* ---- 7. Vòng lặp chính của server ---- */
    for (;;) {
        rset = allset;  /* copy tập gốc, vì select() sẽ sửa rset */

        /* select(nfds, readfds, writefds, exceptfds, timeout)
         *  - nfds     : maxfd + 1 (kernel chỉ quét các fd từ 0 .. maxfd)
         *  - &rset    : tập fd cần kiểm tra "sẵn sàng đọc"
         *  - NULL, NULL: không quan tâm ghi / ngoại lệ
         *  - NULL     : timeout = NULL => chặn vô thời hạn đến khi có sự kiện
         * Trả về: số fd sẵn sàng (>0), 0 nếu hết timeout, -1 nếu lỗi.
         * Sau khi trả về, rset chỉ còn bit 1 ở các fd sẵn sàng. */
        int nready = select(maxfd + 1, &rset, NULL, NULL, NULL);
        if (nready < 0) {
            perror("select");
            break;
        }

        /* ---- 7a. Có kết nối mới? (listen_fd sẵn sàng đọc) ----
         * FD_ISSET kiểm tra bit của fd trong tập có được bật không. */
        if (FD_ISSET(listen_fd, &rset)) {
            struct sockaddr_in cli_addr;
            socklen_t cli_len = sizeof(cli_addr);   /* tham số vào/ra của accept */

            /* accept(): lấy 1 kết nối đã hoàn tất khỏi hàng đợi, tạo socket mới conn_fd
             * dành riêng cho client này. Vì select báo sẵn sàng nên accept KHÔNG bị chặn. */
            int conn_fd = accept(listen_fd, (struct sockaddr *)&cli_addr, &cli_len);
            if (conn_fd < 0) {
                perror("accept");
            } else {
                /* Đổi IP nhị phân sang chuỗi dạng "a.b.c.d" để in ra */
                char ip[INET_ADDRSTRLEN];
                inet_ntop(AF_INET, &cli_addr.sin_addr, ip, sizeof(ip));
                printf("[select-server] Client moi: %s:%d (fd=%d)\n",
                       ip, ntohs(cli_addr.sin_port), conn_fd);

                /* Tìm ô trống đầu tiên trong client[] để lưu conn_fd */
                int i;
                for (i = 0; i < FD_SETSIZE; i++) {
                    if (client[i] < 0) {
                        client[i] = conn_fd;
                        break;
                    }
                }
                if (i == FD_SETSIZE) {
                    /* Hết chỗ: từ chối client bằng cách đóng ngay */
                    fprintf(stderr, "Qua nhieu client, tu choi ket noi\n");
                    close(conn_fd);
                } else {
                    FD_SET(conn_fd, &allset);        /* đưa socket mới vào tập theo dõi */
                    if (conn_fd > maxfd) maxfd = conn_fd;   /* cập nhật fd lớn nhất */
                    if (i > maxi) maxi = i;                  /* cập nhật chỉ số lớn nhất của mảng */
                }
            }
            /* Đã xử lý 1 fd sẵn sàng; nếu không còn fd nào khác thì quay lại select */
            if (--nready <= 0)
                continue;
        }

        /* ---- 7b. Duyệt các client xem socket nào có dữ liệu ---- */
        for (int i = 0; i <= maxi; i++) {
            int fd = client[i];
            if (fd < 0)
                continue;                   /* ô trống, bỏ qua */

            if (FD_ISSET(fd, &rset)) {      /* socket này sẵn sàng đọc */
                char buf[BUF_SIZE];

                /* recv(): đọc dữ liệu từ client. Không bị chặn vì đã sẵn sàng.
                 * Trả về: >0 số byte đọc được; 0 = client đã đóng kết nối (FIN); <0 = lỗi. */
                ssize_t n = recv(fd, buf, sizeof(buf) - 1, 0);

                if (n <= 0) {
                    /* Client ngắt kết nối hoặc lỗi => dọn dẹp */
                    printf("[select-server] Client fd=%d da dong ket noi\n", fd);
                    close(fd);                  /* đóng socket */
                    FD_CLR(fd, &allset);        /* FD_CLR: bỏ fd khỏi tập theo dõi */
                    client[i] = -1;             /* giải phóng ô trong mảng */
                } else {
                    buf[n] = '\0';              /* kết thúc chuỗi để in ra an toàn */
                    printf("[select-server] Nhan tu fd=%d (%zd byte): %s", fd, n, buf);

                    /* send(): gửi lại đúng dữ liệu vừa nhận (echo) */
                    if (send(fd, buf, n, 0) < 0)
                        perror("send");
                }

                if (--nready <= 0)              /* đã xử lý hết fd sẵn sàng => thoát vòng for sớm */
                    break;
            }
        }
    }

    /* ---- 8. Dọn dẹp (thực tế chỉ tới đây khi select lỗi) ---- */
    close(listen_fd);
    return 0;
}
