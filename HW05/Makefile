CC      ?= gcc
CFLAGS  ?= -Wall -Wextra -std=gnu99 -O2

# Thông tin sinh viên nộp bài mặc định
STUDENT_NAME = NguyenThanhBach
STUDENT_ID   = 20235660

# Cho phép ghi đè khi gọi lệnh: make zip NAME=NguyenVanA MSSV=20161234
ifeq ($(origin NAME), command line)
    SUBMIT_NAME = $(NAME)
else
    SUBMIT_NAME = $(STUDENT_NAME)
endif

ifeq ($(origin MSSV), command line)
    SUBMIT_MSSV = $(MSSV)
else
    SUBMIT_MSSV = $(STUDENT_ID)
endif

ZIP_NAME = $(SUBMIT_NAME)_$(SUBMIT_MSSV)_HW5.zip

COMMON_OBJS = protocol.o
SERVER_OBJS = server.o account.o $(COMMON_OBJS)
CLIENT_OBJS = client.o $(COMMON_OBJS)

.PHONY: all clean zip

all: server client

server: $(SERVER_OBJS)
	$(CC) $(CFLAGS) -o $@ $^

client: $(CLIENT_OBJS)
	$(CC) $(CFLAGS) -o $@ $^

%.o: %.c
	$(CC) $(CFLAGS) -c $< -o $@

server.o: server.c account.h protocol.h
client.o: client.c protocol.h
account.o: account.c account.h
protocol.o: protocol.c protocol.h

clean:
	rm -f *.o server client

# Đóng gói bài nộp: make zip hoặc make zip NAME=... MSSV=...
# (clean không xóa file zip để các bộ kiểm thử chạy make clean không làm mất file nộp)
zip: clean
	rm -f $(ZIP_NAME)
	zip $(ZIP_NAME) *.c *.h Makefile account.txt
