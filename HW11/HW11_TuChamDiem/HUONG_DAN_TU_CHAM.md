# Hướng dẫn tự chấm HW11 (IT4062 – TCP non-blocking + select)

Yêu cầu: Linux/WSL2, `python3` ≥ 3.8, `gcc`, `make`.

```bash
python3 grade.py --zip NguyenVanA_20161234_HW11.zip   # chấm file sẽ nộp
python3 grade.py --dir ../bai_lam                    # chấm thư mục có Makefile
python3 grade.py --dir ../bai_lam --only N1,N5       # chỉ chạy vài test
```
**Chấm HW9 đạt trước đã.** Nếu M1, M2, N3 rớt thì lỗi thường nằm ở phần nhận dữ liệu của HW9.

Chạy trên bản sao, không sửa bài làm. Bài đúng chạy khoảng 15 giây.

| Triệu chứng | Nguyên nhân thường gặp |
|---|---|
| Cổng: "socket còn ở chế độ blocking" | Chưa đặt non-blocking cho socket do `accept` trả về |
| Server thoát, "Connection refused" ở mọi test | Quên `FD_CLR` sau `close`: `select` báo `EBADF` |
| N1 "chỉ accept tối đa 1" | Mỗi lượt `select` chỉ gọi `accept` một lần |
| N2 "dừng khi chưa gặp EWOULDBLOCK" | Mỗi lượt chỉ `recv` một lần |
| N4 "chỉ nhận được i/300" | Không đặt fd vào tập ghi của `select` sau khi `send` trả `EWOULDBLOCK` |
| N4 "quay vòng" | Gọi lại `send` ngay sau `EWOULDBLOCK` |
| N5 "hết giờ dù vẫn hoạt động" | Không đặt lại `timeval` mỗi vòng |
| N6 chiếm CPU | fd để mãi trong tập ghi, hoặc client đang đóng vẫn còn trong tập đọc |
