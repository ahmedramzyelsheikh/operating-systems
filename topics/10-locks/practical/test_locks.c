/*
 * test_locks — a shared counter incremented by 8 threads:
 *   without a lock, increments are lost (read-modify-write races);
 *   with each lock, the total is exact; the ticket lock serves in arrival order;
 *   the futex mutex never sleeps when uncontended.
 */
#include <pthread.h>
#include "check.h"
#include "locks.h"

#define THREADS 8
#define ITERS 200000

static volatile long counter;                     /* volatile: really load and store every time, as racy code does */
static tas_lock tas;
static ticket_lock ticket;
static futex_mutex fm;
static pthread_mutex_t pm = PTHREAD_MUTEX_INITIALIZER;
static int mode;
static pthread_barrier_t start_line;          /* all threads start together, so they really overlap */

static void *worker(void *arg)
{
    (void)arg;
    pthread_barrier_wait(&start_line);
    for (int i = 0; i < ITERS; i++) {
        switch (mode) {
        case 0: counter++; break;                                             /* load, add, store: racy */
        case 1: tas_acquire(&tas); counter++; tas_release(&tas); break;
        case 2: ticket_acquire(&ticket); counter++; ticket_release(&ticket); break;
        case 3: futex_lock(&fm); counter++; futex_unlock(&fm); break;
        case 4: pthread_mutex_lock(&pm); counter++; pthread_mutex_unlock(&pm); break;
        }
    }
    return NULL;
}

/* Spinlocks get as many threads as CPUs (at least 2): with more spinners than CPUs, a preempted holder or, for the
   FIFO ticket lock, a preempted NEXT waiter makes everyone spin through whole time slices. Sleeping locks get 8. */
static int nthreads(int m)
{
    long cpus = sysconf(_SC_NPROCESSORS_ONLN);
    int spin = (m == 1 || m == 2);
    return spin ? (int)(cpus < 2 ? 2 : cpus < THREADS ? cpus : THREADS) : THREADS;
}

static long run(int m)
{
    pthread_t t[THREADS];
    int n = nthreads(m);
    counter = 0;
    mode = m;
    pthread_barrier_init(&start_line, NULL, (unsigned)n);
    for (int i = 0; i < n; i++) pthread_create(&t[i], NULL, worker, NULL);
    for (int i = 0; i < n; i++) pthread_join(t[i], NULL);
    pthread_barrier_destroy(&start_line);
    return counter;
}

int main(void)
{
    const long expected = (long)THREADS * ITERS;
    long racy = run(0);
    for (int attempt = 1; attempt < 10 && racy == expected; attempt++) racy = run(0);   /* a race is likely, not certain */
    printf("  no lock: %ld of %ld increments survived (%.1f%% lost)\n", racy, expected, 100.0 * (expected - racy) / expected);
    if (sysconf(_SC_NPROCESSORS_ONLN) > 1)
        CHECK(racy < expected, "with several CPUs, unsynchronised increments get lost");

    CHECK_EQ_INT(run(1), (long)nthreads(1) * ITERS);
    CHECK_EQ_INT(run(2), (long)nthreads(2) * ITERS);
    CHECK_EQ_INT(run(3), expected);
    CHECK_EQ_INT(run(4), expected);
    printf("  futex mutex slept %ld times under contention\n", atomic_load(&fm.sleeps));

    /* uncontended: the futex mutex is one atomic op each way, never a system call */
    futex_mutex solo = {0};
    for (int i = 0; i < 1000000; i++) { futex_lock(&solo); futex_unlock(&solo); }
    CHECK_EQ_INT(atomic_load(&solo.sleeps), 0);
    CHECK_EQ_INT(atomic_load(&solo.state), 0);

    /* ticket lock fairness: tickets are served strictly in the order they were taken */
    ticket_lock tl = {0};
    unsigned a = atomic_fetch_add(&tl.next, 1), b = atomic_fetch_add(&tl.next, 1);
    CHECK(a == 0 && b == 1 && atomic_load(&tl.serving) == 0, "first ticket is served first");
    ticket_release(&tl);
    CHECK_EQ_INT(atomic_load(&tl.serving), b);
    return check_done();
}
