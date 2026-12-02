/*
 * poll_server.c - TCP echo server đa client dùng poll() (I/O Multiplexing)
 *
 * So với select():
 *  - poll() dùng MẢNG struct pollfd thay cho bitmask fd_set => không bị giới hạn
 *    FD_SETSIZE (1024), không cần tính maxfd + 1.
 *  - Mỗi pollfd tách riêng "events" (ta muốn theo dõi gì) và "revents" (kernel
 *    báo đã xảy ra gì) => không phải copy lại tập đầu vào mỗi vòng lặp.
 *  - Muốn bỏ qua 1 phần tử chỉ cần đặt fd = -1.
 *
 * Biên dịch: gcc -Wall -o poll_server poll_server.c
 * Chạy:      ./poll_server 5500
 * Thử:       nc 127.0.0.1 5500   (mở nhiều cửa sổ để thử nhiều client)
 */

#include <stdio.h>       /* printf, perror, fprintf */
#include <stdlib.h>      /* exit, atoi */
#include <string.h>      /* memset */
#include <unistd.h>      /* close */
#include <sys/types.h>
#include <sys/socket.h>  /* socket, bind, listen, accept, recv, send */
#include <poll.h>        /* poll, struct pollfd, POLLIN, POLLERR, POLLHUP, POLLNVAL */
#include <netinet/in.h>  /* struct sockaddr_in, htons, htonl, INADDR_ANY */
#include <arpa/inet.h>   /* inet_ntop, ntohs */

#define BACKLOG   10     /* độ dài hàng đợi kết nối chờ accept */
#define BUF_SIZE  1024   /* kích thước bộ đệm nhận */
#define MAX_CLIENTS 1000 /* số client tối đa (poll không bị giới hạn 1024 như select, ở đây tự đặt cho đơn giản) */

