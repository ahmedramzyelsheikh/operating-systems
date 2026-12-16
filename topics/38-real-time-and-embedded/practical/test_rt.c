/*
 * test_rt — real-time behaviour on a general-purpose kernel:
 *   absolute-deadline sleeps never wake early, only late (that lateness is the latency to minimise);
 *   timer slack lets the kernel delay wake-ups to batch them (power over punctuality);
 *   as root: under CPU load, a SCHED_FIFO thread keeps low latency while a normal thread suffers;
 *   and the Mars Pathfinder bug: priority inversion with a plain mutex, fixed by a priority-inheritance mutex.
 */
#define _GNU_SOURCE
#include <stdatomic.h>
#include <sys/prctl.h>
#include <unistd.h>
#include "check.h"
#include "rt.h"

#define MS 1000000L

/* ---- load ---- */
static atomic_int stop_hogs;
static void *hog(void *arg)
{
    (void)arg;
    volatile unsigned long x = 0;
    while (!atomic_load_explicit(&stop_hogs, memory_order_relaxed)) x++;
    return NULL;
}

/* ---- priority inversion ---- */
static pthread_mutex_t m;
static atomic_int low_has_lock;
static double high_wait_ms;

static long now_ns(clockid_t c)
{
    struct timespec t;
    clock_gettime(c, &t);
    return ts_ns(&t);
}

static void *low_fn(void *arg)
{
    (void)arg;
    pthread_mutex_lock(&m);
    atomic_store(&low_has_lock, 1);
    long t0 = now_ns(CLOCK_THREAD_CPUTIME_ID);
    while (now_ns(CLOCK_THREAD_CPUTIME_ID) - t0 < 20 * MS) {} /* 20 ms of work inside the critical section */
    pthread_mutex_unlock(&m);
    return NULL;
}

static void *high_fn(void *arg)
{
    (void)arg;
    long t0 = now_ns(CLOCK_MONOTONIC);
    pthread_mutex_lock(&m);
    high_wait_ms = (now_ns(CLOCK_MONOTONIC) - t0) / 1e6;
    pthread_mutex_unlock(&m);
    return NULL;
}

static void *medium_fn(void *arg)
{
    (void)arg;
    long t0 = now_ns(CLOCK_MONOTONIC);
    while (now_ns(CLOCK_MONOTONIC) - t0 < 200 * MS) {} /* 200 ms of unrelated CPU-bound work */
    return NULL;
}

static int start_rt(pthread_t *t, void *(*fn)(void *), int prio, int cpu)
{
    pthread_attr_t a;
    pthread_attr_init(&a);
    struct sched_param sp = {.sched_priority = prio};
    pthread_attr_setinheritsched(&a, PTHREAD_EXPLICIT_SCHED);
    pthread_attr_setschedpolicy(&a, SCHED_FIFO);
    pthread_attr_setschedparam(&a, &sp);
    cpu_set_t set;
    CPU_ZERO(&set);
    CPU_SET(cpu, &set);
    pthread_attr_setaffinity_np(&a, sizeof set, &set);
    int rc = pthread_create(t, &a, fn, NULL);
    pthread_attr_destroy(&a);
    return rc;
}

/* low (FIFO 10) takes the lock; high (FIFO 30) blocks on it; medium (FIFO 20) then runs — all on CPU 0 */
static double inversion(int protocol)
{
    pthread_mutexattr_t ma;
    pthread_mutexattr_init(&ma);
    pthread_mutexattr_setprotocol(&ma, protocol);
    pthread_mutex_init(&m, &ma);
    atomic_store(&low_has_lock, 0);
    pthread_t lo, hi, med;
    start_rt(&lo, low_fn, 10, 0);
    while (!atomic_load(&low_has_lock)) usleep(100);
    start_rt(&hi, high_fn, 30, 0);
    usleep(1000);
    start_rt(&med, medium_fn, 20, 0);
    pthread_join(hi, NULL);
    pthread_join(med, NULL);
    pthread_join(lo, NULL);
    pthread_mutex_destroy(&m);
    return high_wait_ms;
}

