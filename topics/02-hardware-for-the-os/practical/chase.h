/*
 * chase.h — measure memory latency by pointer chasing.
 *
 * We build a random cyclic permutation over N cache-line-sized slots (Sattolo's algorithm guarantees one single
 * cycle), then follow it: each load depends on the previous one, so the CPU can't overlap them, and the hardware
 * prefetcher can't guess the next address. The time per step is the load-to-use latency of whatever level of the
 * hierarchy the working set fits in: L1, L2, L3 or DRAM.
 */
#ifndef CHASE_H
#define CHASE_H

#include <stdint.h>
#include <stdlib.h>
#include <time.h>

#define LINE 64

struct slot { struct slot *next; char pad[LINE - sizeof(struct slot *)]; };

static inline uint64_t xorshift(uint64_t *s)
{
    *s ^= *s << 13; *s ^= *s >> 7; *s ^= *s << 17;
    return *s;
}

/* Sattolo's algorithm: a uniformly random permutation that is a single cycle of length n. */
static inline struct slot *build_cycle(size_t n, uint64_t seed)
{
    struct slot *slots = aligned_alloc(LINE, n * sizeof *slots);
    size_t *order = malloc(n * sizeof *order);
    if (!slots || !order) abort();
    for (size_t i = 0; i < n; i++) order[i] = i;
    for (size_t i = n - 1; i > 0; i--) {
        size_t j = xorshift(&seed) % i;          /* j < i, never i: that's what makes it one cycle */
        size_t t = order[i]; order[i] = order[j]; order[j] = t;
    }
    for (size_t i = 0; i < n; i++) slots[order[i]].next = &slots[order[(i + 1) % n]];
    free(order);
    return slots;
}

static inline size_t cycle_length(struct slot *start)
{
    size_t len = 0;
    struct slot *p = start;
    do { p = p->next; len++; } while (p != start);
    return len;
}

static inline double now_ns(void)
{
    struct timespec ts;
    clock_gettime(CLOCK_MONOTONIC, &ts);
    return ts.tv_sec * 1e9 + ts.tv_nsec;
}

/* Average nanoseconds per dependent load for a working set of `bytes`. */
static inline double chase_ns(size_t bytes, size_t steps)
{
    size_t n = bytes / LINE;
    struct slot *slots = build_cycle(n, 0x9E3779B97F4A7C15ull);
    struct slot *volatile sink;
    struct slot *p = slots;
    for (size_t i = 0; i < n; i++) p = p->next;  /* warm up: touch every line once */
    double t0 = now_ns();
    for (size_t i = 0; i < steps; i++) p = p->next;
    double t1 = now_ns();
    sink = p;
    (void)sink;
    free(slots);
    return (t1 - t0) / steps;
}

#endif