int main(int argc, char *argv[])
{
    /* ---- 0. Kiểm tra tham số: cần số cổng ---- */
    if (argc != 2) {
        fprintf(stderr, "Usage: %s <port>\n", argv[0]);
        exit(EXIT_FAILURE);
    }
    int port = atoi(argv[1]);

    /* ---- 1. Tạo socket TCP lắng nghe ----
     * AF_INET: IPv4; SOCK_STREAM: TCP; 0: giao thức mặc định. Trả về fd hoặc -1. */
    int listen_fd = socket(AF_INET, SOCK_STREAM, 0);
    if (listen_fd < 0) {
        perror("socket");
        exit(EXIT_FAILURE);
    }

    /* ---- 2. SO_REUSEADDR: cho phép bind lại cổng đang TIME_WAIT ---- */
    int opt = 1;
    setsockopt(listen_fd, SOL_SOCKET, SO_REUSEADDR, &opt, sizeof(opt));

    /* ---- 3. Địa chỉ server ---- */
    struct sockaddr_in serv_addr;
    memset(&serv_addr, 0, sizeof(serv_addr));       /* xóa struct về 0 */
    serv_addr.sin_family      = AF_INET;            /* IPv4 */
    serv_addr.sin_addr.s_addr = htonl(INADDR_ANY);  /* mọi card mạng; htonl đổi sang network byte order */
    serv_addr.sin_port        = htons(port);        /* htons đổi cổng sang network byte order */

    /* ---- 4. bind(): gắn socket với IP + cổng ---- */
    if (bind(listen_fd, (struct sockaddr *)&serv_addr, sizeof(serv_addr)) < 0) {
        perror("bind");
        close(listen_fd);
        exit(EXIT_FAILURE);
    }

    /* ---- 5. listen(): bắt đầu lắng nghe, hàng đợi tối đa BACKLOG ---- */
    if (listen(listen_fd, BACKLOG) < 0) {
        perror("listen");
        close(listen_fd);
        exit(EXIT_FAILURE);
    }
    printf("[poll-server] Dang lang nghe tai cong %d ...\n", port);

    /* ---- 6. Chuẩn bị mảng pollfd ----
     * struct pollfd {
     *     int   fd;       // fd cần theo dõi (nếu < 0 thì poll bỏ qua phần tử này)
     *     short events;   // sự kiện ta quan tâm (input của poll)
     *     short revents;  // sự kiện thực sự xảy ra (output do kernel ghi)
     * };
     * Phần tử [0] dành cho listen_fd, các phần tử [1..] dành cho client. */
    struct pollfd fds[MAX_CLIENTS + 1];
    for (int i = 0; i <= MAX_CLIENTS; i++) {
        fds[i].fd      = -1;   /* -1: ô trống, poll sẽ bỏ qua */
        fds[i].events  = 0;
        fds[i].revents = 0;
    }
    fds[0].fd     = listen_fd;
    fds[0].events = POLLIN;    /* POLLIN: có dữ liệu để đọc (với listen socket: có kết nối mới) */
    int maxi = 0;              /* chỉ số lớn nhất đang dùng trong fds[] */

    /* ---- 7. Vòng lặp chính ---- */
    for (;;) {
        /* poll(fds, nfds, timeout)
         *  - fds     : mảng pollfd
         *  - nfds    : số phần tử cần xét (maxi + 1)
         *  - timeout : mili-giây; -1 = chặn vô thời hạn; 0 = trả về ngay; >0 = chờ tối đa
         * Trả về: số phần tử có revents != 0, 0 nếu hết thời gian, -1 nếu lỗi.
         * Khác select: events không bị sửa, nên KHÔNG cần copy lại mảng. */
        int nready = poll(fds, maxi + 1, -1);
        if (nready < 0) {
            perror("poll");
            break;
        }

        /* ---- 7a. Có kết nối mới? Kiểm tra bit POLLIN trong revents của listen_fd ---- */
        if (fds[0].revents & POLLIN) {
            struct sockaddr_in cli_addr;
            socklen_t cli_len = sizeof(cli_addr);

            /* accept(): lấy kết nối đã hoàn tất, trả về socket mới cho client.
             * Không bị chặn vì poll đã báo sẵn sàng. */
            int conn_fd = accept(listen_fd, (struct sockaddr *)&cli_addr, &cli_len);
            if (conn_fd < 0) {
                perror("accept");
            } else {
                char ip[INET_ADDRSTRLEN];
                inet_ntop(AF_INET, &cli_addr.sin_addr, ip, sizeof(ip));   /* IP nhị phân -> chuỗi */
                printf("[poll-server] Client moi: %s:%d (fd=%d)\n",
                       ip, ntohs(cli_addr.sin_port), conn_fd);

                /* Tìm ô trống (fd == -1) từ vị trí 1 trở đi để lưu client */
                int i;
                for (i = 1; i <= MAX_CLIENTS; i++) {
                    if (fds[i].fd < 0) {
                        fds[i].fd     = conn_fd;
                        fds[i].events = POLLIN;   /* muốn biết khi nào client gửi dữ liệu */
                        break;
                    }
                }
                if (i > MAX_CLIENTS) {
                    fprintf(stderr, "Qua nhieu client, tu choi ket noi\n");
                    close(conn_fd);
                } else if (i > maxi) {
                    maxi = i;                     /* mở rộng phạm vi duyệt */
                }
            }
            if (--nready <= 0)                    /* không còn fd nào khác sẵn sàng */
                continue;
        }

        /* ---- 7b. Duyệt các client để xử lý socket sẵn sàng ---- */
        for (int i = 1; i <= maxi; i++) {
            int fd = fds[i].fd;
            if (fd < 0)
                continue;                         /* ô trống */

            /* Có sự kiện đọc (POLLIN) hoặc lỗi/đóng kết nối (POLLERR, POLLHUP)?
             * POLLERR/POLLHUP luôn được kernel tự báo trong revents dù không đặt trong events. */
            if (fds[i].revents & (POLLIN | POLLERR | POLLHUP)) {
                char buf[BUF_SIZE];

                /* recv(): đọc dữ liệu. >0: số byte; 0: client đóng kết nối; <0: lỗi */
                ssize_t n = recv(fd, buf, sizeof(buf) - 1, 0);

                if (n <= 0) {
                    printf("[poll-server] Client fd=%d da dong ket noi\n", fd);
                    close(fd);                    /* đóng socket */
                    fds[i].fd = -1;               /* đánh dấu ô trống: poll sẽ bỏ qua */
                } else {
                    buf[n] = '\0';                /* kết thúc chuỗi để in */
                    printf("[poll-server] Nhan tu fd=%d (%zd byte): %s", fd, n, buf);

                    /* send(): gửi trả dữ liệu (echo) */
                    if (send(fd, buf, n, 0) < 0)
                        perror("send");
                }

                if (--nready <= 0)                /* đã xử lý hết fd sẵn sàng */
                    break;
            }
        }
    }

    /* ---- 8. Dọn dẹp ---- */
    close(listen_fd);
    return 0;
}
