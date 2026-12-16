/*
 * litmus — the store-buffering (SB) litmus test, run for real:
 *      x = y = 0
 *      T1: x = 1; r1 = y;        T2: y = 1; r2 = x;
 * Can both r1 and r2 be 0? Under sequential consistency, no. On real x86 CPUs, YES: each store sits in its core's
 * store buffer while the following load reads the old value from cache. A seq_cst fence between them forbids it.
 */
#include <pthread.h>
#include <stdatomic.h>
#include <stdio.h>

#define N 200000
static atomic_int x, y, arrive;
static int r1[N], r2[N], use_fence;

static void barrier(int round) { atomic_fetch_add(&arrive, 1); while (atomic_load(&arrive) < 2 * round) {} }

static void *t1(void *arg)
{
    (void)arg;
    for (int i = 0; i < N; i++) {
        barrier(3 * i + 1);
        atomic_store_explicit(&x, 1, memory_order_relaxed);
        if (use_fence) atomic_thread_fence(memory_order_seq_cst);
        r1[i] = atomic_load_explicit(&y, memory_order_relaxed);
        barrier(3 * i + 2);
        atomic_store_explicit(&x, 0, memory_order_relaxed);
        barrier(3 * i + 3);
    }
    return NULL;
}

static void *t2(void *arg)
{
    (void)arg;
    for (int i = 0; i < N; i++) {
        barrier(3 * i + 1);
        atomic_store_explicit(&y, 1, memory_order_relaxed);
        if (use_fence) atomic_thread_fence(memory_order_seq_cst);
        r2[i] = atomic_load_explicit(&x, memory_order_relaxed);
        barrier(3 * i + 2);
        atomic_store_explicit(&y, 0, memory_order_relaxed);
        barrier(3 * i + 3);
    }
    return NULL;
}

int run(int fence)
{
    pthread_t a, b;
    use_fence = fence;
    atomic_store(&arrive, 0);
    pthread_create(&a, NULL, t1, NULL);
    pthread_create(&b, NULL, t2, NULL);
    pthread_join(a, NULL);
    pthread_join(b, NULL);
    int both_zero = 0;
    for (int i = 0; i < N; i++) both_zero += (r1[i] == 0 && r2[i] == 0);
    return both_zero;
}

#ifndef LITMUS_NO_MAIN
int main(void)
{
    printf("store buffering, %d runs:\n", N);
    printf("  relaxed (no fence):  r1 = r2 = 0 observed %d times\n", run(0));
    printf("  seq_cst fence:       r1 = r2 = 0 observed %d times\n", run(1));
    return 0;
}
#endif
