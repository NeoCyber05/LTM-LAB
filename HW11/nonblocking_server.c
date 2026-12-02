/*
 * nonblocking_server.c - TCP Echo Server dùng non-blocking I/O (Lec07, slide 5-9)
 *
 * Ý tưởng: MỘT tiến trình, MỘT luồng, không fork/pthread/select/poll/SIGIO mà
 * vẫn phục vụ nhiều client. Mọi socket đều non-blocking nên accept/recv/send
 * không bao giờ làm tiến trình ngủ; server lần lượt "hỏi thăm" (polling):
 *
 *   lặp mãi:
 *     1. accept()  -> có client mới thì thêm vào bảng, không có thì đi tiếp
 *     2. với từng client: gửi nốt phần còn nợ, hoặc recv() rồi send() trả lại
 *     3. cả vòng không có việc gì -> nghỉ 10 ms để đỡ tốn CPU
 *
 * Nếu socket là blocking (mặc định), server sẽ kẹt ngay ở accept() hoặc ở
 * recv() của một client im lặng, và các client khác phải chờ.
 *
 * Biên dịch: make        Chạy: ./nonblocking_server [port]   (mặc định 5550)
 */

#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include <errno.h>       /* errno, EWOULDBLOCK, EAGAIN, EINTR */
#include <unistd.h>      /* close, usleep */
#include <fcntl.h>       /* fcntl, F_GETFL, F_SETFL, O_NONBLOCK */
#include <sys/socket.h>
#include <netinet/in.h>
#include <arpa/inet.h>

#define DEFAULT_PORT 5550
#define BACKLOG      10
#define MAX_CLIENTS  64
#define BUFF_SIZE    1024
#define IDLE_US      10000   /* 10 ms: thời gian nghỉ khi không có việc */
#define REPORT_LOOPS 500     /* cứ 500 vòng in thống kê (khoảng 5 giây khi server rảnh) */

/*
 * Trạng thái của một client.
 * Vì sao phải lưu? Với non-blocking, send() có thể chỉ gửi được MỘT PHẦN rồi
 * báo EWOULDBLOCK. Ta không được đứng chờ, nên phải nhớ phần chưa gửi lại đây
 * để vòng lặp sau gửi tiếp.
 *
 *   buff:  [ đã gửi | chưa gửi |  trống  ]
 *          0      sent        len    BUFF_SIZE
 */
typedef struct {
    int  fd;                 /* -1 = ô trống */
    char buff[BUFF_SIZE];
    int  len;                /* số byte nhận được đang nằm trong buff */
    int  sent;               /* số byte trong đó đã gửi trả */
} Client;

static Client clients[MAX_CLIENTS];

static unsigned long would_block_count = 0;  /* số lần nhận EWOULDBLOCK */

/*
 * set_nonblocking - chuyển fd sang chế độ non-blocking (slide 7)
 * Trả về: 0 nếu thành công, -1 nếu lỗi.
 */
static int set_nonblocking(int fd) {
    /* Bước 1: lấy các cờ hiện có. Không được gọi thẳng F_SETFL với O_NONBLOCK,
     * vì F_SETFL ghi đè: các cờ trạng thái khác (vd O_APPEND) sẽ bị tắt. */
    int flags = fcntl(fd, F_GETFL, 0);
    if (flags < 0) {
        perror("F_GETFL error");
        return -1;
    }
    /* Bước 2: thêm bit O_NONBLOCK, giữ nguyên các bit còn lại.
     * Muốn tắt thì dùng: flags & ~O_NONBLOCK
     * Cách khác (slide 8): int on = 1; ioctl(fd, FIONBIO, (char *)&on); */
    if (fcntl(fd, F_SETFL, flags | O_NONBLOCK) < 0) {
        perror("F_SETFL error");
        return -1;
    }
    return 0;
}

