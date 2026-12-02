CC      = gcc
CFLAGS  = -Wall -Wextra -O2 -Wno-deprecated-declarations
LDLIBS  = -lcrypto

COMMON_SRC = common.h

STUDENT_NAME = NguyenThanhBach
STUDENT_ID   = 20235660
ZIP_NAME     = $(STUDENT_NAME)_$(STUDENT_ID)_HW11.zip

all: server client

server: server.c $(COMMON_SRC)
	$(CC) $(CFLAGS) -o server server.c $(LDLIBS)

client: client.c $(COMMON_SRC)
	$(CC) $(CFLAGS) -o client client.c $(LDLIBS)

clean:
	rm -f server client $(ZIP_NAME)

zip:
	rm -f $(ZIP_NAME)
	python3 -m zipfile -c $(ZIP_NAME) Makefile server.c client.c common.h

.PHONY: all clean zip
