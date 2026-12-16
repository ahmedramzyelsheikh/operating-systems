/*
 * cyclic — a small cyclictest: measure how late a periodic thread wakes up.
 *
 *   cyclic [-i interval_us] [-l loops] [-p fifo_priority] [-m]
 *     -p N   run the measuring thread as SCHED_FIFO priority N (needs root or RLIMIT_RTPRIO)
 *     -m     mlockall() first, so page faults can't add latency
 *   Try it idle, then with load:  stress-ng --cpu 0 &   or   make -j  in another terminal.
 */
#define _GNU_SOURCE
#include <sys/mman.h>
#include <unistd.h>
#include "rt.h"

int main(int argc, char **argv)
{
    long interval_us = 1000;
    int loops = 5000, prio = 0, lock = 0, opt;
    while ((opt = getopt(argc, argv, "i:l:p:m")) != -1) {
        if (opt == 'i') interval_us = atol(optarg);
        else if (opt == 'l') loops = atoi(optarg);
        else if (opt == 'p') prio = atoi(optarg);
        else if (opt == 'm') lock = 1;
        else { fprintf(stderr, "usage: %s [-i us] [-l loops] [-p prio] [-m]\n", argv[0]); return 2; }
    }
    if (lock && mlockall(MCL_CURRENT | MCL_FUTURE)) perror("mlockall");
    long *late = calloc((size_t)loops, sizeof *late);
    struct lat_job job = {interval_us * 1000, loops, late};
    int rc = run_latency_thread(prio ? SCHED_FIFO : SCHED_OTHER, prio, &job);
    if (rc) { fprintf(stderr, "cyclic: %s for SCHED_FIFO %d: %s\n", "pthread_create", prio, strerror(rc)); return 1; }

    struct lat_stats s = lat_summary(late, loops);
    printf("%d wake-ups every %ld µs, %s%s\n", loops, interval_us, prio ? "SCHED_FIFO" : "SCHED_OTHER",
           lock ? ", memory locked" : "");
    print_stats("lateness", s);
    /* a log-scale histogram */
    long edges[] = {10, 20, 50, 100, 200, 500, 1000, 2000, 5000, 10000, 1L << 40};
    int counts[11] = {0};
    for (int i = 0; i < loops; i++)
        for (int b = 0; b < 11; b++)
            if (late[i] / 1000 < edges[b]) { counts[b]++; break; }
    long lo = 0;
    for (int b = 0; b < 11; b++) {
        if (counts[b]) {
            int bar = (int)(50.0 * counts[b] / loops + 0.999);
            char hi[16];
            if (b == 10) snprintf(hi, sizeof hi, "inf");
            else snprintf(hi, sizeof hi, "%ld", edges[b]);
            printf("  %6ld–%-6s µs %6d ", lo, hi, counts[b]);
            for (int k = 0; k < bar; k++) putchar('#');
            putchar('\n');
        }
        lo = edges[b];
    }
    FILE *f = fopen("/sys/kernel/realtime", "r");
    printf("kernel: %s\n", f ? "PREEMPT_RT" : "not PREEMPT_RT (check uname -v for PREEMPT_DYNAMIC)");
    if (f) fclose(f);
    free(late);
    return 0;
}