/*
 * is_would_block - lỗi vừa rồi có phải chỉ là "chưa sẵn sàng" không?
 * POSIX cho phép trả về EAGAIN hoặc EWOULDBLOCK (trên Linux hai hằng này bằng
 * nhau), nên kiểm tra cả hai. Đây KHÔNG phải lỗi thật: chỉ cần thử lại sau.
 */
static int is_would_block(void) {
    if (errno == EAGAIN || errno == EWOULDBLOCK) {
        would_block_count++;
        return 1;
    }
    return 0;
}

static void close_client(Client *c, const char *reason) {
    printf("[fd %d] Đóng kết nối: %s\n", c->fd, reason);
    close(c->fd);
    c->fd = -1;
}

/* Tạo socket lắng nghe: socket -> bind -> listen -> non-blocking */
static int create_listen_socket(int port) {
    int fd = socket(AF_INET, SOCK_STREAM, 0);
    if (fd < 0) {
        perror("socket");
        return -1;
    }

    int opt = 1;   /* chạy lại được ngay, tránh "Address already in use" */
    setsockopt(fd, SOL_SOCKET, SO_REUSEADDR, &opt, sizeof(opt));

    struct sockaddr_in addr;
    memset(&addr, 0, sizeof(addr));
    addr.sin_family      = AF_INET;
    addr.sin_port        = htons(port);
    addr.sin_addr.s_addr = htonl(INADDR_ANY);

    if (bind(fd, (struct sockaddr *)&addr, sizeof(addr)) < 0) {
        perror("bind");
        close(fd);
        return -1;
    }
    if (listen(fd, BACKLOG) < 0) {
        perror("listen");
        close(fd);
        return -1;
    }
    /* Socket lắng nghe non-blocking => accept() không chặn */
    if (set_nonblocking(fd) < 0) {
        close(fd);
        return -1;
    }
    return fd;
}

/*
 * accept_client - thử nhận MỘT kết nối mới.
 * Trả về: 1 nếu có kết nối, 0 nếu không có.
 */
static int accept_client(int listen_fd) {
    struct sockaddr_in addr;
    socklen_t addr_len = sizeof(addr);

    int fd = accept(listen_fd, (struct sockaddr *)&addr, &addr_len);
    if (fd < 0) {
        /* EWOULDBLOCK: hàng đợi kết nối đang rỗng, chuyện bình thường.
         * Lỗi khác: in ra nhưng server vẫn chạy tiếp. */
        if (!is_would_block() && errno != EINTR)
            perror("accept");
        return 0;
    }

    /* QUAN TRỌNG: trên Linux, socket do accept() trả về KHÔNG thừa kế
     * O_NONBLOCK của socket lắng nghe. Quên dòng này thì recv() của một
     * client im lặng sẽ treo cả server. */
    if (set_nonblocking(fd) < 0) {
        close(fd);
        return 1;
    }

    for (int i = 0; i < MAX_CLIENTS; i++) {
        if (clients[i].fd == -1) {
            clients[i].fd   = fd;
            clients[i].len  = 0;
            clients[i].sent = 0;
            printf("[fd %d] Client mới %s:%d\n", fd,
                   inet_ntoa(addr.sin_addr), ntohs(addr.sin_port));
            return 1;
        }
    }
    printf("Bảng client đầy, từ chối kết nối\n");
    close(fd);
    return 1;
}

/*
 * try_send - gửi nốt phần chưa gửi trong buff.
 * Chỉ gọi khi sent < len. Trả về: 1 nếu có tiến triển, 0 nếu chưa gửi được.
 */
