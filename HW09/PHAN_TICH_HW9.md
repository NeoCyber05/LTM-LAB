# Phân tích HW9 (IT4062) – TCP + `select()`: cần bao nhiêu dòng, phần nào khó

> Căn cứ: đề `LTM_HW9_20261.docx`, bộ chấm `HW9_TuChamDiem/grade.py`, slide `Lec06.IOMultiplexing.pdf`.
> **Số dòng bên dưới là ước lượng từ thiết kế, chưa viết/chạy mã mẫu.** Cần WSL2/Linux để chạy `grade.py` (dùng `/proc`, `killpg`).

---

## 0. Ba điều phải biết trước khi code

1. **Đề tự mâu thuẫn.** Đề ghi "dùng `fork()` cho mỗi client", nhưng đồng thời ghi "không dùng `select()` thì không có điểm". Bộ chấm quyết định: **cấm** `fork/vfork/clone/pthread_create/poll/ppoll/epoll_*`, và server phải đúng **1 tiến trình, 1 luồng** (G1/G2/G3). Vi phạm → **tổng = 0**. Bỏ qua mọi chữ "fork" trong đề.
2. **Đề không nêu giao thức**, nhưng bộ chấm ép một giao thức cụ thể (suy ra từ `Raw` trong `grade.py`):
   ```
   Chuỗi: client → "STR <len>\n" + <len byte>
          server → "<Letters>\n" rồi "<Digits>\n"        (2 lần send)
                 | "Error: String contains non-alphanumeric characters\n"
   File : client → "FILE <size> <tên>\n" + <size byte>
          server → "<MD5 in hoa 32 ký tự>\n"
   Sai header → "Error...\n" rồi đóng kết nối
   ```
   Client và server tự viết phải nói đúng giao thức này, nếu không S1–S7 chết hàng loạt.
3. **Điểm tự động = 10.0** (C1 0.5 + C2 0.5 + M 4.0 + S 5.0). GV chấm thêm chất lượng mã/bộ nhớ nhưng bộ chấm không cho biết trọng số – nên coi 10.0 tự động là mốc.

---

## 1. Bảng điểm bộ chấm

| Nhóm | Test | Điểm | Kiểm tra gì | Độ khó |
|---|---|---|---|---|
| Build | C1 | 0.50 | `make` ra `./server`, `./client` | dễ |
| Tham số | C2 | 0.50 | server/client sai tham số → exit ≠ 0 | dễ |
| Chức năng | M1 | 1.00 | MD5 hoa, tách chữ/số, hiện ở server **và** client | TB |
| | M2 | 0.50 | ký tự lạ/dấu cách → Error, phiên vẫn chạy | dễ |
| | M3 | 0.75 | file text: server in nội dung, client nhận MD5 | TB |
| | M4 | 0.75 | file nhị phân: lưu `received_files/<IP>_<port>_<tên>`, không in byte nhị phân | TB |
| | M5 | 0.50 | client chặn không tồn tại/thư mục/≥10MB; server trả Error cho `FILE 10485760` | TB |
| | M6 | 0.50 | file ~9.5MB toàn vẹn | dễ nếu M4 đúng |
| **Đồng thời** | S1 | 1.00 | 30 client xen kẽ chuỗi + file | TB |
| | S2 | 1.00 | A gửi dở header (`STR 1`, không `\n`), B vẫn được phục vụ | **khó** |
| | S3 | 1.00 | A gửi dở file rồi treo, B/C vẫn được phục vụ, A xong sau vẫn đúng | **khó** |
| | S4 | 0.50 | 4 client gửi từng byte xen kẽ | **khó** |
| | S5 | 0.50 | client ngắt đột ngột/RST → server sống | TB |
| | S6 | 0.50 | 200 kết nối cùng lúc | dễ (nếu `listen` backlog lớn) |
| | S7 | 0.50 | nhiều yêu cầu dính nhau, dòng trống, header sai → Error + đóng | TB |

Nhóm S (5.0 điểm = một nửa tổng) toàn là thứ `select` thật sự phải giải quyết.

---

## 2. Cần bao nhiêu dòng để đạt từng mức điểm

