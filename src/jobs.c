#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include "jobs.h"

pthread_mutex_t tab_lock = PTHREAD_MUTEX_INITIALIZER;
job **jobs = NULL;
int   njobs = 0;
static int cap = 0;

job *job_new(int timeout, int prio, const char *cmd)
{
    if (njobs == cap) {
        cap = cap ? cap * 2 : 64;
        jobs = realloc(jobs, (size_t)cap * sizeof *jobs);
        if (jobs == NULL) { perror("realloc"); exit(1); }
    }
    job *j = calloc(1, sizeof *j);
    if (j == NULL) { perror("calloc"); exit(1); }
    j->n = njobs + 1;
    snprintf(j->id, sizeof j->id, TEAM_PREFIX "-%d", j->n);
    j->timeout = timeout;
    j->prio = prio;
    snprintf(j->cmd, sizeof j->cmd, "%s", cmd);
    j->st = J_QUEUED;
    j->worker = -1;
    j->submitted = time(NULL);
    jobs[njobs++] = j;
    return j;
}

job *job_find(const char *id)
{
    size_t pl = strlen(TEAM_PREFIX "-");
    if (strncmp(id, TEAM_PREFIX "-", pl) != 0)
        return NULL;
    char *end;
    long n = strtol(id + pl, &end, 10);
    if (end == id + pl || *end != '\0' || n < 1 || n > njobs)
        return NULL;
    return jobs[n - 1];
}

int job_finished(const job *j)
{
    return j->st >= J_DONE;
}

void job_state_str(const job *j, char *buf, size_t size)
{
    switch (j->st) {
    case J_QUEUED:    snprintf(buf, size, "QUEUED"); break;
    case J_RUNNING:   snprintf(buf, size, "RUNNING"); break;
    case J_DONE:      snprintf(buf, size, "DONE %d", j->code); break;
    case J_TIMEOUT:   snprintf(buf, size, "KILLED TIMEOUT"); break;
    case J_SIGNAL:    snprintf(buf, size, "KILLED SIGNAL %d", j->sig); break;
    case J_CANCELLED: snprintf(buf, size, "CANCELLED"); break;
    }
}