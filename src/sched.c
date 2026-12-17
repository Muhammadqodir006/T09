#include <stdio.h>
#include <string.h>
#include <time.h>
#include <sys/socket.h>
#include "sched.h"
#include "proto.h"

#define MAXW 32

typedef struct { int fd, K, running, alive; } wslot;
static wslot ws[MAXW];

int sched_add_worker(int fd, int K)
{
    for (int i = 0; i < MAXW; i++)
        if (!ws[i].alive) {
            ws[i].fd = fd; ws[i].K = K; ws[i].running = 0; ws[i].alive = 1;
            return i;
        }
    return -1;
}

void sched_remove_worker(int idx)
{
    ws[idx].alive = 0;
    ws[idx].running = 0;
    for (int i = 0; i < njobs; i++)
        if (jobs[i]->st == J_RUNNING && jobs[i]->worker == idx) {
            /* the worker is gone: run the job again */
            if (job_set_state(jobs[i], "QUEUED") != 0) {
                jobs[i]->st = J_QUEUED;
                jobs[i]->worker = -1;
            }
        }
}

void sched_job_done(int idx)
{
    if (ws[idx].running > 0)
        ws[idx].running--;
}

/* least loaded worker that still has a free slot, or -1 */
static int pick_worker(void)
{
    int best = -1;
    for (int i = 0; i < MAXW; i++) {
        if (!ws[i].alive || ws[i].running >= ws[i].K)
            continue;
        if (best < 0 || ws[i].running * ws[best].K < ws[best].running * ws[i].K)
            best = i;
    }
    return best;
}

/* Policy: priority with aging. Higher prio first; every 5 s of waiting
   adds 1 to the priority, so nothing waits forever. Ties: oldest job. */
static job *pick_job(void)
{
    job *best = NULL;
    long bscore = 0;
    time_t now = time(NULL);
    for (int i = 0; i < njobs; i++) {
        job *j = jobs[i];
        if (j->st != J_QUEUED)
            continue;
        long score = j->prio + (long)(now - j->submitted) / 5;
        if (best == NULL || score > bscore) {
            best = j;
            bscore = score;
        }
    }
    return best;
}

void sched_dispatch(void)
{
    for (;;) {
        int w = pick_worker();
        if (w < 0)
            return;
        job *j = pick_job();
        if (j == NULL)
            return;
        char msg[MAX_LINE];
        int n = snprintf(msg, sizeof msg, "RUN %s %d %s\n", j->id, j->timeout, j->cmd);
        if (job_set_state(j, "RUNNING") != 0) {   /* journal failed: try again later */
            fprintf(stderr, "server: journal write failed\n");
            return;
        }
        j->worker = w;
        ws[w].running++;
        if (write_all(ws[w].fd, msg, (size_t)n) < 0)
            shutdown(ws[w].fd, SHUT_RDWR);   /* its thread sees EOF and requeues */
        else
            printf("server: job sent %s to worker %d\n", j->id, w);
        fflush(stdout);
    }
}

void sched_cancel_running(const job *j)
{
    if (j->worker < 0 || !ws[j->worker].alive)
        return;
    char msg[64];
    int n = snprintf(msg, sizeof msg, "CANCEL %s\n", j->id);
    write_all(ws[j->worker].fd, msg, (size_t)n);
}