static int try_send(Client *c) {
    /* MSG_NOSIGNAL: client đã đóng thì send() trả về EPIPE thay vì phát
     * SIGPIPE (mặc định SIGPIPE giết luôn tiến trình server). */
    ssize_t n = send(c->fd, c->buff + c->sent, c->len - c->sent, MSG_NOSIGNAL);
    if (n < 0) {
        /* EWOULDBLOCK: bộ đệm gửi của kernel đầy (client đọc chậm).
         * Giữ nguyên sent/len, vòng lặp sau thử lại. */
        if (is_would_block() || errno == EINTR)
            return 0;
        close_client(c, strerror(errno));
        return 1;
    }
    /* n có thể NHỎ HƠN số byte yêu cầu: ghi nhận đúng phần đã gửi */
    c->sent += n;
    if (c->sent == c->len)      /* gửi xong: buff trống, sẵn sàng nhận tiếp */
        c->sent = c->len = 0;
    return 1;
}

/*
 * handle_client - phục vụ một client, mỗi lượt chỉ làm một ít rồi trả về.
 * Trả về: 1 nếu có việc để làm, 0 nếu client đang im lặng/chưa sẵn sàng.
 */
static int handle_client(Client *c) {
    /* Còn nợ dữ liệu thì phải gửi xong mới nhận tiếp, nếu không recv() sẽ
     * ghi đè phần chưa gửi. Cách này cũng tự ghìm client gửi quá nhanh. */
    if (c->sent < c->len)
        return try_send(c);

    ssize_t n = recv(c->fd, c->buff, BUFF_SIZE, 0);

    /* Xử lý giá trị trả về theo slide 9: có đúng 3 trường hợp */
    if (n < 0) {
        /* (1a) EWOULDBLOCK: client chưa gửi gì -> bỏ qua, sang client khác */
        if (is_would_block() || errno == EINTR)
            return 0;
        /* (1b) lỗi thật, vd ECONNRESET */
        close_client(c, strerror(errno));
        return 1;
    }
    if (n == 0) {
        /* (2) client đóng kết nối. Đừng nhầm với "chưa có dữ liệu" ở (1a).
         * Tới đây buff chắc chắn rỗng nên không mất dữ liệu chưa gửi. */
        close_client(c, "client ngắt kết nối");
        return 1;
    }

    /* (3) có n byte. TCP là dòng byte, dữ liệu KHÔNG kết thúc bằng '\0',
     * nên luôn dùng độ dài n, không dùng strlen(). */
    printf("[fd %d] Nhận %zd byte\n", c->fd, n);
    c->len  = n;
    c->sent = 0;
    try_send(c);    /* thử gửi luôn; gửi thiếu thì vòng sau gửi tiếp */
    return 1;
}

int main(int argc, char *argv[]) {
    int port = (argc > 1) ? atoi(argv[1]) : DEFAULT_PORT;
    if (port <= 0 || port > 65535) {
        fprintf(stderr, "Cách dùng: %s [port]\n", argv[0]);
        return 1;
    }
    setvbuf(stdout, NULL, _IOLBF, 0);   /* in ngay từng dòng, kể cả khi chuyển hướng ra file */

    for (int i = 0; i < MAX_CLIENTS; i++)
        clients[i].fd = -1;

    int listen_fd = create_listen_socket(port);
    if (listen_fd < 0)
        return 1;
    printf("Server non-blocking lắng nghe cổng %d ...\n", port);

    unsigned long loops = 0;
    while (1) {
        int busy = 0;   /* vòng này có việc gì không? */

        /* Bước 1: nhận kết nối mới (nếu có) */
        busy |= accept_client(listen_fd);

        /* Bước 2: hỏi thăm từng client */
        for (int i = 0; i < MAX_CLIENTS; i++)
            if (clients[i].fd != -1)
                busy |= handle_client(&clients[i]);

        /* Bước 3: rảnh thì nghỉ. Thử xoá usleep() rồi xem top: CPU lên
         * khoảng 100% dù không ai gửi gì (busy-waiting). */
        if (!busy)
            usleep(IDLE_US);

        if (++loops % REPORT_LOOPS == 0)
            printf("-- %lu vòng lặp, %lu lần EWOULDBLOCK\n", loops, would_block_count);
    }
    /* không tới đây; Ctrl+C để dừng, kernel tự đóng các socket */
}
