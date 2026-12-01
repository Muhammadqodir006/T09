#include <stdio.h>
#include "common.h"

int main(int argc, char **argv)
{
    if (argc < 4) {
        fprintf(stderr, "usage: %s <server-host> <server-port> <verb> ...\n", argv[0]);
        return 1;
    }
    return 0;
}