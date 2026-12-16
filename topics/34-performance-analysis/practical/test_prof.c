#define _GNU_SOURCE
/*
 * test_prof — a sampling profiler finds the hot spot: work_heavy does three times the work of work_light, so it
 * should collect about three quarters of the samples. More samples → a better estimate; the error shrinks like
 * 1/sqrt(samples), which is why perf's default is ~4000 Hz and why short runs give noisy profiles.
 */
#include <time.h>
#include "check.h"
#include "prof.h"

volatile uint64_t sink;

__attribute__((noinline)) void work_heavy(uint64_t iters)
{
    uint64_t x = 88172645463325252ULL;
    for (uint64_t i = 0; i < iters; i++) { x ^= x << 13; x ^= x >> 7; x ^= x << 17; }
    sink = x;
}

__attribute__((noinline)) void work_light(uint64_t iters)
{
    uint64_t x = 0x9E3779B97F4A7C15ULL;
    for (uint64_t i = 0; i < iters; i++) { x ^= x << 13; x ^= x >> 7; x ^= x << 17; }
    sink = x;
}

static double now(void)
{
    struct timespec ts;
    clock_gettime(CLOCK_MONOTONIC, &ts);
    return ts.tv_sec + ts.tv_nsec / 1e9;
}

int main(void)
{
    /* calibrate: how many iterations take ~40 ms here? */
    uint64_t k = 1000000;
    for (;;) {
        double t = now();
        work_light(k);
        if (now() - t > 0.04) break;
        k *= 2;
    }

    prof_start(1000);
    for (int round = 0; round < 15; round++) { /* interleave, so frequency changes affect both alike */
        work_heavy(3 * k);
        work_light(k);
    }
    int total = prof_stop();

    struct prof_entry e[64];
    int n = prof_report(e, 64);
    int heavy = prof_samples(e, n, "work_heavy"), light = prof_samples(e, n, "work_light");
    printf("  %d samples:", total);
    for (int i = 0; i < n && i < 4; i++) printf("  %s %d", e[i].name, e[i].samples);
    printf("\n");

    CHECK(total >= 100, "the timer fired (%d samples in ~2.4 s of CPU)", total);
    CHECK(n >= 1 && strcmp(e[0].name, "work_heavy") == 0, "the hottest function is work_heavy (got %s)", n ? e[0].name : "-");
    CHECK(heavy + light >= total * 0.9, "nearly all samples land in the two workers (%d of %d)", heavy + light, total);
    double share = heavy + light ? (double)heavy / (heavy + light) : 0;
    CHECK(share > 0.62 && share < 0.88, "work_heavy's share ≈ 3/4 (%.2f)", share);
    return check_done();
}
