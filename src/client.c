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

static int lost(void)
{
    fprintf(stderr, "client: connection lost\n");
    return 4;
}

static void usage(const char *p)
{
    fprintf(stderr, "usage: %s <host> <port> submit \"<cmd>\" <timeout> [prio]\n"
                    "       %s <host> <port> status|cancel|fetch <id>\n", p, p);
}

int main(int argc, char **argv)
{
    signal(SIGPIPE, SIG_IGN);
    if (argc < 5) { usage(argv[0]); return 1; }
    const char *host = argv[1], *verb = argv[3];
    int port = atoi(argv[2]);
    char req[MAX_LINE];
    int is_submit = strcmp(verb, "submit") == 0;

    if (is_submit) {
        if (argc < 6 || strchr(argv[4], '\n') != NULL) { usage(argv[0]); return 1; }
        snprintf(req, sizeof req, "SUBMIT %s %s %s\n", argv[5], argc > 6 ? argv[6] : "0", argv[4]);
    } else if (strcmp(verb, "status") == 0 || strcmp(verb, "cancel") == 0 || strcmp(verb, "fetch") == 0) {
        const char *v = verb[0] == 's' ? "STATUS" : verb[0] == 'c' ? "CANCEL" : "FETCH";
        snprintf(req, sizeof req, "%s %s\n", v, argv[4]);
    } else { usage(argv[0]); return 1; }

    int c = connect_to(host, port);
    if (c < 0) {
        fprintf(stderr, "client: cannot connect to %s:%d\n", host, port);
        return 3;
    }
    if (write_all(c, req, strlen(req)) < 0) return lost();

    linereader lr;
    char line[MAX_LINE], id[64], word[32];
    lr_init(&lr, c);
    if (lr_next(&lr, line, sizeof line) != 1) return lost();

    if (sscanf(line, "%31s %63s", word, id) >= 1 && strcmp(word, "ERR") == 0) {
        fprintf(stderr, "client: %s\n", line + 4);
        return 4;
    }
    if (strcmp(word, "UNKNOWN") == 0)     { printf("%s UNKNOWN\n", id); return 2; }
    if (strcmp(word, "FINISHED") == 0)    { printf("%s ALREADY FINISHED\n", id); return 1; }
    if (strcmp(word, "NOTFINISHED") == 0) { fprintf(stderr, "%s NOT FINISHED\n", id); return 1; }

    if (strcmp(word, "OK") == 0) {
        if (is_submit) { printf("%s\n", id); return 0; }       /* OK T09-7 */
        printf("%s\n", line + 3);                              /* T09-7 DONE 0 */
        return 0;
    }
    if (strcmp(word, "DATA") == 0) {
        size_t len;
        if (sscanf(line, "DATA %63s %zu", id, &len) != 2) return lost();
        char buf[4096];
        while (len > 0) {
            size_t n = len < sizeof buf ? len : sizeof buf;
            if (lr_read_exact(&lr, buf, n) < 0) return lost();
            fwrite(buf, 1, n, stdout);
            len -= n;
        }
        fflush(stdout);
        return 0;
    }
    fprintf(stderr, "client: unexpected answer\n");
    return 4;
}