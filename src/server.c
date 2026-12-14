#include <stdio.h>
#include <stdlib.h>
#include <stdarg.h>
#include <string.h>
#include <signal.h>
#include <pthread.h>
#include <unistd.h>
#include "common.h"
#include "net.h"
#include "proto.h"
#include "jobs.h"
#include "sched.h"

static void say(int c, const char *fmt, ...)
{
    char buf[MAX_LINE];
    va_list ap;
    va_start(ap, fmt);
    vsnprintf(buf, sizeof buf, fmt, ap);
    va_end(ap);
    write_all(c, buf, strlen(buf));
}

/* ---------- one client request: one line in, one answer out ---------- */

static void handle_submit(int c, char *line)
{
    char *p = line + 7, *e;
    long to = strtol(p, &e, 10);
    if (e == p || *e != ' ' || to < 1 || to > 86400) { say(c, "ERR BAD_TIMEOUT\n"); return; }
    p = e + 1;
    long pr = strtol(p, &e, 10);
    if (e == p || *e != ' ' || pr < 0 || pr > 9) { say(c, "ERR BAD_PRIORITY\n"); return; }
    const char *cmd = e + 1;
    if (*cmd == '\0') { say(c, "ERR BAD_REQUEST\n"); return; }
    if (strlen(cmd) > MAX_CMD) { say(c, "ERR TOO_LONG\n"); return; }

    char id[24];
    pthread_mutex_lock(&tab_lock);
    job *j = job_new((int)to, (int)pr, cmd);
    snprintf(id, sizeof id, "%s", j->id);
    sched_dispatch();
    pthread_mutex_unlock(&tab_lock);
    printf("server: job accepted %s\n", id);
    fflush(stdout);
    say(c, "OK %s\n", id);
}

static void handle_client(int c, char *line)
{
    char verb[16], id[32];
    if (strncmp(line, "SUBMIT ", 7) == 0) { handle_submit(c, line); return; }
    if (sscanf(line, "%15s %31s", verb, id) != 2) { say(c, "ERR BAD_REQUEST\n"); return; }

    if (strcmp(verb, "STATUS") == 0) {
        char st[64];
        pthread_mutex_lock(&tab_lock);
        job *j = job_find(id);
        if (j) job_state_str(j, st, sizeof st);
        pthread_mutex_unlock(&tab_lock);
        if (j) say(c, "OK %s %s\n", id, st); else say(c, "UNKNOWN %s\n", id);
    } else if (strcmp(verb, "CANCEL") == 0) {
        int res;                                  /* 0 ok, 1 finished, 2 unknown */
        pthread_mutex_lock(&tab_lock);
        job *j = job_find(id);
        if (!j) res = 2;
        else if (job_finished(j)) res = 1;
        else {
            int was_running = (j->st == J_RUNNING);
            j->st = J_CANCELLED;                  /* decided here, under the lock */
            if (was_running) sched_cancel_running(j);
            res = 0;
        }
        pthread_mutex_unlock(&tab_lock);
        if (res == 0) { printf("server: job cancelled %s\n", id); fflush(stdout); say(c, "OK %s CANCELLED\n", id); }
        else if (res == 1) say(c, "FINISHED %s\n", id);
        else say(c, "UNKNOWN %s\n", id);
    } else if (strcmp(verb, "FETCH") == 0) {
        char *out = NULL; size_t len = 0; int res;
        pthread_mutex_lock(&tab_lock);
        job *j = job_find(id);
        if (!j) res = 2;
        else if (!job_finished(j)) res = 1;
        else { res = 0; out = j->out; len = j->outlen; }   /* never freed, never changed */
        pthread_mutex_unlock(&tab_lock);
        if (res == 2) say(c, "UNKNOWN %s\n", id);
        else if (res == 1) say(c, "NOTFINISHED %s\n", id);
        else { say(c, "DATA %s %zu\n", id, len); if (len) write_all(c, out, len); }
    } else {
        say(c, "ERR BAD_REQUEST\n");
    }
}

/* ---------- a worker: stays connected, sends RESULT lines ---------- */

static void apply_state(job *j, const char *s)
{
    int v;
    if (sscanf(s, "DONE %d", &v) == 1)              { j->st = J_DONE; j->code = v; }
    else if (strcmp(s, "KILLED TIMEOUT") == 0)       j->st = J_TIMEOUT;
    else if (sscanf(s, "KILLED SIGNAL %d", &v) == 1) { j->st = J_SIGNAL; j->sig = v; }
    else if (strcmp(s, "CANCELLED") == 0)            j->st = J_CANCELLED;
    else                                             { j->st = J_DONE; j->code = 255; }
}

static void handle_worker(int c, linereader *lr, const char *hello)
{
    int K = atoi(hello + 6);
    if (K < 1) K = 1;

    pthread_mutex_lock(&tab_lock);
    int idx = sched_add_worker(c, K);
    if (idx >= 0) {
        write_all(c, "WELCOME\n", 8);
        sched_dispatch();
    }
    pthread_mutex_unlock(&tab_lock);
    if (idx < 0) return;
    printf("server: worker %d connected, K=%d\n", idx, K);
    fflush(stdout);

    char line[MAX_LINE];
    while (lr_next(lr, line, sizeof line) == 1) {
        char id[32]; size_t len; int off = 0;
        if (strncmp(line, "RESULT ", 7) != 0) continue;
        if (sscanf(line, "RESULT %31s %zu %n", id, &len, &off) < 2 || off == 0) continue;
        if (len > MAX_OUTPUT) break;
        char *body = malloc(len + 1);
        if (body == NULL || (len && lr_read_exact(lr, body, len) < 0)) { free(body); break; }

        pthread_mutex_lock(&tab_lock);
        job *j = job_find(id);
        if (j && j->st == J_RUNNING && j->worker == idx) {
            apply_state(j, line + off);
            j->out = body; j->outlen = len;
            body = NULL;
            printf("server: job finished %s\n", id);
            fflush(stdout);
        }
        sched_job_done(idx);                   /* the slot is free in every case */
        sched_dispatch();
        pthread_mutex_unlock(&tab_lock);
        free(body);
    }

    pthread_mutex_lock(&tab_lock);
    sched_remove_worker(idx);                  /* running jobs go back to the queue */
    sched_dispatch();
    pthread_mutex_unlock(&tab_lock);
    printf("server: worker %d left\n", idx);
    fflush(stdout);
}

/* ---------- one thread per connection ---------- */

static void *conn_thread(void *arg)
{
    int c = (int)(long)arg;
    linereader lr;
    char line[MAX_LINE];

    lr_init(&lr, c);
    if (lr_next(&lr, line, sizeof line) == 1) {
        if (strncmp(line, "HELLO ", 6) == 0) { handle_worker(c, &lr, line); }
        else {
            printf("server: client connected\n");
            handle_client(c, line);
        }
    }
    close(c);
    return NULL;
}

int main(int argc, char **argv)
{
    signal(SIGPIPE, SIG_IGN);
    setvbuf(stdout, NULL, _IOLBF, 0);
    if (argc != 2) {
        fprintf(stderr, "usage: %s <port>\n", argv[0]);
        return 1;
    }
    int port = atoi(argv[1]);
    int L = server_listen(port);
    printf("server: listening on port %d\n", port);

    for (;;) {
        int c = server_accept(L);
        pthread_t t;
        pthread_create(&t, NULL, conn_thread, (void *)(long)c);
        pthread_detach(t);
    }
}