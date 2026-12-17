#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include <errno.h>
#include <fcntl.h>
#include <unistd.h>
#include <sys/stat.h>
#include "jobs.h"
#include "journal.h"          /* the given file; only this .c includes it */

pthread_mutex_t tab_lock = PTHREAD_MUTEX_INITIALIZER;
job **jobs = NULL;
int   njobs = 0;
static int cap = 0;
static int jfd = -1;          /* journal, open for appending */

static job *job_new(int timeout, int prio, const char *cmd)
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

/* "DONE 0", "KILLED TIMEOUT", ... -> jstate, code, sig. 0 = ok, -1 = not a state */
static int parse_state(const char *s, jstate *st, int *code, int *sig)
{
    int v = 0, n = 0;
    if (strcmp(s, "QUEUED") == 0)              { *st = J_QUEUED; return 0; }
    if (strcmp(s, "RUNNING") == 0)             { *st = J_RUNNING; return 0; }
    if (strcmp(s, "CANCELLED") == 0)           { *st = J_CANCELLED; return 0; }
    if (strcmp(s, "KILLED TIMEOUT") == 0)      { *st = J_TIMEOUT; return 0; }
    if (sscanf(s, "DONE %d%n", &v, &n) == 1 && s[n] == '\0')
        { *st = J_DONE; *code = v; return 0; }
    if (sscanf(s, "KILLED SIGNAL %d%n", &v, &n) == 1 && s[n] == '\0')
        { *st = J_SIGNAL; *sig = v; return 0; }
    return -1;
}

int job_state_valid(const char *state)
{
    jstate st; int c = 0, s = 0;
    return parse_state(state, &st, &c, &s) == 0;
}

/* apply: changes the table, NEVER writes to the journal.
   A line it does not understand is skipped. */
static void apply(const char *line)
{
    char id[32];
    int off = 0;

    if (strncmp(line, "SUBMIT ", 7) == 0) {
        int to, pr;
        if (sscanf(line, "SUBMIT %31s %d %d %n", id, &to, &pr, &off) < 3 || off == 0)
            return;
        char want[32];
        snprintf(want, sizeof want, TEAM_PREFIX "-%d", njobs + 1);
        if (strcmp(id, want) != 0 || line[off] == '\0')
            return;                                  /* ids are 1, 2, 3, ... in order */
        job_new(to, pr, line + off);
    } else if (strncmp(line, "STATE ", 6) == 0) {
        if (sscanf(line, "STATE %31s %n", id, &off) < 1 || off == 0)
            return;
        job *j = job_find(id);
        jstate st; int code = 0, sig = 0;
        if (j == NULL || parse_state(line + off, &st, &code, &sig) != 0)
            return;
        j->st = st;
        if (st == J_DONE) j->code = code;
        if (st == J_SIGNAL) j->sig = sig;
        if (st == J_QUEUED) j->worker = -1;
    }
}

int jobs_init(const char *path)
{
    char line[JOURNAL_LINE];
    int r = journal_read_open(path);               /* -1 on a first start: fine */
    while (journal_next(r, line, sizeof line) == 1)
        apply(line);
    journal_read_close(r);

    for (int i = 0; i < njobs; i++)                /* the old workers are gone */
        if (jobs[i]->st == J_RUNNING) {
            jobs[i]->st = J_QUEUED;
            jobs[i]->worker = -1;
        }

    mkdir("out", 0755);
    jfd = journal_open(path);                      /* cuts a torn last line */
    return jfd < 0 ? -1 : njobs;
}

int jobs_submit(int timeout, int prio, const char *cmd, char *id, size_t idsize)
{
    char line[JOURNAL_LINE];
    int n = snprintf(line, sizeof line, "SUBMIT " TEAM_PREFIX "-%d %d %d %s",
                     njobs + 1, timeout, prio, cmd);
    if (n < 0 || (size_t)n >= sizeof line || journal_append(jfd, line) != 0)
        return -1;
    apply(line);
    snprintf(id, idsize, TEAM_PREFIX "-%d", njobs);
    return 0;
}

/* The one function that changes a state: line first, apply second. */
int job_set_state(job *j, const char *state)
{
    char line[JOURNAL_LINE];
    snprintf(line, sizeof line, "STATE %s %s", j->id, state);
    if (journal_append(jfd, line) != 0)
        return -1;                                 /* no change */
    apply(line);
    return 0;
}

void jobs_save_output(const char *id, const char *data, size_t len)
{
    char path[64];
    snprintf(path, sizeof path, "out/%s", id);
    int fd = open(path, O_WRONLY | O_CREAT | O_TRUNC, 0644);
    if (fd < 0) { perror("server: out/"); return; }
    size_t done = 0;
    while (done < len) {
        ssize_t w = write(fd, data + done, len - done);
        if (w < 0) { if (errno == EINTR) continue; break; }
        done += (size_t)w;
    }
    fsync(fd);
    close(fd);
}

char *jobs_load_output(const char *id, size_t *len)
{
    char path[64];
    snprintf(path, sizeof path, "out/%s", id);
    *len = 0;
    int fd = open(path, O_RDONLY);
    if (fd < 0) return NULL;
    char *buf = malloc(MAX_OUTPUT + 1);
    if (buf != NULL) {
        size_t have = 0;
        ssize_t r;
        while (have < MAX_OUTPUT && (r = read(fd, buf + have, MAX_OUTPUT - have)) > 0)
            have += (size_t)r;
        *len = have;
    }
    close(fd);
    return buf;
}