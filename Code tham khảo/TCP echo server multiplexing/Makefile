CC     = gcc
CFLAGS = -Wall -Wextra -O2

all: select_server poll_server client

client: client.c
	$(CC) $(CFLAGS) -o $@ $<

select_server: select_server.c
	$(CC) $(CFLAGS) -o $@ $<

poll_server: poll_server.c
	$(CC) $(CFLAGS) -o $@ $<

clean:
	rm -f select_server poll_server client
