# HƯỚNG DẪN TỰ CHẤM ĐIỂM BÀI TẬP HW5 (IT4062 - LẬP TRÌNH MẠNG)

Gói công cụ này giúp sinh viên tự kiểm thử bài tập HW5 (ứng dụng mạng UDP Socket Đăng nhập, Quản lý tài khoản & Mã hóa mật khẩu SHA-256) trước khi nộp bài.

> **Lưu ý:** Gói tự chấm điểm **chỉ chứa file thực thi mẫu (`server_sample`, `client_sample`)**, **không chứa mã nguồn** (`.c`, `.h`, `Makefile`) nhằm đảm bảo tính toàn vẹn và tính công bằng học thuật. Sinh viên sử dụng gói này để tự đối chiếu và kiểm tra bài làm của mình.

---

## 1. Thành phần trong gói tự chấm
- `grade_hw5.sh`: Script bash tự động kiểm thử và chấm điểm theo thang điểm 10.0.
- `test_hw5.py`: Bộ kiểm thử tự động toàn diện bằng Python (sử dụng sockets và IPC subprocess).
- `server_sample` & `client_sample`: File thực thi mẫu chuẩn của đề bài để đối chiếu.
- `account.txt`: File cơ sở dữ liệu tài khoản ban đầu theo mẫu của đề bài.
- `sample_input.txt` & `sample_output.txt`: Dữ liệu đầu vào và kết quả đầu ra mẫu đối chiếu theo kịch bản đề bài.
- `HUONG_DAN_TU_CHAM.md`: Tài liệu hướng dẫn sử dụng công cụ chấm.
- `README.md`: Tài liệu mô tả kỹ thuật và kiến trúc hệ thống.

---

## 2. Cách sử dụng

### Cách 1: Tự động chấm bài làm trong thư mục hiện tại (Khuyên dùng)
Đặt file zip bài làm (`*_HW5.zip`) hoặc file thực thi/mã nguồn của bạn vào thư mục công cụ chấm:
```bash
chmod +x grade_hw5.sh
./grade_hw5.sh
```

### Cách 2: Chấm file zip nộp bài của bạn (Kiểm tra trước khi nộp lên hệ thống)
```bash
./grade_hw5.sh NguyenVanA_20161234_HW5.zip
```

### Cách 3: Chấm trực tiếp 2 file thực thi bài làm của bạn
```bash
./grade_hw5.sh ./server ./client
```

### Cách 4: Chấm đối chiếu file thực thi mẫu chuẩn có sẵn trong gói
```bash
./grade_hw5.sh ./server_sample ./client_sample
```

### Cách 5: Chạy bộ kiểm thử chuyên sâu bằng Python
```bash
chmod +x test_hw5.py
python3 test_hw5.py
```

### Cách 6: Chạy thử nghiệm thủ công với file mẫu và Sample Input / Output
```bash
# Terminal 1: Khởi động server mẫu ở cổng 5500
./server_sample 5500

# Terminal 2: Chạy client mẫu với sample_input.txt
./client_sample 127.0.0.1 5500 < sample_input.txt
```

---

## 3. Thang điểm đánh giá (Tổng 10.0 điểm)

| Thành phần | Điểm | Tiêu chí đánh giá |
| :--- | :---: | :--- |
| **Makefile & Cấu trúc** | **1.5đ** | Makefile biên dịch ra đúng 2 file `server` và `client` không có cảnh báo/lỗi (`-Wall -Wextra`). Target `make clean` dọn dẹp sạch sẽ. |
| **Test 1: Tham số dòng lệnh** | **1.0đ** | Xử lý đúng số lượng tham số, kiểm tra cổng hợp lệ (1-65535) và địa chỉ IPv4 hợp lệ. Thoát với mã lỗi khác 0 khi tham số sai. |
| **Test 2: Kịch bản xác thực** | **2.0đ** | Đăng nhập đúng báo `OK`. Đăng nhập sai báo `Not OK`. Nhập sai liên tiếp 3 lần báo `Account is blocked` và tự động cập nhật `status = 0` vào file `account.txt`. Đăng nhập tài khoản bị block/chưa activate báo `Account not ready`. |
| **Test 3: Mã hóa SHA-256 & Bắt lỗi** | **2.0đ** | Sau đăng nhập: Encode chuỗi chữ/số thành mã hash SHA-256 hex 64 ký tự viết thường (`1a2b3cd`, `123`, `abcd`). Chuỗi chứa ký tự đặc biệt hoặc dấu cách (`Ab15CD$`) lập tức báo `Error`. |
| **Test 4: Kịch bản Client - Server** | **1.5đ** | Client và Server giao tiếp hoàn chỉnh, hiển thị 2 dòng nhập `username:` và `password:`, xác thực `OK`, mã hash SHA-256 và kết thúc khi nhập `bye` với thông báo `Goodbye <username>`. |
| **Test 5: Thoát với xâu rỗng** | **1.0đ** | Khi người dùng nhập xâu rỗng (Enter), Client gửi ngắt phiên, nhận thông báo `Goodbye <username>` và thoát sạch sẽ (returncode 0). |
| **Test 6: Đa Client đồng thời** | **1.0đ** | Server phục vụ đồng thời nhiều Client cùng một lúc qua UDP socket; mỗi Client duy trì phiên độc lập không bị lẫn lộn dữ liệu hay xung đột trạng thái. |

> **Lưu ý**: Đạt từ **9.0 / 10.0** trở lên là bài làm đạt chất lượng xuất sắc, sẵn sàng nộp bài theo quy định môn học.
