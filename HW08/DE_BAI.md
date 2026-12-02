# BÀI TẬP TUẦN 8 – IT4062: LẬP TRÌNH MẠNG

## Chat TCP đa luồng có đăng ký/đăng nhập và mã hóa đối xứng AES-256

**Hạn nộp:** cuối buổi học hiện tại. Nộp đúng hạn và sớm được cộng điểm theo quy định của GV.

**Ngôn ngữ:** C (chuẩn C99 trở lên), POSIX socket, pthread, OpenSSL (libcrypto).

---

## Mục lục

1. Mục tiêu và phạm vi
2. Môi trường, file được cung cấp
3. Giao thức
4. Yêu cầu phía Server
5. Yêu cầu phía Client
6. Bộ test và thang điểm
7. Yêu cầu nộp bài
8. Chấm tay và lưu ý kỹ thuật

---

## 1. Mục tiêu và phạm vi

Xây dựng ứng dụng chat văn bản và gửi ảnh giữa nhiều client thông qua một server TCP đa luồng:

- Server phục vụ đồng thời nhiều client, mỗi kết nối một luồng `pthread`.
- Client đăng ký, đăng nhập, gửi tin nhắn văn bản và gửi file ảnh cho client khác.
- Dữ liệu trên đường truyền được mã hóa bằng AES-256-CBC (mật mã khóa đối xứng).
- Thông tin tài khoản lưu trong file `account.txt` trên server.
- Đồng bộ giữa các luồng bằng **mutex**.
- Tạo từ 3 đến 5 client để kiểm thử.

Điều **không** nằm trong phạm vi: giao diện đồ họa, lưu lịch sử tin nhắn, mã hóa đầu-cuối (server giữ chung khóa với mọi client), nhiều server.

---

## 2. Môi trường, file được cung cấp

### 2.1 Môi trường

- Linux (hoặc WSL2 trên Windows). Chương trình dùng `pthread` và POSIX socket.
- `gcc`, `make`.
- Thư viện OpenSSL dev: `sudo apt install libssl-dev`. Nếu thiếu, `make` sẽ báo `openssl/evp.h: No such file`.

### 2.2 File trong gói bài tập (`sinh_vien/`)

| File | Vai trò |
|---|---|
| `Makefile` | Biên dịch ra `server` và `client`. **Sinh viên được sửa**, nhưng phải giữ hai đích này. |
| `common.h` | Hằng số giao thức, mã lỗi, khai báo hàm. **Không sửa.** |
| `crypto.c` | Mã hóa AES-256-CBC, băm SHA-256, khóa dùng chung. **Đã hoàn thiện, không sửa.** |
| `net.c` | Gửi/nhận frame, tách dòng lệnh. **Đã hoàn thiện, không sửa.** |
| `server.c` | Khung server. Sinh viên hoàn thiện các hàm `TODO`. |
| `client.c` | Khung client. Sinh viên hoàn thiện các hàm `TODO`. |

Sinh viên có thể thêm file riêng nếu cần; bộ chấm chỉ cần `Makefile` ở thư mục gốc (hoặc một cấp thư mục con) và tạo được `server`, `client`.

---

## 3. Giao thức

### 3.1 Khung truyền (frame) và mã hóa

Mỗi frame trên TCP có cấu trúc:

| Trường | Kích thước | Ý nghĩa |
|---|---|---|
| `LEN` | 4 byte, big-endian | = 16 + độ dài ciphertext |
| `IV` | 16 byte | Vector khởi tạo, **ngẫu nhiên cho mỗi frame** |
| `CIPHERTEXT` | `LEN - 16` byte | AES-256-CBC, padding PKCS#7 |

