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
} job;

/* ONE mutex protects the whole job table, the worker table and the journal,
   so the order of lines in the file is the order of the changes. */
extern pthread_mutex_t tab_lock;
extern job **jobs;
extern int   njobs;

/* At start, before listen(): replay the journal, RUNNING -> QUEUED, reopen
   it for writing. Returns the number of jobs recovered, or -1. */
int  jobs_init(const char *journal_path);

/* All functions below: caller holds tab_lock. */
int  jobs_submit(int timeout, int prio, const char *cmd, char *id, size_t idsize);
int  job_set_state(job *j, const char *state);   /* THE one function: journal, then apply */
int  job_state_valid(const char *state);
job *job_find(const char *id);
int  job_finished(const job *j);
void job_state_str(const job *j, char *buf, size_t size);

/* Output of a finished job lives in out/<id>, so it survives a restart. */
void  jobs_save_output(const char *id, const char *data, size_t len);
char *jobs_load_output(const char *id, size_t *len);   /* malloc'd; len 0 = none */

#endif