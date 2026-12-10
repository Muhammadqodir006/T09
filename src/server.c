#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include <signal.h>
#include <pthread.h>
#include "common.h"
#include "net.h"
#include "proto.h"

static int next_id = 1;
static pthread_mutex_t id_lock = PTHREAD_MUTEX_INITIALIZER;

static void *client_thread(void *arg)
{
    int c = (int)(long)arg;
    linereader lr;
    char line[MAX_LINE], reply[128];

    lr_init(&lr, c);
    if (lr_next(&lr, line, sizeof line) == 1) {
        if (strncmp(line, "SUBMIT ", 7) == 0) {
            pthread_mutex_lock(&id_lock);
            int id = next_id++;
            pthread_mutex_unlock(&id_lock);
            printf("server: job accepted T09-%d\n", id);
            snprintf(reply, sizeof reply, "OK " TEAM_PREFIX "-%d\n", id);
        } else {
            snprintf(reply, sizeof reply, "ERR BAD_REQUEST\n");
        }
        write_all(c, reply, strlen(reply));
    }
    close(c);
    return NULL;
}

int main(int argc, char **argv)
{
    signal(SIGPIPE, SIG_IGN);
    if (argc != 2) {
        fprintf(stderr, "usage: %s <port>\n", argv[0]);
        return 1;
    }
    int port = atoi(argv[1]);
    int L = server_listen(port);
    printf("server: listening on port %d\n", port);
    fflush(stdout);

    for (;;) {
        int c = server_accept(L);
        printf("server: client connected\n");
        fflush(stdout);
        pthread_t t;
        pthread_create(&t, NULL, client_thread, (void *)(long)c);
        pthread_detach(t);
    }
}