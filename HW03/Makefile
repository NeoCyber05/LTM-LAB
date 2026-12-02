CC = gcc
PKG_CONFIG ?= pkg-config
CFLAGS = -Wall -Wextra -std=c99 -D_DEFAULT_SOURCE -D_GNU_SOURCE \
	$(shell $(PKG_CONFIG) --cflags libcurl libxml-2.0)
LDLIBS = $(shell $(PKG_CONFIG) --libs libcurl libxml-2.0)
TARGET = resolver
SRCS = main.c network_utils.c resolver.c cloudflare_filter.c crawler.c
OBJS = $(SRCS:.c=.o)
HEADERS = network_utils.h resolver.h cloudflare_filter.h crawler.h
TEST_TARGET = tests/test_crawler
TEST_SOURCE = tests/test_crawler.c

# Có thể ghi đè tên và mã số khi đóng gói: make zip NAME=HoTen MSSV=MaSoSinhVien
# Bỏ qua NAME do hệ điều hành đặt sẵn (thường là tên máy tính).
ifeq ($(origin NAME), environment)
NAME = NguyenThanhBach
endif
NAME ?= NguyenThanhBach
MSSV ?= 20235660
ZIP_NAME = $(NAME)_$(MSSV)_HW3.zip

all: $(TARGET)

$(TARGET): $(OBJS)
	$(CC) $(CFLAGS) -o $@ $^ $(LDLIBS)

%.o: %.c $(HEADERS)
	$(CC) $(CFLAGS) -c $< -o $@

$(TEST_TARGET): tests/test_crawler.c crawler.c $(HEADERS)
	$(CC) $(CFLAGS) -I. -o $@ tests/test_crawler.c crawler.c $(LDLIBS)

test: $(TEST_TARGET)
	./$(TEST_TARGET)

run: $(TARGET)
	./$(TARGET) youtube.com

clean:
	rm -f $(OBJS) $(TARGET) $(TEST_TARGET) *.zip

zip:
	rm -f $(ZIP_NAME)
	zip -r $(ZIP_NAME) $(SRCS) $(HEADERS) Makefile

.PHONY: all test run clean zip