Đếm theo dòng mã thật (bỏ dòng trống/chú thích), C thông thường, không golf.

### Thành phần dùng chung

| Phần | Dòng | Ghi chú |
|---|---|---|
| `md5.c` + `md5.h` (tự viết MD5) | ~80 | **Bắt buộc tự viết.** Đề nói "không cài thêm gói" – `libssl-dev` có thể không có trên máy chấm, `-lcrypto` rủi ro. RFC 1321 ~70 dòng. |
| `Makefile` | ~12 | `all: server client`, `-Wall -O2` |
| **Client** (`client.c`) | ~170–200 | Menu, `fgets`, `inet_pton`, `stat`/`S_ISREG`/`<10MB`, `fread` chunk 8KB + `send`, đọc dòng có đệm, so MD5 cục bộ, thoát khi EOF |

### Server theo mức điểm

| Mục tiêu | Thiết kế server | `server.c` | **Tổng (≈)** | Điểm dự kiến |
|---|---|---|---|---|
| **~7.5 – 8** | `select()` nhưng khi fd sẵn sàng thì **đọc chặn** (đọc header từng byte tới `\n`, đọc body đúng `len` byte, không đọc dư) | ~170–200 | **~450** | C1+C2+M(4.0)+S1+S5+S6+S7 = 7.5; S4 qua nhờ may (+0.5 = 8.0). **Mất S2, S3 (−2.0).** |
| **~9** | State machine **không chặn** cho header + STR, riêng thân FILE vẫn đọc chặn | ~230 | **~500** | Mất S3 (−1.0) → ~9.0 |
| **10** | State machine **không chặn** hoàn toàn (header, STR, FILE), mỗi client 1 struct | ~260–300 | **~540–600** | 10.0 |

**Nhận xét quan trọng:** từ 8 lên 10 chỉ tốn thêm ~100 dòng, nhưng là phần **khó nhất về tư duy**. Mức "~9" gần như không rẻ hơn mức 10 (state machine đã viết thì thêm nhánh FILE rất ít) → **nên nhắm thẳng 10**, và dùng mức 8 làm phương án dự phòng (cũng là bước đầu để debug: cho nó chạy chặn rồi mới chuyển sang không chặn).

Bảng quy đổi nhanh:

| Điểm | Việc cần làm | Tổng dòng ≈ |
|---|---|---|
| 8.0 | select + đọc chặn, đủ M1–M6, S1/S5/S6/S7 | ~450 |
| 8.5 | + header/STR không chặn (cứu S2) nhưng chưa đủ S3; hoặc mất một test 0.5 | ~480 |
| 9.0 | state machine cho header + STR + FILE, hỏng đúng 1 test nặng | ~520 |
| 10.0 | state machine hoàn chỉnh, qua cả 15 test | ~550–600 |

---

## 3. Phần nào khó lấy điểm

### 🔴 Khó nhất: S2 + S3 + S4 (2.5 điểm) – state machine không chặn
Lõi vấn đề: **một `recv()` có thể trả bất kỳ số byte nào** (1 byte, nửa header, header + một phần thân…), và server không được đứng chờ một client.

Mỗi client cần struct riêng, ví dụ:
```c
typedef struct {
    int fd, state;              // HEADER | STR_BODY | FILE_BODY | CLOSING
    char hdr[4096]; int hlen;   // header đang gom (tới '\n')
    char *body; size_t need, got;   // thân STR
    FILE *fp; char path[PATH_MAX];  // thân FILE: ghi thẳng đĩa theo từng chunk
    char ip[16]; int port;
} Client;
```
Vòng lặp cho 1 client khi `FD_ISSET`:
1. `n = recv(fd, buf, 8192, 0)` **một lần** (không loop chờ).
2. `n == 0` hoặc lỗi → dọn, đóng, in `Client disconnected.`
3. Đẩy `n` byte vào hàm `feed()` chạy theo `state`; **`feed()` phải lặp** đến khi hết byte (xử lý xong 1 yêu cầu vẫn còn byte của yêu cầu sau → đây chính là S7).

