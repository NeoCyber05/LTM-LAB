CC = gcc
CFLAGS = -Wall -Wextra -std=c99 -D_DEFAULT_SOURCE -D_GNU_SOURCE

all: server client

server: server.o protocol.o
	$(CC) $(CFLAGS) server.o protocol.o -o server

client: client.o protocol.o
	$(CC) $(CFLAGS) client.o protocol.o -o client

%.o: %.c protocol.h
	$(CC) $(CFLAGS) -c $< -o $@

clean:
	rm -f server client *.o

# Đóng gói bài nộp: make zip NAME=NguyenVanA MSSV=20161234
# (clean không xóa zip để test_hw4.py chạy "make clean" không làm mất bài nộp)
zip: clean
	rm -f $(NAME)_$(MSSV)_HW4.zip
	zip $(NAME)_$(MSSV)_HW4.zip *.c *.h Makefile

.PHONY: all clean zip
