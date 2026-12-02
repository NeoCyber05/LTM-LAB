CC      = gcc
CFLAGS  = -Wall -Wextra -O2 -std=gnu11
LDFLAGS = -lcrypto

HOTEN ?= NguyenThanhBach
MSSV  ?= 20235660
ZIPNAME = $(HOTEN)_$(MSSV)_HW6.zip

COMMON_OBJS = protocol.o md5.o
SOURCES = server.c client.c protocol.c protocol.h md5.c md5.h Makefile

.PHONY: all clean submit test

all: server client

server: server.o $(COMMON_OBJS)
	$(CC) $(CFLAGS) -o $@ $^ $(LDFLAGS)

client: client.o $(COMMON_OBJS)
	$(CC) $(CFLAGS) -o $@ $^ $(LDFLAGS)

%.o: %.c protocol.h md5.h
	$(CC) $(CFLAGS) -c $< -o $@

clean:
	rm -f *.o server client

submit: clean
	rm -f $(ZIPNAME)
	zip $(ZIPNAME) $(SOURCES)

test: all
	./HW6_TuChamDiem/grade_hw6 ./server ./client
