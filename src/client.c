#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include <signal.h>
#include <unistd.h>
#include <netdb.h>
#include <sys/socket.h>
#include "common.h"
#include "proto.h"

/* our own connect: returns -1 instead of exiting (net.h would exit 1) */
static int connect_to(const char *host, int port)
{
    char portstr[16];
    struct addrinfo hints, *res;
    snprintf(portstr, sizeof portstr, "%d", port);
    memset(&hints, 0, sizeof hints);
    hints.ai_family = AF_INET;
    hints.ai_socktype = SOCK_STREAM;
    if (getaddrinfo(host, portstr, &hints, &res) != 0)
        return -1;
    int fd = socket(res->ai_family, res->ai_socktype, res->ai_protocol);
    if (fd == -1 || connect(fd, res->ai_addr, res->ai_addrlen) == -1) {
        if (fd != -1) close(fd);
        freeaddrinfo(res);
        return -1;
    }
    freeaddrinfo(res);
    return fd;
}

int main(int argc, char **argv)
{
    signal(SIGPIPE, SIG_IGN);

    /* ./client <host> <port> submit "<cmd>" <timeout> [priority] */
    if (argc < 6 || strcmp(argv[3], "submit") != 0) {
        fprintf(stderr, "usage: %s <host> <port> submit \"<cmd>\" <timeout> [prio]\n", argv[0]);
        return 1;
    }
    const char *host = argv[1];
    int port = atoi(argv[2]);
    const char *cmd = argv[4];
    const char *timeout = argv[5];
    const char *prio = argc > 6 ? argv[6] : "0";

    int c = connect_to(host, port);
    if (c < 0) {
        fprintf(stderr, "client: cannot connect to %s:%d\n", host, port);
        return 3;
    }

    char req[MAX_LINE];
    snprintf(req, sizeof req, "SUBMIT %s %s %s\n", timeout, prio, cmd);
    if (write_all(c, req, strlen(req)) < 0) {
        fprintf(stderr, "client: connection lost\n");
        return 4;
    }

    linereader lr;
    char line[MAX_LINE];
    lr_init(&lr, c);
    if (lr_next(&lr, line, sizeof line) != 1) {
        fprintf(stderr, "client: connection lost\n");
        return 4;
    }
    close(c);

    if (strncmp(line, "OK ", 3) == 0) {
        printf("%s\n", line + 3);          /* only the id: T09-1 */
        return 0;
    }
    fprintf(stderr, "client: %s\n", line);
    return 4;
}