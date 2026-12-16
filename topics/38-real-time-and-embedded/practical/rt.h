/* rt.h — measure wake-up latency the way cyclictest does: sleep until an absolute deadline with clock_nanosleep,
 * read the clock on waking, and record how late we were. Run it in a thread with a chosen scheduling policy. */
#ifndef RT_H
#define RT_H

#ifndef _GNU_SOURCE
#define _GNU_SOURCE
#endif
#include <errno.h>
#include <pthread.h>
#include <sched.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include <time.h>

#define NS_PER_S 1000000000L

static inline long ts_ns(const struct timespec *t) { return t->tv_sec * NS_PER_S + t->tv_nsec; }

static inline void ts_add_ns(struct timespec *t, long ns)
{
    t->tv_nsec += ns;
    while (t->tv_nsec >= NS_PER_S) { t->tv_nsec -= NS_PER_S; t->tv_sec++; }
}

/* sleep `loops` times, `interval_ns` apart (absolute deadlines: no drift), storing each wake-up's lateness in ns */
static inline void measure_latency(long interval_ns, int loops, long *late)
{
    struct timespec next, now;
    clock_gettime(CLOCK_MONOTONIC, &next);
    for (int i = 0; i < loops; i++) {
        ts_add_ns(&next, interval_ns);
        while (clock_nanosleep(CLOCK_MONOTONIC, TIMER_ABSTIME, &next, NULL) == EINTR) {}
        clock_gettime(CLOCK_MONOTONIC, &now);
        late[i] = ts_ns(&now) - ts_ns(&next);
    }
}

struct lat_stats { long min, p50, p99, max; double avg; };

static int lat_cmp(const void *a, const void *b)
{
    long x = *(const long *)a, y = *(const long *)b;
    return x < y ? -1 : x > y;
}

static inline struct lat_stats lat_summary(const long *v, int n)
{
    long *s = malloc((size_t)n * sizeof *s);
    memcpy(s, v, (size_t)n * sizeof *s);
    qsort(s, (size_t)n, sizeof *s, lat_cmp);
    struct lat_stats r = {s[0], s[n / 2], s[(long)n * 99 / 100], s[n - 1], 0};
    for (int i = 0; i < n; i++) r.avg += s[i];
    r.avg /= n;
    free(s);
    return r;
}

/* run measure_latency in a new thread with the given policy and priority (SCHED_OTHER: prio 0) */
struct lat_job { long interval_ns; int loops; long *late; };

static void *lat_thread(void *arg)
{
    struct lat_job *j = arg;
    measure_latency(j->interval_ns, j->loops, j->late);
    return NULL;
}

/* 0, or an errno (EPERM: real-time priorities need CAP_SYS_NICE or RLIMIT_RTPRIO) */
static inline int run_latency_thread(int policy, int prio, struct lat_job *job)
{
    pthread_attr_t a;
    pthread_attr_init(&a);
    struct sched_param sp = {.sched_priority = prio};
    pthread_attr_setinheritsched(&a, PTHREAD_EXPLICIT_SCHED);
    pthread_attr_setschedpolicy(&a, policy);
    pthread_attr_setschedparam(&a, &sp);
    pthread_t t;
    int rc = pthread_create(&t, &a, lat_thread, job);
    pthread_attr_destroy(&a);
    if (rc) return rc;
    pthread_join(t, NULL);
    return 0;
}

static inline void print_stats(const char *label, struct lat_stats s)
{
    printf("  %-34s min %6.1f  avg %7.1f  p50 %7.1f  p99 %8.1f  max %8.1f µs\n", label, s.min / 1e3, s.avg / 1e3,
           s.p50 / 1e3, s.p99 / 1e3, s.max / 1e3);
}

#endif
