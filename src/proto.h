#ifndef PROTO_H
#define PROTO_H

#include <stddef.h>
#include <sys/types.h>
#include "common.h"

/* Buffered reader: one write is not one read */
typedef struct {
    int    fd;
    char   buf[MAX_LINE];
    size_t len;
} linereader;

void lr_init(linereader *lr, int fd);

/* Next line without '\n'. 1 = line, 0 = EOF, -1 = error or line too long */
int lr_next(linereader *lr, char *line, size_t size);

/* Exactly n bytes (takes the buffered rest first). 0 = ok, -1 = EOF/error */
int lr_read_exact(linereader *lr, void *dst, size_t n);

/* Writes all n bytes, retrying short writes. 0 = ok, -1 = error */
int write_all(int fd, const void *buf, size_t n);

#endif