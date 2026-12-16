/* cache.h — how many of a file's pages are in the page cache (what `fincore` from util-linux reports) */
#ifndef CACHE_H
#define CACHE_H

#include <fcntl.h>
#include <stdlib.h>
#include <sys/mman.h>
#include <sys/stat.h>
#include <unistd.h>

/* Returns resident pages and sets *total; mapping the file doesn't load it, mincore just asks the kernel. */
static inline long resident_pages(int fd, long *total)
{
    struct stat st;
    *total = 0;
    if (fstat(fd, &st) != 0 || st.st_size == 0) return 0;
    long ps = sysconf(_SC_PAGESIZE);
    size_t pages = (size_t)((st.st_size + ps - 1) / ps);
    void *m = mmap(NULL, (size_t)st.st_size, PROT_READ, MAP_SHARED, fd, 0);
    if (m == MAP_FAILED) return -1;
    unsigned char *vec = malloc(pages);
    long n = 0;
    if (mincore(m, (size_t)st.st_size, vec) == 0)
        for (size_t i = 0; i < pages; i++) n += vec[i] & 1;
    free(vec);
    munmap(m, (size_t)st.st_size);
    *total = (long)pages;
    return n;
}

#endif
