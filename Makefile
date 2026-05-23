CC = gcc
CFLAGS = -Wall -Wextra -std=c99 -O2
LDFLAGS = 

.PHONY: all clean

all: server client

server: server.c
	$(CC) $(CFLAGS) -o $@ $< $(LDFLAGS)

client: client.c
	$(CC) $(CFLAGS) -o $@ $< $(LDFLAGS)

clean:
	rm -f server client config test_data.txt server.log client_delay_*.log result.txt verify_out.txt
	rm -f /tmp/brownian_bot.sock