Lỗi hay gặp (khớp bảng lỗi trong `HUONG_DAN_TU_CHAM.md`): dùng `recv_all/recv_line` chặn (S2/S3/S4/S6/S7 báo "quá 5s"), dùng chung bộ đệm giữa các client (S1 trộn file), không loop sau khi xong 1 request (S7 mất yêu cầu thứ hai).

### 🟠 Khó vừa: bẫy đầu ra stdout (M1, M3, M4, S5)
Bộ chấm chạy server với `stdout` trỏ vào **file** → C chuyển sang **đệm đầy** (full buffering); log không ra, test đọc log rỗng → M1/M2/M3/M4 và S5 ("Client disconnected") đều hỏng dù logic đúng. **Bắt buộc** `setvbuf(stdout, NULL, _IOLBF, 0)` ở đầu `main` (hoặc `fflush` sau mỗi dòng log). Chi phí 1 dòng, nhưng mất ~3 điểm nếu quên. Bẫy này không có trong bảng lỗi của hướng dẫn.

### 🟠 Khó vừa: S7 – giao thức khắt khe
Các trường hợp bộ chấm gửi:
- `STR 3\nabcSTR 4\ntest\nSTR 2\nZ9` (3 yêu cầu dính nhau) → phải ra đúng 3 cặp kết quả.
- `\n\r\n` giữa các yêu cầu → bỏ qua dòng trống (nhớ cắt `\r`).
- `HELLO 1\nx\n`, `STR abc\n`, `STR -5\n`, `FILE x y\n` → `Error...` rồi **đóng** (EOF trong 3s). Dùng `strtol` + kiểm tra `endptr`, `len < 0`.
- `STR 0\n` → trả `Error` (xâu rỗng không hợp lệ), **không treo** chờ thân.
- Header dài vô tận không có `\n` → giới hạn độ dài (vd 4096) rồi Error + đóng, tránh tràn bộ đệm.

### 🟠 Khó vừa: đóng kết nối đúng lúc (M5 trong hướng dẫn: "client treo")
Gửi `Error...` rồi `close()` ngay thường ổn. Nhưng nếu còn dữ liệu chưa đọc trong bộ nhận, `close()` gây **RST**, có thể làm client mất dòng `Error`. Cách an toàn: `send` rồi `shutdown(fd, SHUT_WR)`, đọc bỏ phần còn lại tới EOF, rồi mới `close`. Với bộ chấm hiện tại thì `send` + `close` thường qua; chỉ lưu ý khi viết chặt.

### 🟡 Dễ sai nhưng ngắn
| Chỗ | Cách xử lý |
|---|---|
| **SIGPIPE** (S5) | `signal(SIGPIPE, SIG_IGN)` hoặc `send(..., MSG_NOSIGNAL)` |
| **backlog** (S6) | `listen(fd, 1024)`; không `listen(fd, 5)`. Chú ý `fd >= FD_SETSIZE` (1024) thì đóng, đừng `FD_SET` |
| `accept` một lần/vòng | chạy được, nhưng tốt hơn `accept` lặp (listen non-blocking) hoặc chấp nhận 1 lần/vòng + backlog lớn |
| Tên file trong header | `FILE <size> <name>`: tên là **phần còn lại của dòng** (có thể có dấu cách); lấy `basename()`, loại `/` và `..` chống path traversal |
| `received_files/` | `mkdir("received_files", 0755)` trong server (không dùng `system()`/`popen` – chúng `fork` ngầm, có thể dính G3) |
| 10MB (M5) | Server trả Error ngay **ở header** nếu `size >= 10*1024*1024` (bộ chấm chỉ gửi header, không gửi thân – nếu đợi thân sẽ treo). Client: `st_size >= 10MB` → lỗi |
| File text hay nhị phân (M3/M4) | Quét byte thân file đã lưu: gặp `\0` hoặc ký tự điều khiển ngoài `\t\r\n` → coi nhị phân, không in nội dung |
| MD5 file | Rẻ nhất: ghi xong thì `fread` lại file đã lưu, băm một lượt (≤10MB). Khỏi cần MD5 streaming trong struct |
| Tránh tên hàm cấm | Cổng G2 quét regex `(?<![\w.>])poll\s*\(`: **đừng đặt hàm tên đúng `poll`/`clone`/`fork`**; `poll_clients(` thì an toàn |
| Client thoát | `EOF` ở menu hoặc ở prompt nhập → `Connection closed. Goodbye!`, `exit(0)`. Test sẽ treo nếu client đợi vô hạn khi stdin đóng |
| Client đọc 2 dòng phản hồi | Hai `send` của server có thể gộp 1 segment → client phải đọc theo dòng với bộ đệm tồn dư, đừng giả định 1 `recv` = 1 dòng |