- **Khóa:** chuỗi 32 byte `IT4062_HW8_AES256_KEY_DEMO_2026!`, đã có trong `crypto.c`. Mọi client và server dùng chung khóa này.
- **Bản rõ (plaintext) trước khi mã hóa:** `HEADER` + `\n` + `BODY`. `BODY` rỗng nếu lệnh không có dữ liệu kèm.
- `HEADER` là một dòng UTF-8, không chứa `\n`, dài tối đa **2048 byte**. Các trường trong `HEADER` phân cách nhau bằng **dấu cách** (0x20).
- Ràng buộc `LEN`: tối đa **12 MiB** (12 582 912 byte). Lớn hơn thì xem mục 4.3.

Các hàm `crypto_encrypt`, `crypto_decrypt`, `send_msg`, `recv_msg`, `split_msg` trong `crypto.c`/`net.c` đã làm sẵn toàn bộ phần này.

### 3.2 Lệnh từ client gửi lên server

| Lệnh | Cú pháp (trong HEADER) | BODY | Yêu cầu đăng nhập |
|---|---|---|---|
| Đăng ký | `REGISTER <user> <pass>` | rỗng | Không (phải chưa đăng nhập) |
| Đăng nhập | `LOGIN <user> <pass>` | rỗng | Không (phải chưa đăng nhập) |
| Danh sách online | `LIST` | rỗng | Có |
| Tin nhắn | `MSG <user_nhận> <nội_dung>` | rỗng | Có |
| Gửi file | `FILE <user_nhận> <tên_file> <size>` | dữ liệu file, đúng `size` byte | Có |
| Thoát | `QUIT` | rỗng | Không |

Ràng buộc tham số:

