CC      = gcc
CFLAGS  = -Wall -Wextra -Werror -O2 -std=gnu11 -D_FILE_OFFSET_BITS=64
LDFLAGS = -lcrypto

HOTEN ?= NguyenThanhBach
MSSV  ?= 20235660
ZIPNAME = $(HOTEN)_$(MSSV)_HW7.zip

COMMON_OBJS = net.o util.o
SOURCES = server.c client.c net.c util.c proto.h gen_files.sh Makefile

.PHONY: all clean asan submit

all: server client

server: server.o $(COMMON_OBJS)
	$(CC) $(CFLAGS) -o $@ $^ $(LDFLAGS)

client: client.o $(COMMON_OBJS)
	$(CC) $(CFLAGS) -o $@ $^ $(LDFLAGS)

%.o: %.c proto.h
	$(CC) $(CFLAGS) -c $< -o $@

# Build lai toan bo voi AddressSanitizer + UBSan de kiem tra ro ri / truy cap sai bo nho
asan: clean
	$(MAKE) all CFLAGS="$(CFLAGS) -O1 -g -fno-omit-frame-pointer -fsanitize=address,undefined" \
	            LDFLAGS="$(LDFLAGS) -fsanitize=address,undefined"

clean:
	rm -f *.o server client

submit: clean
	rm -f $(ZIPNAME)
	zip $(ZIPNAME) $(SOURCES)
