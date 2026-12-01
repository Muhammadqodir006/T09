CC      = gcc
CFLAGS  = -Wall -Wextra -g
LDLIBS  = -pthread

SRV_SRC = src/server.c src/jobs.c src/sched.c src/proto.c
WRK_SRC = src/worker.c src/proto.c
CLI_SRC = src/client.c src/proto.c
HDRS    = $(wildcard src/*.h)

all: server worker client

server: $(SRV_SRC) $(HDRS)
	$(CC) $(CFLAGS) -o server $(SRV_SRC) $(LDLIBS)

worker: $(WRK_SRC) $(HDRS)
	$(CC) $(CFLAGS) -o worker $(WRK_SRC) $(LDLIBS)

client: $(CLI_SRC) $(HDRS)
	$(CC) $(CFLAGS) -o client $(CLI_SRC)

clean:
	rm -f server worker client

.PHONY: all clean