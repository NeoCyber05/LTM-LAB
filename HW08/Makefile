CC      = gcc
CFLAGS  = -Wall -Wextra -O2 -pthread
LDLIBS  = -lcrypto -pthread

COMMON_SRC = common.h chat.h crypto.c net.c

# Dat ten co dinh de khong bi bien moi truong NAME ghi de.
STUDENT_NAME = NguyenThanhBach
STUDENT_ID   = 20235660
ZIP_NAME     = $(STUDENT_NAME)_$(STUDENT_ID)_HW8.zip

all: server client

server: server.c $(COMMON_SRC)
	$(CC) $(CFLAGS) -o server server.c crypto.c net.c $(LDLIBS)

client: client.c $(COMMON_SRC)
	$(CC) $(CFLAGS) -o client client.c crypto.c net.c $(LDLIBS)

clean:
	rm -f server client $(ZIP_NAME)

# python3 co san vi bo cham can no; khong phu thuoc lenh zip.
zip:
	rm -f $(ZIP_NAME)
	python3 -m zipfile -c $(ZIP_NAME) Makefile *.c *.h

.PHONY: all clean zip
