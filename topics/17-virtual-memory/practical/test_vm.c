/*
 * test_vm — page replacement by the textbook, then the real kernel's demand paging:
 *   the Silberschatz string (FIFO 15, LRU 12, OPT 9 with 3 frames); Belady's anomaly for FIFO and its absence for LRU;
 *   LRU's worst case (a loop one page larger than memory) vs random;
 *   on Linux: first touch of each page is a minor fault, a second touch is free, MADV_DONTNEED makes it fault again.
 */
#define _GNU_SOURCE
#include <sys/mman.h>
#include <sys/resource.h>
#include <unistd.h>
#include "check.h"
#include "repl.h"

static long minor_faults(void) { struct rusage u; getrusage(RUSAGE_SELF, &u); return u.ru_minflt; }

int main(void)
{
    const int s[] = { 7, 0, 1, 2, 0, 3, 0, 4, 2, 3, 0, 3, 2, 1, 2, 0, 1, 7, 0, 1 };
    int n = sizeof s / sizeof *s;
    CHECK_EQ_INT(simulate(FIFO, s, n, 3), 15);
    CHECK_EQ_INT(simulate(LRU, s, n, 3), 12);
    CHECK_EQ_INT(simulate(OPT, s, n, 3), 9);
    int clock = simulate(CLOCK, s, n, 3);
    CHECK(clock >= 9 && clock <= 15, "clock (%d) sits between OPT and FIFO", clock);

    /* Belady's anomaly: more frames, MORE faults — FIFO only */
    const int b[] = { 1, 2, 3, 4, 1, 2, 5, 1, 2, 3, 4, 5 };
    int m = sizeof b / sizeof *b;
    CHECK_EQ_INT(simulate(FIFO, b, m, 3), 9);
    CHECK_EQ_INT(simulate(FIFO, b, m, 4), 10);
    CHECK_EQ_INT(simulate(LRU, b, m, 3), 10);
    CHECK_EQ_INT(simulate(LRU, b, m, 4), 8);       /* LRU is a stack algorithm: never worse with more memory */
    CHECK(simulate(OPT, b, m, 4) <= simulate(OPT, b, m, 3), "OPT never gets worse with more frames");

    /* LRU's pathology: cycling over frames+1 pages evicts exactly the page needed next, every time */
    int loop[1000];
    for (int i = 0; i < 1000; i++) loop[i] = i % 101;
    int lru = simulate(LRU, loop, 1000, 100), rnd = simulate(RANDOM, loop, 1000, 100), opt = simulate(OPT, loop, 1000, 100);
    printf("  loop over 101 pages with 100 frames: LRU %d, RANDOM %d, OPT %d faults (of 1000)\n", lru, rnd, opt);
    CHECK_EQ_INT(lru, 1000);
    CHECK(rnd < lru / 2, "random replacement avoids the cliff (%d)", rnd);

    /* the real kernel: demand paging with zero-filled anonymous pages */
    long ps = sysconf(_SC_PAGESIZE);
    int pages = 2000;
    char *mem = mmap(NULL, (size_t)pages * ps, PROT_READ | PROT_WRITE, MAP_PRIVATE | MAP_ANONYMOUS, -1, 0);
    madvise(mem, (size_t)pages * ps, MADV_NOHUGEPAGE);     /* one fault per 4 KiB page, not per 2 MiB */
    long f0 = minor_faults();
    for (int i = 0; i < pages; i++) mem[(long)i * ps] = 1;
    long first = minor_faults() - f0;
    f0 = minor_faults();
    for (int i = 0; i < pages; i++) mem[(long)i * ps] = 2;
    long second = minor_faults() - f0;
    madvise(mem, (size_t)pages * ps, MADV_DONTNEED);       /* give the frames back */
    f0 = minor_faults();
    long sum = 0;
    for (int i = 0; i < pages; i++) sum += mem[(long)i * ps];
    long after = minor_faults() - f0;
    printf("  2000 pages: %ld faults on first touch, %ld on second, %ld after MADV_DONTNEED\n", first, second, after);
    CHECK(first >= pages * 9 / 10, "each first touch faults (%ld)", first);
    CHECK(second < 50, "already-present pages don't fault (%ld)", second);
    CHECK(after >= pages * 9 / 10 && sum == 0, "after DONTNEED pages fault in again, zero-filled (%ld, sum %ld)", after, sum);
    munmap(mem, (size_t)pages * ps);
    return check_done();
}