- `user`: 3 đến 20 ký tự, chỉ gồm chữ cái không dấu, chữ số và `_` (`[A-Za-z0-9_]`).
- `pass`: 3 đến 32 byte, không chứa dấu cách.
- `nội_dung`: phần còn lại của dòng sau `<user_nhận> `, có thể chứa dấu cách và UTF-8, dài 1 đến 1024 byte.
- `tên_file`: 1 đến 128 byte, không chứa `/` hoặc `\`.
- `size`: số nguyên thập phân, từ 1 đến 10 MiB (10 485 760 byte).

### 3.3 Phản hồi từ server gửi cho người yêu cầu

Mỗi lệnh nhận đúng **một** phản hồi, có một trong hai dạng:

- `OK <thông điệp>` khi thành công.
- `ERR <mã> <thông điệp>` khi lỗi.

Quy định nội dung phản hồi:

- `REGISTER`, `LOGIN`: `OK <thông điệp tự do>`.
- `LIST`: đúng dạng `OK USERS <u1> <u2> ...`, liệt kê **mọi** user đang online, kể cả chính mình, cách nhau bằng một dấu cách.
- `MSG`, `FILE` thành công: đúng `OK SENT`.
- `QUIT`: đúng `OK BYE`, sau đó server đóng kết nối.

Bảng mã lỗi:

| Mã | Khi nào |
|---|---|
| 400 | Sai cú pháp, sai tham số, thiếu `\n`, dòng lệnh quá dài, nội dung rỗng hoặc quá dài, size sai, frame không giải mã được |
| 401 | LOGIN: sai mật khẩu hoặc tài khoản không tồn tại (không tiết lộ việc nào trong hai việc) |
| 403 | Lệnh cần đăng nhập mà chưa đăng nhập; hoặc REGISTER/LOGIN khi kết nối này đã đăng nhập |
| 404 | MSG/FILE: người nhận không online |
| 409 | REGISTER: username đã tồn tại; LOGIN: user đang online ở kết nối khác |
| 413 | FILE: size vượt 10 MiB; hoặc LEN của frame vượt 12 MiB |
| 500 | Lỗi hệ thống (không ghi được file, hết chỗ online, ...) |

### 3.4 Tin chuyển tiếp từ server gửi cho người nhận

Đây không phải phản hồi cho lệnh, mà là tin được server đẩy tới người nhận:

- Tin văn bản: `MSG <người_gửi> <nội_dung>`, BODY rỗng.
- File: `FILE <người_gửi> <tên_file> <size>` với BODY là đúng `size` byte dữ liệu gốc.

Nội dung và tên file được giữ nguyên từ người gửi. Người nhận không nhận thêm `OK` nào.

---

## 4. Yêu cầu phía Server

### 4.1 Khởi động và tham số

- Cú pháp: `./server PortNumber`, ví dụ `./server 5500`.
- Thiếu tham số, thừa tham số, hoặc cổng không phải số nguyên trong `1..65535`: in hướng dẫn ra `stderr` và **thoát với mã khác 0**.
- Cổng đã bị chiếm: thoát với mã khác 0 (in lỗi, không treo).
- Lắng nghe trên mọi địa chỉ (`INADDR_ANY`). In một dòng `Server dang lang nghe tren cong <port>` ra `stdout` khi sẵn sàng.
- File `account.txt` nằm ở **thư mục làm việc hiện hành** khi chạy server. Được tạo khi có REGISTER đầu tiên.

### 4.2 Đa luồng và đồng bộ

- Mỗi kết nối được chấp nhận bằng `accept()` rồi giao cho một luồng `pthread_create()` riêng. Luồng nên là detached.
- Phải có một **mutex** bảo vệ đồng thời: (a) danh sách user đang online, và (b) việc đọc/ghi `account.txt`. Một mutex chung cho cả hai là đủ.
- Mỗi socket phải có một **mutex ghi riêng**. Lý do: luồng A chuyển tiếp tin cho B trong khi luồng B đang gửi phản hồi cho chính nó; nếu không khóa, hai frame sẽ xen kẽ và làm hỏng dữ liệu.
- Không giữ mutex khi chờ I/O không giới hạn (ví dụ `recv`). Giữ khi gửi một frame ngắn là chấp nhận được.

### 4.3 Xử lý frame

- Đọc `LEN`. Nếu `LEN > 12 MiB`: trả `ERR 413` rồi **đóng kết nối ngay, không đọc phần thân**.
- Đọc đủ `LEN` byte. Nếu giải mã thất bại (độ dài không hợp lệ hoặc padding sai): trả `ERR 400`, **giữ kết nối** và tiếp tục nhận frame sau.
- Tách `HEADER` và `BODY` tại `\n` đầu tiên. Không có `\n` hoặc `HEADER` > 2048 byte: `ERR 400`.
- Lệnh không có trong bảng 3.2 hoặc `HEADER` rỗng: `ERR 400`.
- Tên lệnh phân biệt hoa thường: `login` không hợp lệ, phải là `LOGIN`.

### 4.4 Thứ tự kiểm tra cho từng lệnh

Mỗi lệnh kiểm tra theo đúng thứ tự sau; dừng ở lỗi đầu tiên gặp phải:

**REGISTER**
1. Kết nối đã đăng nhập → `403`.
2. Sai số lượng tham số, user hoặc pass không hợp lệ → `400`.
3. Khóa mutex, username đã có trong `account.txt` → `409`.
4. Ghi dòng `<user> <sha256_hex(pass)>` vào cuối `account.txt` → `OK`.

**LOGIN**
1. Kết nối đã đăng nhập → `403`.
2. Sai số lượng tham số hoặc user/pass không hợp lệ → `400`.
3. Không có user, hoặc hash không khớp → `401`.
4. User đang online ở kết nối khác → `409`.
5. Gắn user với kết nối này, thêm vào danh sách online → `OK`.

**LIST**
1. Chưa đăng nhập → `403`.
2. Trả `OK USERS ...` gồm mọi user đang online.

**MSG**
1. Chưa đăng nhập → `403`.
2. Sai cú pháp hoặc tên người nhận không đúng định dạng → `400`.
3. Nội dung rỗng hoặc dài hơn 1024 byte → `400`.
4. Người nhận không online → `404`.
5. Gửi `MSG <người_gửi> <nội_dung>` cho người nhận, rồi trả `OK SENT`.

**FILE**
1. Chưa đăng nhập → `403`.
2. Sai cú pháp, tên file không hợp lệ, `size` không phải số hoặc bằng `0` → `400`.
3. `size > 10 MiB` → `413`.
4. Số byte BODY thực tế khác `size` → `400`.
5. Người nhận không online → `404`.
6. Gửi `FILE <người_gửi> <tên_file> <size>` kèm BODY cho người nhận, rồi trả `OK SENT`.

**QUIT**
- Trả `OK BYE` rồi đóng kết nối.

### 4.5 Ngắt kết nối

- Client có thể đóng socket bất kỳ lúc nào: QUIT, tắt chương trình, mất mạng, hoặc đóng giữa chừng một frame.
- Khi kết nối kết thúc, server phải: gỡ user khỏi danh sách online, đóng socket, giải phóng bộ nhớ của luồng. **Server không được thoát hay treo** vì một client lỗi.
- Ghi vào một socket đã bị đóng không được làm server thoát (xem mục 8, SIGPIPE).

### 4.6 Tóm tắt ngoại lệ phía server

| Tình huống | Hành vi bắt buộc |
|---|---|
| Thiếu hoặc sai tham số dòng lệnh | Thông báo, thoát mã ≠ 0 |
| Cổng đã bị chiếm | Thông báo, thoát mã ≠ 0 |
| Lệnh gửi trước khi đăng nhập | `ERR 403` |
| Đăng nhập lần hai trên cùng kết nối | `ERR 403` |
| Hai kết nối cùng LOGIN một user | Kết nối thứ hai nhận `ERR 409` |
| REGISTER trùng user | `ERR 409`, không ghi thêm dòng |
| Đăng ký đồng thời cùng một username | Đúng một `OK`, các kết nối còn lại `ERR 409` |
| LOGIN sai mật khẩu hoặc không có user | `ERR 401` |
| Gửi cho người không online | `ERR 404` |
| Frame > 12 MiB | `ERR 413`, đóng kết nối |
| Frame không giải mã được | `ERR 400`, giữ kết nối |
| File khai báo size không khớp dữ liệu | `ERR 400`, không chuyển tiếp |
| File > 10 MiB | `ERR 413`, không chuyển tiếp |
| Client ngắt đột ngột giữa frame | Server sống, gỡ user khỏi online |

---

## 5. Yêu cầu phía Client

### 5.1 Tham số và kết nối

- Cú pháp: `./client IPAddress PortNumber`, ví dụ `./client 127.0.0.1 5500`.
- Thiếu tham số: in hướng dẫn, thoát mã ≠ 0.
- IP không phải IPv4 hợp lệ hoặc cổng ngoài `1..65535`: in `[ERR] ...`, thoát mã ≠ 0.
- Không kết nối được: in `[ERR] Khong ket noi duoc toi <ip>:<port>`, thoát mã ≠ 0, **không treo**.
- Kết nối được: in `[INFO] Da ket noi toi <ip>:<port>`.

### 5.2 Lệnh nhập từ bàn phím (stdin)

Client đọc từng dòng từ `stdin`. Dòng rỗng bị bỏ qua. Mọi lệnh bắt đầu bằng `/`:

| Lệnh | Hành vi |
|---|---|
| `/register <user> <pass>` | Gửi `REGISTER` |
| `/login <user> <pass>` | Gửi `LOGIN` |
| `/list` | Gửi `LIST` |
| `/msg <user> <nội dung>` | Gửi `MSG`; nội dung có thể chứa dấu cách |
| `/file <user> <đường_dẫn>` | Đọc file ảnh cục bộ và gửi `FILE` |
| `/quit` | Thoát chương trình với mã 0 |

Kiểm tra cục bộ, **không gửi gì lên server** và in `[ERR] ...` khi:

- Dòng không bắt đầu bằng `/`, hoặc lệnh không tồn tại, hoặc thiếu/thừa tham số.
- `/msg` có nội dung rỗng hoặc dài hơn 1024 byte.
- `/file`: đuôi không thuộc `png`, `jpg`, `jpeg`, `gif`, `bmp` (không phân biệt hoa thường); không mở được file; file rỗng; file lớn hơn 10 MiB; tên file (phần sau dấu `/` cuối cùng) dài hơn 128 byte.

Đường dẫn file trong `/file` không chứa dấu cách. Đường dẫn tương đối tính theo thư mục làm việc của client.

### 5.3 Định dạng đầu ra (bắt buộc)

Bộ chấm dựa trực tiếp vào các định dạng này, nên phải đúng từng ký tự:

| Tình huống | Dòng in ra |
|---|---|
| Server trả `OK <msg>` | `[OK] <msg>` (bỏ tiền tố `OK `) |
| Server trả `ERR <code> <msg>` | `[ERR <code>] <msg>` |
| Lỗi cục bộ của client | `[ERR] <mô tả>` (không có mã số) |
| Nhận tin văn bản `MSG <A> <nd>` | `[MSG] <A>: <nd>` |
| Nhận file `FILE <A> <tên> <size>` | `[FILE] <A>: <tên> (<size> bytes) -> downloads/<A>_<tên>` |
| Mất kết nối tới server | `[ERR] Mat ket noi toi server`, rồi thoát mã 1 |

**Lưu ý quan trọng:** khi bị chấm tự động, stdout là pipe. Phải gọi `fflush(stdout)` (hoặc `setvbuf(stdout, NULL, _IONBF, 0)`) sau mỗi dòng in ra, nếu không bộ chấm sẽ không thấy kết quả.

### 5.4 Nhận file

- Thư mục `downloads/` được tạo trong thư mục làm việc của client nếu chưa có.
- File lưu tại `downloads/<người_gửi>_<tên_file>`, ghi đúng từng byte.
- Client từ chối tên người gửi hoặc tên file có `/` hoặc `\` (bảo vệ chống ghi ra ngoài thư mục).

### 5.5 Đồng bộ và luồng

- Client có ít nhất hai luồng: luồng chính đọc `stdin` và gửi lệnh; luồng nhận đọc frame từ server và in ra.
- Việc ghi lên socket và việc in ra màn hình đều phải được khóa mutex, vì hai luồng cùng dùng chung.

---

## 6. Bộ test và thang điểm

Tổng điểm tự động: **10**. Mỗi test đạt thì được đủ điểm, không đạt thì 0 điểm. Mục "Kiểm tra" cho biết bộ chấm đưa vào gì và kỳ vọng nhận được gì.

| Mã | Điểm | Nội dung | Kiểm tra |
|---|---|---|---|
| A1 | 0.50 | Biên dịch | `make` thành công và tạo đủ `./server` và `./client` |
| B1 | 0.25 | Tham số server | `./server` không tham số; `./server 99999`; `./server abc` đều thoát mã ≠ 0, không treo |
| B2 | 0.25 | Tham số client | `./client` không tham số thoát mã ≠ 0; `./client 127.0.0.1 <cổng đóng>` thoát mã ≠ 0 trong 5 giây |
| C1 | 0.30 | REGISTER hợp lệ | `REGISTER alice secret123` → `OK`; `account.txt` có dòng `alice sha256("secret123")` |
| C2 | 0.25 | REGISTER trùng | Đăng ký `alice` lần hai → `ERR 409`; `account.txt` vẫn 1 dòng |
| C3 | 0.30 | LOGIN | Sai mật khẩu → `ERR 401`; user không tồn tại → `ERR 401`; đúng → `OK` |
| C4 | 0.25 | Chưa đăng nhập | `LIST`, `MSG`, `FILE` trước khi đăng nhập → `ERR 403` |
| C5 | 0.20 | Sai cú pháp | `REGISTER ab secret1`; `REGISTER bad-name secret1`; `REGISTER carol`; `REGISTER carol pw`; `REGISTER carol pw12345 extra`; user 25 ký tự; `LOGIN`; `FOO bar` → đều `ERR 400`; không ghi `account.txt` |
| C6 | 0.20 | Một phiên mỗi user | Kết nối 1 đăng nhập; kết nối 2 `LOGIN` cùng user → `ERR 409`; kết nối 1 `QUIT`; kết nối 2 `LOGIN` lại → `OK` (trong vòng 3 giây) |
| D1 | 0.75 | Đua tranh đăng ký | 50 vòng; mỗi vòng 10 kết nối đồng thời `REGISTER` cùng một username → đúng 1 `OK` + 9 `ERR 409`; cuối cùng `account.txt` có đúng 50 dòng |
| D2 | 0.75 | 5 client đồng thời | 5 user đăng ký/đăng nhập song song; `LIST` của mỗi người thấy đủ 5 user; mỗi người gửi tin cho người kế tiếp (vòng tròn), và mỗi người nhận đúng tin của người trước |
| E1 | 1.00 | Chat văn bản | `MSG bob Xin chào Bob! 123 abc` → người gửi nhận `OK SENT`; bob nhận đúng `MSG alice Xin chào Bob! 123 abc` |
| E2 | 0.50 | 100 tin liên tiếp | `msg-0000` đến `msg-0099` gửi lần lượt; bob nhận đủ 100 tin, đúng thứ tự, không trùng |
| F1 | 0.60 | Mã hóa | Gửi `MSG bob BI_MAT_<số>`: chuỗi `BI_MAT_` không xuất hiện trong frame truyền đi; giải mã được bằng khóa chung; gửi lại cùng nội dung cho frame có bản mã khác (IV ngẫu nhiên); phản hồi gửi cho người gửi cũng không phải bản rõ |
| F2 | 0.40 | Frame sai | Gửi `LEN = 12 MiB + 1` → `ERR 413` hoặc đóng kết nối (không treo); gửi 48 byte ngẫu nhiên làm ciphertext → `ERR 400` hoặc đóng; server vẫn đăng ký được user mới |
| G1 | 1.00 | Gửi ảnh nhị phân | `FILE bob anh.png 307200` với 300 KB dữ liệu ngẫu nhiên → người gửi `OK`; bob nhận đúng header `FILE alice anh.png 307200` và đúng từng byte |
| G2 | 0.25 | Size sai | `FILE bob a.png 100` với 50 byte → `ERR 400`; `FILE bob a.png 0` → `ERR 400`; bob không nhận tin nào |
| G3 | 0.25 | File quá lớn | `FILE bob big.bin 10485761` (10 MiB + 1 byte) → `ERR 413`; bob không nhận tin nào |
| H1 | 0.50 | Ngắt đột ngột | Bob gửi nửa frame rồi ngắt (RST): `LIST` của alice không còn bob (trong 3 giây); `MSG bob` → `ERR 404`. Lặp với bob2 vừa đăng nhập rồi ngắt: 5 lần `MSG` tới bob2 đều cho `OK SENT` hoặc `ERR 404`; server vẫn sống; user mới đăng ký được |
| H2 | 0.50 | Dòng lệnh bất thường | Dòng không có `\n` (`LIST`); header rỗng; header không phải UTF-8 (`\xff\xfe\xfd`); `MSG` với header > 2048 byte; `MSG` với nội dung 1025 byte → đều `ERR 400`; server vẫn chạy |
| I1 | 0.30 | Client: lệnh cơ bản | `/register alice pw12345` → `[OK] ...`; `/login` → `[OK] ...`; `/list` → `[OK] USERS ... alice`; `/msg nobody hi` → `[ERR 404] ...`; `/login` lần hai → `[ERR 403] ...`; `/abc` → `[ERR] ...`; `/quit` → thoát mã 0 |
| I2 | 0.35 | Client: chat hai chiều | Alice `/msg bob Xin chao bob 123` → bob in `[MSG] alice: Xin chao bob 123`; bob `/msg alice hi back` → alice in `[MSG] bob: hi back` |
| I3 | 0.35 | Client: gửi ảnh | Alice `/file bob anh.png` (200 KB) → bob in `[FILE] alice: anh.png (204800 bytes) -> downloads/alice_anh.png` và file `downloads/alice_anh.png` giống hệt; alice `/file bob notes.txt` → `[ERR] ...` cục bộ |

**Tổng:** 0.50 + 0.50 + 1.50 + 1.50 + 1.50 + 1.00 + 1.50 + 1.00 + 1.00 = **10.00**.

---

## 7. Yêu cầu nộp bài

1. Viết mã nguồn trong thư mục bài làm, có `Makefile` ở gốc. Khi gõ `make`, phải tạo đủ hai file thực thi `server` và `client`.
2. Đóng gói **tất cả file mã nguồn (`.c`, `.h`) và `Makefile`** vào một file zip, đặt tên theo định dạng:

   ```
   HotenSV_MSSV_HW8.zip
   ```

   Ví dụ: `NguyenVanA_20161234_HW8.zip`.

3. Không cần nộp `server`, `client`, `*.o`, `account.txt`, thư mục `downloads/`.
4. Nộp theo quy định của lớp, đúng hạn.

Trước khi nộp, hãy tự chấm bằng bộ chấm đi kèm (`HW8_TuChamDiem.zip`, xem `HUONG_DAN_TU_CHAM.md`):

```bash
python3 grade.py --zip NguyenVanA_20161234_HW8.zip
```

---

## 8. Chấm tay và lưu ý kỹ thuật

### 8.1 GV chấm tay (ngoài điểm tự động)

Bộ chấm chỉ kiểm tra hành vi bên ngoài. Các tiêu chí sau GV kiểm tra trong mã nguồn:

- Mọi truy cập danh sách online và `account.txt` đều nằm trong mutex. Mọi lần ghi lên socket đều nằm trong mutex của socket đó.
- Server có bỏ qua `SIGPIPE` (`signal(SIGPIPE, SIG_IGN)`) hoặc dùng `MSG_NOSIGNAL` khi gửi. Đây là điều kiện để server không chết khi ghi vào socket đã đóng.
- Không rò rỉ bộ nhớ (`free` đủ cho mỗi frame), không rò rỉ socket hay mutex khi luồng kết thúc.
- Không có race condition rõ ràng, không dùng biến toàn cục không khóa.
- Mã nguồn có chú thích, đặt tên rõ ràng, trình bày gọn gàng.

### 8.2 Lưu ý kỹ thuật

- **libssl-dev:** cần để biên dịch `crypto.c`. Trên Ubuntu/Debian: `sudo apt install libssl-dev`.
- **Flush stdout:** client phải `fflush` sau mỗi dòng in ra (xem mục 5.3).
- **Byte, không phải ký tự:** độ dài `MSG`, tên file và `size` tính bằng byte. Tiếng Việt UTF-8 chiếm nhiều byte hơn ký tự.
- **Đọc đủ dữ liệu:** `recv` có thể trả về ít byte hơn yêu cầu. Dùng `recv_all`/`send_all` đã cung cấp, không tự viết lại một cách thiếu sót.
- **SIGPIPE:** ghi vào socket đã đóng sẽ gửi `SIGPIPE`, mặc định làm chương trình chết. Phải bỏ qua tín hiệu này (đã có trong khung `server.c` và `client.c`).
- **Thứ tự khóa:** nếu giữ hai mutex cùng lúc, luôn khóa theo cùng một thứ tự (ví dụ `g_lock` trước, `wlock` sau) để tránh deadlock.
- **Gỡ phiên:** khi kết nối kết thúc, phải gỡ user khỏi danh sách online trước khi giải phóng `conn_t`. Nếu không, luồng khác có thể chuyển tiếp tin tới con trỏ đã giải phóng.
