#include <errno.h>
#include <string.h>
#include <unistd.h>
#include "proto.h"

void lr_init(linereader *lr, int fd)
{
    lr->fd = fd;
    lr->len = 0;
}

/* read() that retries when a signal interrupts it */
static ssize_t read_retry(int fd, void *buf, size_t n)
{
    ssize_t r;
    do {
        r = read(fd, buf, n);
    } while (r == -1 && errno == EINTR);
    return r;
}

int lr_next(linereader *lr, char *line, size_t size)
{
    for (;;) {
        /* 1. is a whole line already in the buffer? */
        char *nl = memchr(lr->buf, '\n', lr->len);
        if (nl != NULL) {
            size_t n = (size_t)(nl - lr->buf);          /* line length */
            size_t used = n + 1;                        /* with the '\n' */
            if (n + 1 > size) {                         /* does not fit in line[] */
                return -1;
            }
            memcpy(line, lr->buf, n);
            line[n] = '\0';
            memmove(lr->buf, lr->buf + used, lr->len - used);
            lr->len -= used;
            return 1;
        }

        /* 2. buffer full and still no '\n': the line is too long */
        if (lr->len == sizeof lr->buf)
            return -1;

        /* 3. read more */
        ssize_t r = read_retry(lr->fd, lr->buf + lr->len, sizeof lr->buf - lr->len);
        if (r == 0)
            return 0;               /* EOF (an unfinished line is dropped) */
        if (r < 0)
            return -1;
        lr->len += (size_t)r;
    }
}

int lr_read_exact(linereader *lr, void *dst, size_t n)
{
    char *p = dst;

    /* first take what is already buffered */
    size_t take = lr->len < n ? lr->len : n;
    memcpy(p, lr->buf, take);
    memmove(lr->buf, lr->buf + take, lr->len - take);
    lr->len -= take;
    p += take;
    n -= take;

    /* then read the rest straight from the socket */
    while (n > 0) {
        ssize_t r = read_retry(lr->fd, p, n);
        if (r <= 0)
            return -1;              /* EOF or error before n bytes */
        p += r;
        n -= (size_t)r;
    }
    return 0;
}

int write_all(int fd, const void *buf, size_t n)
{
    const char *p = buf;

    while (n > 0) {
        ssize_t w = write(fd, p, n);
        if (w < 0) {
            if (errno == EINTR)
                continue;
            return -1;
        }
        p += w;
        n -= (size_t)w;
    }
    return 0;
}