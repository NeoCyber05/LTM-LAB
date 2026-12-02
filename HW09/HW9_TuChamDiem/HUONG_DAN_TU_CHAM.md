# Hướng dẫn tự chấm HW9 (IT4062 – TCP + select)

Yêu cầu: Linux/WSL2, `python3` ≥ 3.8, `gcc`, `make`. Không cần cài thêm gói nào.

```bash
python3 grade.py --zip NguyenVanA_20161234_HW9.zip   # chấm file sẽ nộp (khuyến nghị)
python3 grade.py --dir ../bai_lam                    # chấm thư mục có Makefile
python3 grade.py --dir ../bai_lam --only S2,S3       # chỉ chạy vài test để debug
```
Bộ chấm chạy trên bản sao; bài gốc không bị sửa. Bài đúng chạy khoảng 10 giây.

## Cổng multiplexing (vi phạm = 0 điểm)
- **G1/G2**: quét `*.c` (bỏ qua chú thích và chuỗi): phải có `select(`/`pselect(`, không có `fork`, `vfork`, `clone`, `pthread_create`, `poll`, `ppoll`, `epoll_*`.
- **G3**: mở 20 kết nối rồi đọc `/proc/<pid>`: server phải có đúng 1 luồng và 0 tiến trình con.

## Lỗi thường gặp
| Triệu chứng | Nguyên nhân |
|---|---|
| S2/S3/S4/S6/S7 báo "quá 5s mà server chưa trả lời" | Server vẫn chặn: dùng `recv_all`/`recv_line`, hoặc phục vụ từng client đến hết mới quay lại `select` |
| S1 file bị trộn nội dung | Dùng chung bộ đệm giữa các client; mỗi client phải có `body`, `got`, `need` riêng |
| S7 yêu cầu dính nhau mất yêu cầu thứ hai | Sau khi xử lý xong một yêu cầu trong `feed()` không xử lý tiếp phần byte còn lại |
| S5 server chết | `SIGPIPE` chưa bỏ qua; dùng client đã bị `free` |
| S6 một số kết nối bị từ chối | `listen()` backlog quá nhỏ; chỉ `accept()` một kết nối mỗi vòng select |
| M5 client treo khi server đóng kết nối | Đóng socket trước khi gửi hết `Error...` (cần `closing` + xả bộ đệm rồi mới `close`) |
| G3 báo nhiều luồng/tiến trình con | Còn dùng `fork`/`pthread` |

Bộ chấm chỉ kiểm tra hành vi; GV chấm thêm chất lượng mã nguồn và quản lý bộ nhớ. Nếu nghi bộ chấm sai, gửi GV dòng `->` kèm kết quả.
