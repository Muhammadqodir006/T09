#define _GNU_SOURCE
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include <signal.h>
#include <errno.h>
#include <fcntl.h>
#include <limits.h>
#include <poll.h>
#include <pthread.h>
#include <time.h>
#include <unistd.h>
#include <sys/wait.h>
#include "common.h"
#include "net.h"
#include "proto.h"

#define MAXRUN 256

typedef struct { char id[32]; pid_t pid; int cancel; int active; } running_t;

static running_t run[MAXRUN];
static pthread_mutex_t run_lock  = PTHREAD_MUTEX_INITIALIZER;
static pthread_mutex_t send_lock = PTHREAD_MUTEX_INITIALIZER;
static int sock;

typedef struct { int slot; int timeout; char *cmd; } jobarg;

static long now_ms(void)
{
    struct timespec ts;
    clock_gettime(CLOCK_MONOTONIC, &ts);
    return ts.tv_sec * 1000L + ts.tv_nsec / 1000000L;
}

static volatile int terminating;

/* Kill every job's process group; the job threads reap them and report
   KILLED SIGNAL 9. Wait (at most 1.5 s) until all reports are sent, then leave. */
static void terminate_and_exit(void)
{
    pthread_mutex_lock(&run_lock);
    terminating = 1;
    for (int i = 0; i < MAXRUN; i++)
        if (run[i].active && run[i].pid > 0)
            kill(-run[i].pid, SIGKILL);
    pthread_mutex_unlock(&run_lock);

    for (int t = 0; t < 150; t++) {
        int busy = 0;
        pthread_mutex_lock(&run_lock);
        for (int i = 0; i < MAXRUN; i++)
            if (run[i].active) busy = 1;
        pthread_mutex_unlock(&run_lock);
        if (!busy) break;
        usleep(10000);
    }
    fflush(stdout);
    _exit(0);
}

/* SIGTERM and SIGINT are blocked in every thread; this one waits for them. */
static void *signal_thread(void *arg)
{
    sigset_t set;
    int sig;
    (void)arg;
    sigemptyset(&set);
    sigaddset(&set, SIGTERM);
    sigaddset(&set, SIGINT);
    sigwait(&set, &sig);
    fprintf(stderr, "worker: got signal %d, killing jobs\n", sig);
    terminate_and_exit();
    return NULL;
}

static void send_result(const char *id, const char *state, const char *out, size_t len)
{
    char head[MAX_LINE];
    int n = snprintf(head, sizeof head, "RESULT %s %zu %s\n", id, len, state);
    pthread_mutex_lock(&send_lock);
    write_all(sock, head, (size_t)n);
    if (len) write_all(sock, out, len);
    pthread_mutex_unlock(&send_lock);
}

static void *job_thread(void *p)
{
    jobarg *a = p;
    int slot = a->slot;
    char id[32];
    pthread_mutex_lock(&run_lock);
    snprintf(id, sizeof id, "%s", run[slot].id);
    pthread_mutex_unlock(&run_lock);

    int pfd[2];
    char state[64];
    char *out = malloc(MAX_OUTPUT);
    size_t len = 0;

    if (out == NULL || pipe2(pfd, O_CLOEXEC) < 0) {
        send_result(id, "DONE 127", "", 0);
        goto done;
    }

    pid_t pid = fork();
    if (pid == 0) {                                   /* child */
        setpgid(0, 0);                                /* own process group */
        int nul = open("/dev/null", O_RDONLY);
        if (nul >= 0) dup2(nul, 0);
        dup2(pfd[1], 1);
        dup2(pfd[1], 2);                              /* stdout and stderr together */
        signal(SIGPIPE, SIG_DFL);
        sigset_t none;                                /* jobs get a normal signal mask */
        sigemptyset(&none);
        sigprocmask(SIG_SETMASK, &none, NULL);
        execl("/bin/sh", "sh", "-c", a->cmd, (char *)NULL);
        _exit(127);
    }
    setpgid(pid, pid);                                /* also here: no race with kill */
    close(pfd[1]);

    pthread_mutex_lock(&run_lock);
    run[slot].pid = pid;
    int early_cancel = run[slot].cancel || terminating;
    pthread_mutex_unlock(&run_lock);
    if (early_cancel) kill(-pid, SIGKILL);

    printf("worker: job started %s\n", id);
    fflush(stdout);

    long deadline = now_ms() + a->timeout * 1000L;
    int timedout = 0;
    for (;;) {
        long left = deadline - now_ms();
        if (left <= 0) { timedout = 1; kill(-pid, SIGKILL); break; }
        struct pollfd pf = { pfd[0], POLLIN, 0 };
        int r = poll(&pf, 1, left > INT_MAX ? INT_MAX : (int)left);
        if (r < 0) { if (errno == EINTR) continue; break; }
        if (r == 0) continue;                         /* re-check the deadline */
        char tmp[4096];
        ssize_t n = read(pfd[0], tmp, sizeof tmp);
        if (n <= 0) break;                            /* every writer is gone */
        if (len < MAX_OUTPUT) {                       /* keep reading, even when full */
            size_t room = MAX_OUTPUT - len;
            size_t take = (size_t)n < room ? (size_t)n : room;
            memcpy(out + len, tmp, take);
            len += take;
        }
    }
    close(pfd[0]);

    int status = 0;
    while (waitpid(pid, &status, 0) < 0 && errno == EINTR)
        ;                                             /* reap: no zombie */
    kill(-pid, SIGKILL);                              /* stragglers of the group */

    pthread_mutex_lock(&run_lock);
    int cancelled = run[slot].cancel;
    pthread_mutex_unlock(&run_lock);

    if (cancelled)               snprintf(state, sizeof state, "CANCELLED");
    else if (timedout)           snprintf(state, sizeof state, "KILLED TIMEOUT");
    else if (WIFEXITED(status))  snprintf(state, sizeof state, "DONE %d", WEXITSTATUS(status));
    else                         snprintf(state, sizeof state, "KILLED SIGNAL %d", WTERMSIG(status));

    printf("worker: job finished %s %s\n", id, state);
    fflush(stdout);
    send_result(id, state, out, len);

done:
    free(out);
    free(a->cmd);
    free(a);
    pthread_mutex_lock(&run_lock);
    run[slot].active = 0;
    run[slot].pid = 0;
    pthread_mutex_unlock(&run_lock);
    return NULL;
}

