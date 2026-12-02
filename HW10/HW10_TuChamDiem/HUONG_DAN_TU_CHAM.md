# Hướng dẫn tự chấm HW10 (IT4062 – TCP + poll)

Yêu cầu: Linux/WSL2, `python3` ≥ 3.8, `gcc`, `make`. Không cần cài thêm gói nào.

```bash
python3 grade.py --zip NguyenVanA_20161234_HW10.zip   # chấm file sẽ nộp (khuyến nghị)
python3 grade.py --dir ../bai_lam                    # chấm thư mục có Makefile
python3 grade.py --dir ../bai_lam --only S2,S3       # chỉ chạy vài test để debug
```
Bộ chấm chạy trên bản sao; bài gốc không bị sửa. Bài đúng chạy khoảng 10 giây.

## Cổng `poll()` (vi phạm = 0 điểm)
- **G1** (bắt buộc): quét mã nguồn server (mọi `*.c` trừ `client.c`; bỏ qua chú thích, chuỗi và hằng ký tự): phải có lời gọi `poll(`. Không có thì **tổng điểm = 0**.
- **Lưu ý, không trừ điểm**: server có gọi `fork`, `pthread_create`, `select`, `epoll_*`…, hoặc khi chạy với 20 kết nối có nhiều hơn 1 luồng / có tiến trình con → in dòng `(lưu ý)` để GV tham khảo.

## Lỗi thường gặp
| Triệu chứng | Nguyên nhân |
|---|---|
| S2/S3/S4/S6/S7 báo "quá 5s mà server chưa trả lời" | Server vẫn chặn: dùng `recv_all`/`recv_line`, hoặc phục vụ từng client đến hết mới quay lại `poll` |
| S1 file bị trộn nội dung | Dùng chung bộ đệm giữa các client; mỗi client phải có `body`, `got`, `need` riêng |
| S7 yêu cầu dính nhau mất yêu cầu thứ hai | Sau khi xử lý xong một yêu cầu trong `feed()` không xử lý tiếp phần byte còn lại |
| S5 server chết | `SIGPIPE` chưa bỏ qua; dùng client đã bị `free` (xem dòng `g_cl[i] != c` ở mục dưới) |
| S5 "client không đọc phản hồi đã làm server bị chặn" | `send()` lặp đến khi gửi hết (kiểu `send_all`) trên socket non-blocking; phải để phần chưa gửi vào `c->out` và chờ `POLLOUT` |
| S7 "sau 'STR 0' server phải giữ kết nối" | Xâu rỗng bị xử lý như header sai (`fail()`); phải trả `Error` nhưng không đặt `closing` |
| S7 "header quá dài" | Không giới hạn độ dài khi gom header, hoặc không đóng kết nối sau khi báo lỗi |
| S6 một số kết nối bị từ chối | `listen()` backlog quá nhỏ; chỉ `accept()` một kết nối mỗi vòng poll |
| S7 không nhận được `Error...` trước khi bị đóng | Đóng socket trước khi gửi hết `Error...` (cần `closing` + xả bộ đệm rồi mới `close`) |
| G1 "không tìm thấy lời gọi poll()" | Server không gọi `poll()` (hoặc đặt code server trong file tên `client.c`) |
| M4 file 10 MB (10 000 000 byte) không gửi được | Giới hạn kích thước trong client/server nhỏ hơn 10 000 000 byte; bộ đệm nhận không đủ; hoặc client hết 60 giây (server đọc quá chậm, ví dụ `recv` từng byte) |

Bộ chấm chỉ kiểm tra hành vi; GV chấm thêm chất lượng mã nguồn và quản lý bộ nhớ. Nếu nghi bộ chấm sai, gửi GV dòng `->` kèm kết quả.

## Lỗi riêng của `poll()`
| Triệu chứng | Nguyên nhân |
|---|---|
| Server chiếm 100% CPU, không phục vụ | `POLLNVAL`/`POLLHUP` không được xử lý (lặp vô hạn trên fd đã đóng) |
| Bỏ sót client sau khi có client ngắt | Xóa phần tử khỏi mảng `pollfd` khi đang duyệt xuôi; duyệt ngược hoặc không tăng chỉ số |
| Lỗi ngẫu nhiên / crash khi client cuối mảng ngắt (thấy rõ khi build `-fsanitize=address`) | Chỉ kiểm tra `g_cl[i] != c` sau `read_client()`; phải là `i >= g_n \|\| g_cl[i] != c` |
| Client bị đứng khi gửi phản hồi lớn | Quên đặt `POLLOUT` khi `outlen > 0`, hoặc không bỏ `POLLOUT` khi đã gửi hết |