int main(void)
{
    static long late[4000];
    measure_latency(1 * MS, 1000, late);
    struct lat_stats idle = lat_summary(late, 1000);
    print_stats("SCHED_OTHER, 1 ms period", idle);
    CHECK(idle.min >= 0, "an absolute-deadline sleep never wakes early (min %ld ns)", idle.min);
    CHECK(idle.p50 < 2 * MS, "median lateness is well under a period here (%.1f µs)", idle.p50 / 1e3);

    prctl(PR_SET_TIMERSLACK, 1UL, 0, 0, 0);
    measure_latency(1 * MS, 300, late);
    struct lat_stats tight = lat_summary(late, 300);
    prctl(PR_SET_TIMERSLACK, 2UL * MS, 0, 0, 0);
    measure_latency(5 * MS, 200, late);
    struct lat_stats loose = lat_summary(late, 200);
    prctl(PR_SET_TIMERSLACK, 0UL, 0, 0, 0); /* back to the default (50 µs) */
    print_stats("timer slack 1 ns", tight);
    print_stats("timer slack 2 ms", loose);
    CHECK(loose.p50 > 1 * MS, "with 2 ms of slack the kernel defers wake-ups (median %.0f µs)", loose.p50 / 1e3);
    CHECK(tight.p50 < loose.p50, "1 ns of slack wakes far sooner (%.0f vs %.0f µs)", tight.p50 / 1e3, loose.p50 / 1e3);

    struct lat_job probe = {1 * MS, 5, late};
    int rc = run_latency_thread(SCHED_FIFO, 80, &probe);
    if (rc == EPERM) {
        printf("  (SCHED_FIFO needs root or RLIMIT_RTPRIO: real-time checks skipped; test.sh reruns as root)\n");
        return check_done();
    }
    CHECK(rc == 0, "SCHED_FIFO thread: %s", strerror(rc));

    int ncpu = (int)sysconf(_SC_NPROCESSORS_ONLN), nhog = 2 * ncpu > 64 ? 64 : 2 * ncpu;
    pthread_t hogs[64];
    atomic_store(&stop_hogs, 0);
    for (int i = 0; i < nhog; i++) pthread_create(&hogs[i], NULL, hog, NULL);
    struct lat_job jo = {500000, 2000, late}, jf = {500000, 2000, late + 2000};
    run_latency_thread(SCHED_OTHER, 0, &jo);
    run_latency_thread(SCHED_FIFO, 80, &jf);
    atomic_store(&stop_hogs, 1);
    for (int i = 0; i < nhog; i++) pthread_join(hogs[i], NULL);
    struct lat_stats so = lat_summary(late, 2000), sf = lat_summary(late + 2000, 2000);
    printf("  with %d CPU hogs on %d CPUs:\n", nhog, ncpu);
    print_stats("SCHED_OTHER under load", so);
    print_stats("SCHED_FIFO 80 under load", sf);
    CHECK(sf.p99 < so.p99, "SCHED_FIFO preempts the hogs: p99 %.0f µs vs %.0f µs", sf.p99 / 1e3, so.p99 / 1e3);
    CHECK(sf.p50 < 1 * MS, "FIFO median stays sub-millisecond under load (%.0f µs)", sf.p50 / 1e3);

    if (ncpu >= 2) {
        struct sched_param sp = {.sched_priority = 50};
        cpu_set_t set;
        CPU_ZERO(&set);
        CPU_SET(1, &set);
        pthread_setaffinity_np(pthread_self(), sizeof set, &set); /* orchestrate from CPU 1 */
        pthread_setschedparam(pthread_self(), SCHED_FIFO, &sp);
        double plain = inversion(PTHREAD_PRIO_NONE);
        double pi = inversion(PTHREAD_PRIO_INHERIT);
        sp.sched_priority = 0;
        pthread_setschedparam(pthread_self(), SCHED_OTHER, &sp);
        printf("  priority inversion: the high-priority thread waited %.0f ms with a plain mutex, %.0f ms with "
               "PTHREAD_PRIO_INHERIT\n", plain, pi);
        CHECK(plain > 150, "plain mutex: medium-priority work delays the high-priority thread (%.0f ms)", plain);
        CHECK(pi < 80, "priority inheritance: low is boosted, finishes its 20 ms, high proceeds (%.0f ms)", pi);
    }
    return check_done();
}
