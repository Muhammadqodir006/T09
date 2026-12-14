#ifndef SCHED_H
#define SCHED_H

#include "jobs.h"

/* All functions: caller holds tab_lock. */
int  sched_add_worker(int fd, int K);   /* worker index, or -1 if table full */
void sched_remove_worker(int idx);      /* its RUNNING jobs go back to QUEUED */
void sched_job_done(int idx);           /* frees one slot of worker idx */
void sched_dispatch(void);              /* give queued jobs to free slots */
void sched_cancel_running(const job *j);/* tell the worker to kill it */

#endif