/* psum — sum 200 million numbers with 1, 2, 4, ... threads and print the speedup. */
#include <pthread.h>
#include <stdio.h>
#include <stdlib.h>
#include <time.h>
#include <unistd.h>

#define N 200000000L

struct part { long from, to; long long sum; };

static void *work(void *arg)
{
    struct part *p = arg;
    long long s = 0;
    for (long i = p->from; i < p->to; i++) s += i % 7;   /* cheap, unvectorisable-enough work */
    p->sum = s;
    return NULL;
}

static double run(int threads)
{
    pthread_t t[64];
    struct part parts[64];
    struct timespec a, b;
    clock_gettime(CLOCK_MONOTONIC, &a);
    for (int i = 0; i < threads; i++) {
        parts[i] = (struct part){ N * i / threads, N * (i + 1) / threads, 0 };
        pthread_create(&t[i], NULL, work, &parts[i]);
    }
    long long total = 0;
    for (int i = 0; i < threads; i++) { pthread_join(t[i], NULL); total += parts[i].sum; }
    clock_gettime(CLOCK_MONOTONIC, &b);
    if (total < 0) puts("impossible");
    return (b.tv_sec - a.tv_sec) + (b.tv_nsec - a.tv_nsec) / 1e9;
}

int main(void)
{
    long cpus = sysconf(_SC_NPROCESSORS_ONLN);
    double base = run(1);
    printf("%d thread(s): %.3f s\n", 1, base);
    for (int t = 2; t <= 2 * cpus && t <= 64; t *= 2) {
        double s = run(t);
        printf("%d thread(s): %.3f s  speedup %.2fx\n", t, s, base / s);
    }
    printf("(%ld CPUs online: beyond that, more threads can't help a CPU-bound task)\n", cpus);
    return 0;
}
