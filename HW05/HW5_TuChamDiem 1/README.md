# BÀI TẬP TUẦN 5 – IT4062: LẬP TRÌNH MẠNG
## Ứng Dụng UDP Socket Xác Thực Người Dùng & Mã Hóa Mật Khẩu SHA-256

---

## 1. Giới thiệu tổng quan
Bài tập tuần 5 yêu cầu xây dựng ứng dụng mạng mô hình Client - Server sử dụng giao thức **UDP Socket** (giao thức phi kết nối - connectionless). 
Hệ thống cho phép:
1. **Quản lý phiên xác thực người dùng** dựa trên cơ sở dữ liệu file `account.txt`.
2. **Kiểm tra trạng thái tài khoản**: Hoạt động (`status = 1`), Bị khóa hoặc Chưa kích hoạt (`status = 0`).
3. **Bảo vệ tài khoản**: Tự động khóa tài khoản và cập nhật trạng thái về `0` trong file `account.txt` khi người dùng nhập sai mật khẩu 3 lần liên tiếp.
4. **Mã hóa chuỗi (Password Encoder)**: Sau khi đăng nhập thành công, người dùng có thể gửi các chuỗi ký tự mật khẩu mới để Server mã hóa thành mã băm **SHA-256** (64 ký tự thập lục phân viết thường).
5. **Kiểm tra tính hợp lệ**: Chuỗi chỉ được chứa các ký tự chữ cái và chữ số (alphanumeric). Nếu chứa ký tự đặc biệt, dấu cách... hệ thống phản hồi `Error`.
6. **Thoát an toàn**: Kết thúc phiên làm việc khi người dùng nhập xâu rỗng hoặc chuỗi `bye`, Server phản hồi `Goodbye <username>`.

---

## 2. Cấu trúc thư mục bài tập

```
HW5/
├── Makefile                     # File cấu hình biên dịch (make all, make clean)
├── account.h / account.c        # Quản lý danh sách tài khoản & Đọc/ghi account.txt
├── sha256.h / sha256.c          # Module băm SHA-256 chuẩn FIPS 180-2 thuần C (không cần libssl)
├── protocol.h / protocol.c      # Giao thức mạng, hằng số thông điệp & tiện ích kiểm tra xâu
├── server.c                     # Mã nguồn UDP Server quản lý phiên & xử lý nghiệp vụ
├── client.c                     # Mã nguồn UDP Client giao tiếp với người dùng
├── account.txt                  # Cơ sở dữ liệu tài khoản mẫu
├── sample_input.txt             # Đầu vào mẫu kịch bản đề bài
├── sample_output.txt            # Đầu ra mẫu kịch bản đề bài
├── test_hw5.py                  # Bộ kiểm thử tự động toàn diện bằng Python
├── grade_hw5.sh                 # Script bash chấm điểm tự động thang 10.0
├── HUONG_DAN_TU_CHAM.md         # Hướng dẫn sinh viên tự kiểm thử
└── README.md                    # Tài liệu kỹ thuật chi tiết
```

---

## 3. Kiến trúc kỹ thuật và Máy trạng thái (FSM)

### 3.1. Quản lý phiên qua UDP (Connectionless Session Management)
Vì UDP là giao thức không hướng kết nối, Server nhận diện từng Client thông qua bộ định danh `(IP, Port)` lưu trong cấu trúc `struct sockaddr_in`.
Server duy trì máy trạng thái hữu hạn (FSM) cho từng phiên:

```
                  +--------------------------------+
                  |       SESSION_WAIT_USER        | <---+
                  +--------------------------------+     |
                                  |                      |
                    Nhận username | Gửi "Insert password" | Sai pass >= 3: "Account is blocked"
                                  v                      | Hoặc status = 0: "Account not ready"
                  +--------------------------------+     |
                  |       SESSION_WAIT_PASS        | ----+
                  +--------------------------------+
                                  |
                                  | Đúng pass & status = 1: Gửi "OK"
                                  v
                  +--------------------------------+
                  |       SESSION_LOGGED_IN        |
                  +--------------------------------+
                                  |
               Nhập chuỗi rỗng / bye: Gửi "Goodbye <user>"
                                  v
                             (Đăng xuất)
```

