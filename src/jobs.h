#ifndef JOBS_H
#define JOBS_H

#include <pthread.h>
#include <stddef.h>
#include <time.h>
#include "common.h"

typedef enum { J_QUEUED, J_RUNNING, J_DONE, J_TIMEOUT, J_SIGNAL, J_CANCELLED } jstate;

typedef struct job {
    int     n;                    /* 1, 2, 3, ... */
    char    id[24];               /* "T09-7" */
    int     timeout, prio;
    char    cmd[MAX_CMD + 1];
    jstate  st;
    int     code, sig;
    int     worker;               /* index in sched's worker table, -1 = none */
    time_t  submitted;
    char   *out;                  /* captured output, set once when finished */
    size_t  outlen;
} job;

/* ONE mutex protects the whole job table and the worker table. */
extern pthread_mutex_t tab_lock;
extern job **jobs;
extern int   njobs;

/* All functions below: caller holds tab_lock. */
job *job_new(int timeout, int prio, const char *cmd);
job *job_find(const char *id);
int  job_finished(const job *j);
void job_state_str(const job *j, char *buf, size_t size);

#endif