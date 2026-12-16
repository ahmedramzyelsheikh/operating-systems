/* lockbench — cost per critical section for each lock with 1..N threads, and the price of false sharing */
#include <pthread.h>
#include <stdio.h>
#include <time.h>
#include "locks.h"

#define ITERS 1000000
static tas_lock tas; static ticket_lock ticket; static futex_mutex fm;
static pthread_mutex_t pm = PTHREAD_MUTEX_INITIALIZER;
static long shared; static int mode;

static double now(void) { struct timespec t; clock_gettime(CLOCK_MONOTONIC, &t); return t.tv_sec * 1e9 + t.tv_nsec; }

static void *w(void *arg)
{
    long n = (long)arg;
    for (long i = 0; i < n; i++) {
        if (mode == 0) { tas_acquire(&tas); shared++; tas_release(&tas); }
        else if (mode == 1) { ticket_acquire(&ticket); shared++; ticket_release(&ticket); }
        else if (mode == 2) { futex_lock(&fm); shared++; futex_unlock(&fm); }
        else { pthread_mutex_lock(&pm); shared++; pthread_mutex_unlock(&pm); }
    }
    return NULL;
}

struct padded { _Alignas(64) volatile long v; };
static volatile long packed[8];
static struct padded spread[8];
static void *bump_packed(void *a) { long i = (long)a; for (long k = 0; k < 50000000; k++) packed[i]++; return NULL; }
static void *bump_spread(void *a) { long i = (long)a; for (long k = 0; k < 50000000; k++) spread[i].v++; return NULL; }

static double timed(void *(*fn)(void *), int threads, long arg_or_index)
{
    pthread_t t[16];
    double t0 = now();
    for (long i = 0; i < threads; i++) pthread_create(&t[i], NULL, fn, (void *)(arg_or_index < 0 ? i : arg_or_index));
    for (int i = 0; i < threads; i++) pthread_join(t[i], NULL);
    return now() - t0;
}

int main(void)
{
    const char *names[] = { "TAS spinlock", "ticket lock", "futex mutex", "pthread mutex" };
    printf("%-14s %8s %8s %8s %8s  (ns per lock/unlock)\n", "", "1 thr", "2 thr", "4 thr", "8 thr");
    for (mode = 0; mode < 4; mode++) {
        printf("%-14s", names[mode]);
        for (int t = 1; t <= 8; t *= 2) printf(" %8.1f", timed(w, t, ITERS / t) / ITERS);
        putchar('\n');
    }
    printf("\nfalse sharing, 4 threads x 50M increments of their OWN counter:\n");
    printf("  counters in one cache line:      %6.0f ms\n", timed(bump_packed, 4, -1) / 1e6);
    printf("  each counter on its own line:    %6.0f ms\n", timed(bump_spread, 4, -1) / 1e6);
    return 0;
}