int main(int argc, char **argv)
{
    signal(SIGPIPE, SIG_IGN);
    setvbuf(stdout, NULL, _IOLBF, 0);
    if (argc < 3 || argc > 4) {
        fprintf(stderr, "usage: %s <server-host> <server-port> [K]\n", argv[0]);
        return 1;
    }
    const char *host = argv[1];
    int port = atoi(argv[2]);
    int K = argc == 4 ? atoi(argv[3]) : 1;
    if (K < 1) K = 1;

    sigset_t blocked;                                 /* before any thread exists */
    sigemptyset(&blocked);
    sigaddset(&blocked, SIGTERM);
    sigaddset(&blocked, SIGINT);
    pthread_sigmask(SIG_BLOCK, &blocked, NULL);
    pthread_t st;
    pthread_create(&st, NULL, signal_thread, NULL);
    pthread_detach(st);

    sock = client_connect(host, port);
    fcntl(sock, F_SETFD, FD_CLOEXEC);                 /* jobs must not inherit it */
    char hello[32];
    int n = snprintf(hello, sizeof hello, "HELLO %d\n", K);
    write_all(sock, hello, (size_t)n);

    linereader lr;
    char line[MAX_LINE];
    lr_init(&lr, sock);
    if (lr_next(&lr, line, sizeof line) != 1 || strcmp(line, "WELCOME") != 0) {
        fprintf(stderr, "worker: server did not accept us\n");
        return 1;
    }
    printf("worker: connected to %s:%d, K=%d\n", host, port, K);

    while (lr_next(&lr, line, sizeof line) == 1) {
        char id[32]; int to, off = 0;
        if (sscanf(line, "RUN %31s %d %n", id, &to, &off) >= 2 && off > 0) {
            int slot = -1;
            pthread_mutex_lock(&run_lock);
            for (int i = 0; i < MAXRUN; i++)
                if (!run[i].active) { slot = i; break; }
            if (slot >= 0) {
                run[slot].active = 1; run[slot].pid = 0; run[slot].cancel = 0;
                snprintf(run[slot].id, sizeof run[slot].id, "%s", id);
            }
            pthread_mutex_unlock(&run_lock);
            if (slot < 0) { send_result(id, "DONE 127", "", 0); continue; }

            jobarg *a = malloc(sizeof *a);
            a->slot = slot; a->timeout = to; a->cmd = strdup(line + off);
            pthread_t t;
            pthread_create(&t, NULL, job_thread, a);
            pthread_detach(t);
        } else if (sscanf(line, "CANCEL %31s", id) == 1) {
            pthread_mutex_lock(&run_lock);
            for (int i = 0; i < MAXRUN; i++)
                if (run[i].active && strcmp(run[i].id, id) == 0) {
                    run[i].cancel = 1;
                    if (run[i].pid > 0) kill(-run[i].pid, SIGKILL);
                }
            pthread_mutex_unlock(&run_lock);
        }
    }
    fprintf(stderr, "worker: server closed the connection\n");
    terminate_and_exit();                             /* kill the jobs, leave */
    return 1;
}