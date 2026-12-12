CC = gcc
CFLAGS = -Wall -Wextra -O2

all: server client

server: server.c common.h
	$(CC) $(CPPFLAGS) $(CFLAGS) $(LDFLAGS) server.c -o server -lsqlite3 -lcrypto -lm

client: client.c common.h
	$(CC) $(CPPFLAGS) $(CFLAGS) $(LDFLAGS) client.c -o client

clean:
	rm -f server client

.PHONY: all clean