### 🟢 Dễ: C1, C2, M2, M6, S6
Phần lớn là chuẩn bị tham số, kiểm tra ký tự, vòng gửi chunk 8KB. M6 qua tự động nếu luồng FILE đúng (ghi từng chunk, không giữ cả file trong RAM).

---

## 4. Tham chiếu slide Lec06 → code

Slide mô tả đúng khung cần dùng (trang 11–19):
- `client[FD_SETSIZE] = -1`; `checkfds` giữ tập gốc; mỗi vòng `readfds = checkfds`; `select(maxfd+1, &readfds, NULL, NULL, NULL)`.
- `FD_ISSET(listenfd)` → `accept` → nhét vào `client[i]`, cập nhật `maxfd`.
- Duyệt `client[i]`; sẵn sàng → xử lý; ngắt → `close`, `FD_CLR`, `client[i] = -1`.

**Điểm slide dừng lại ở "echo server" (`doSomething(); close(connfd);` – xử lý trọn vẹn rồi mới quay lại).** Đây chính là mô hình khiến S2/S3 hỏng. HW9 đòi mở rộng: thay `doSomething()` bằng "đọc những byte đang có, cập nhật state của client đó, quay lại `select`". Slide cũng gõ nhầm vài chỗ (`FD_CLEAR`, `recv(s1, buf2…)` ở ví dụ 2 – phải là `s2`), đừng chép nguyên.

Không cần dùng `writefds`/`exceptfds`: phản hồi nhỏ (≤ ~100 byte) nên `send()` trực tiếp. *Shortcut: không có hàng đợi ghi; chỉ sai khi client không bao giờ đọc phản hồi và đệm gửi đầy. Muốn chặt thì thêm `out[]` + `FD_SET(writefds)`, +40 dòng.*

---

## 5. Thứ tự làm đề xuất (giảm rủi ro)

1. `Makefile` + `md5.c` + khung `server` (select + accept) + `client` → qua C1, C2.
2. Server đọc chặn đơn giản → M1, M2, rồi M3–M6 (giao thức + lưu file). **Dừng lại, chạy `grade.py --only M1,M2,M3,M4,M5,M6`.** (~5.0 điểm)
3. Thêm `setvbuf`, `SIGPIPE`, backlog → S1, S5, S6, S7 (~7.5).
4. Viết lại phần xử lý thành struct `Client` + `feed()` không chặn → S2, S3, S4 (→ 10).
5. Dọn bộ nhớ: `free` struct/body khi ngắt, `fclose` file dở (xóa file dở nếu muốn), chạy `valgrind` cho GV chấm phần bộ nhớ.
6. Kiểm tra cổng: `grep -nE '\b(fork|vfork|clone|pthread_create|poll|ppoll|epoll_[a-z_0-9]*)\s*\(' *.c` phải trống, và có `select(`.

## 6. Rủi ro / chưa kiểm tra

- Số dòng là ước lượng; chưa biên dịch mã mẫu. Sai số ±20%.
- Giao thức suy ra từ `grade.py`. Nếu GV chấm tay bằng client khác của họ thì không dùng được — nhưng đề không nêu giao thức nào khác, nên giữ đúng như bộ chấm là lựa chọn an toàn nhất.
- Trọng số phần GV chấm thêm (chất lượng mã, bộ nhớ) không rõ.
- Mốc "8.0 nhờ S4 qua may" không chắc: S4 trong chế độ đọc chặn có thể qua hoặc trượt tùy thứ tự lập lịch.
