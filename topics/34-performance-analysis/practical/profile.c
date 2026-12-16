#define _GNU_SOURCE
/*
 * profile — profile a small program with prof.h and print a flat profile, like `perf report --stdio` would.
 * The "program" parses numbers, hashes them and sorts them; can you guess which part is hot before running it?
 *
 *   profile [hz]           (sampling frequency, default 997: an odd number avoids lock-step with periodic work)
 */
#include <time.h>
#include "prof.h"

volatile uint64_t sink;

__attribute__((noinline)) void parse_numbers(char *buf, size_t n, uint64_t *out)
{
    char *p = buf;
    for (size_t i = 0; i < n; i++) out[i] = strtoull(p, &p, 10);
}

__attribute__((noinline)) void hash_numbers(const uint64_t *v, size_t n)
{
    uint64_t h = 1469598103934665603ULL;
    for (int round = 0; round < 40; round++)
        for (size_t i = 0; i < n; i++) h = (h ^ v[i]) * 1099511628211ULL;
    sink = h;
}

int cmp_u64(const void *a, const void *b)
{
    uint64_t x = *(const uint64_t *)a, y = *(const uint64_t *)b;
    return x < y ? -1 : x > y;
}

__attribute__((noinline)) void sort_numbers(uint64_t *v, size_t n) { qsort(v, n, sizeof *v, cmp_u64); }

int main(int argc, char **argv)
{
    int hz = argc > 1 ? atoi(argv[1]) : 997;
    size_t n = 1 << 20;
    char *text = malloc(n * 12);
    uint64_t *nums = malloc(n * sizeof *nums);
    size_t off = 0;
    for (size_t i = 0; i < n; i++) off += (size_t)sprintf(text + off, "%zu ", (i * 2654435761u) % 1000000007u);

    struct timespec c0, c1;
    clock_gettime(CLOCK_PROCESS_CPUTIME_ID, &c0);
    prof_start(hz);
    for (int rep = 0; rep < 5; rep++) {
        parse_numbers(text, n, nums);
        hash_numbers(nums, n);
        sort_numbers(nums, n);
    }
    int total = prof_stop();
    clock_gettime(CLOCK_PROCESS_CPUTIME_ID, &c1);
    double cpu = (double)(c1.tv_sec - c0.tv_sec) + (c1.tv_nsec - c0.tv_nsec) / 1e9;

    static struct prof_entry e[256];
    int k = prof_report(e, 256);
    printf("%d samples in %.2f s of CPU: %.0f Hz achieved (asked for %d; CPU-time timers fire on scheduler ticks)\n\n"
           " %8s %7s  %s\n", total, cpu, total / cpu, hz, "samples",
           "share", "function");
    for (int i = 0; i < k && i < 12; i++)
        printf(" %8d %6.1f%%  %s\n", e[i].samples, 100.0 * e[i].samples / total, e[i].name);
    printf("\n(strtoull and qsort spend most of their time in libc's internal, unexported functions, shown by library\n"
           " name. A flat profile shows where the PC was, not who called it: call-graph profiles (perf record -g) and\n"
           " flame graphs add that.)\n");
    free(text);
    free(nums);
    return 0;
}