### 3.2. Thuật toán mã hóa SHA-256 thuần C
- Module `sha256.c` được thiết kế theo tiêu chuẩn mật mã học FIPS 180-2.
- **Ưu điểm vượt trội**: Không phụ thuộc vào thư viện bên ngoài OpenSSL (`-lcrypto`), giúp mã nguồn có thể biên dịch và chạy thành công trên mọi hệ điều hành Linux/macOS mà không lo thiếu thư viện khi chấm điểm.

---

## 4. Định dạng dữ liệu

### File `account.txt`
Mỗi dòng đại diện cho một tài khoản gồm 3 trường cách nhau bởi dấu cách:
```
<username> <password> <status>
```
Trong đó:
- `status = 1`: Đang hoạt động (Active).
- `status = 0`: Bị khóa hoặc Chưa kích hoạt (Blocked / Not ready).

Ví dụ mẫu:
```
hust hust123 1
soict soict123 0
admin admin123 1
guest guest123 1
```

---

## 5. Kịch bản kiểm thử mẫu (Scenario)

Khi Client khởi chạy, người dùng sẽ lần lượt nhập vào 2 dòng xác thực:
```text
username: <tên_đăng_nhập>
password: <mật_khẩu>
```

| Bước | Người dùng nhập (Input) | Phản hồi hệ thống (Output) | Ghi chú |
| :---: | :--- | :--- | :--- |
| **Trước đăng nhập** | | | |
| 1 | `username: hust`<br>`password: hust123` | `OK` | Đăng nhập thành công, tài khoản active (`status = 1`) |
| 2 | `username: hust`<br>`password: hust12` | `Not OK` | Sai mật khẩu lần 1 |
| 3 | `username: hust`<br>`password: Hust12` | `Account is blocked` | Sai liên tiếp lần 3 -> khóa tài khoản (`status = 0`) |
| 4 | `username: soict`<br>`password: Soict123` | `Account not ready` | Tài khoản có `status = 0` (chưa kích hoạt/bị khóa) |
| **Sau đăng nhập (user: hust)** | | | |
| 1 | `1a2b3cd` | `fdef822088214fe045b7bccaabe13faaffcb2e107f13c55bd22ba78bc1a87f20` | SHA-256 mã hóa xâu hợp lệ |
| 2 | `123` | `a665a45920422f9d417e4867efdc4fb8a04a1f3fff1fa07e998e86f7f7a27ae3` | SHA-256 chuỗi chữ số |
| 3 | `abcd` | `88d4266fd4e6338d13b845fcf289579d209c897823b9217da3e161936f031589` | SHA-256 chuỗi chữ cái |
| 4 | `Ab15CD$` | `Error` | Chứa ký tự không hợp lệ `$` |
| 5 | `bye` (hoặc Enter rỗng) | `Goodbye hust` | Đăng xuất và thoát an toàn |

---

## 6. Hướng dẫn biên dịch và sử dụng

### 6.1. Biên dịch
```bash
make clean
make all
```

### 6.2. Chạy ứng dụng
- **Phía Server**:
  ```bash
  ./server <PortNumber>
  # Ví dụ:
  ./server 5500
  ```
- **Phía Client**:
  ```bash
  ./client <IPAddress> <PortNumber>
  # Ví dụ:
  ./client 127.0.0.1 5500
  ```

### 6.3. Tự động chấm điểm
```bash
./grade_hw5.sh
```
Hoặc:
```bash
python3 test_hw5.py
```

---

## 7. Quy cách đóng gói nộp bài
Theo yêu cầu đề bài:
Đóng gói tất cả file mã nguồn và Makefile vào file zip có định dạng:
```bash
zip -r HotenSV_MSSV_HW5.zip Makefile *.c *.h account.txt
```
Ví dụ:
```bash
zip -r NguyenVanA_20161234_HW5.zip Makefile *.c *.h account.txt
```
