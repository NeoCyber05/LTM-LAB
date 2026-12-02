CC = gcc
CFLAGS = -Wall -Wextra -std=c11 -g
TARGET = user_manager
SRCS = main.c user_manager.c
OBJS = $(SRCS:.c=.o)

# Thong tin sinh vien nop bai (Co the truyen tham so khi chay: make zip NAME=NguyenVanA MSSV=20161234)
NAME ?= NguyenThanhBach
MSSV ?= 20235660
ZIP_NAME = $(NAME)_$(MSSV)_HW1.zip

all: $(TARGET)

$(TARGET): $(OBJS)
	$(CC) $(CFLAGS) -o $@ $(OBJS)

%.o: %.c user_manager.h
	$(CC) $(CFLAGS) -c $< -o $@

run: $(TARGET)
	./$(TARGET)

clean:
	rm -f $(OBJS) $(TARGET) *.zip

zip: clean
	zip -r $(ZIP_NAME) *.c *.h Makefile user.txt README.md

.PHONY: all run clean zip
