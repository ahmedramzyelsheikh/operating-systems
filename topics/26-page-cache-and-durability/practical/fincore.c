/* fincore — page-cache residency of each file given: `bin/fincore /usr/lib/x86_64-linux-gnu/libc.so.6 bigfile` */
#include <stdio.h>
#include "cache.h"

int main(int argc, char **argv)
{
    for (int i = 1; i < argc; i++) {
        int fd = open(argv[i], O_RDONLY);
        if (fd < 0) { perror(argv[i]); continue; }
        long total = 0, res = resident_pages(fd, &total);
        printf("%8ld / %-8ld pages cached (%5.1f%%)  %s\n", res, total, total ? 100.0 * res / total : 0, argv[i]);
        close(fd);
    }
    return 0;
}
