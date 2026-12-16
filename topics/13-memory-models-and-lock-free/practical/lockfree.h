/*
 * lockfree.h — three classic lock-free structures in C11 atomics.
 *
 *  spsc   single-producer/single-consumer ring: each index is written by one side only; release/acquire make the
 *         slot's contents visible before the index that publishes it.
 *  stack  Treiber stack over a node pool. The head packs (tag << 32 | index); every successful CAS bumps the tag,
 *         so a head that was popped and pushed back (A → B → A) no longer compares equal: no ABA.
 *  seqlock  writers make the sequence odd while writing; readers retry if it was odd or changed.
 */
#ifndef LOCKFREE_H
#define LOCKFREE_H

#include <stdatomic.h>
#include <stdint.h>

/* ---- SPSC ring ---- */
#define SPSC_CAP 1024                          /* power of two */
struct spsc {
    _Alignas(64) atomic_size_t head;           /* written by the consumer only */
    _Alignas(64) atomic_size_t tail;           /* written by the producer only (separate cache lines) */
    _Alignas(64) long slot[SPSC_CAP];
};

static inline int spsc_push(struct spsc *q, long v)
{
    size_t t = atomic_load_explicit(&q->tail, memory_order_relaxed);
    if (t - atomic_load_explicit(&q->head, memory_order_acquire) == SPSC_CAP) return 0;   /* full */
    q->slot[t % SPSC_CAP] = v;                                                           /* 1. write the data */
    atomic_store_explicit(&q->tail, t + 1, memory_order_release);                        /* 2. then publish it */
    return 1;
}

static inline int spsc_pop(struct spsc *q, long *v)
{
    size_t h = atomic_load_explicit(&q->head, memory_order_relaxed);
    if (h == atomic_load_explicit(&q->tail, memory_order_acquire)) return 0;             /* empty */
    *v = q->slot[h % SPSC_CAP];                                   /* acquire above makes this read see the data */
    atomic_store_explicit(&q->head, h + 1, memory_order_release);                        /* free the slot */
    return 1;
}

/* ---- Treiber stack with tagged indices ---- */
#define NIL 0xFFFFFFFFu
struct lf_node { uint32_t next; long value; };
struct lf_stack { _Atomic uint64_t head; struct lf_node *pool; };

static inline uint64_t pack(uint32_t tag, uint32_t idx) { return ((uint64_t)tag << 32) | idx; }
static inline uint32_t idx_of(uint64_t h) { return (uint32_t)h; }
static inline uint32_t tag_of(uint64_t h) { return (uint32_t)(h >> 32); }

static inline void lf_push(struct lf_stack *s, uint32_t i)
{
    uint64_t old = atomic_load_explicit(&s->head, memory_order_relaxed);
    do {
        __atomic_store_n(&s->pool[i].next, idx_of(old), __ATOMIC_RELAXED);
    } while (!atomic_compare_exchange_weak_explicit(&s->head, &old, pack(tag_of(old) + 1, i),
                                                    memory_order_release, memory_order_relaxed));
}

static inline uint32_t lf_pop(struct lf_stack *s)
{
    uint64_t old = atomic_load_explicit(&s->head, memory_order_acquire);
    for (;;) {
        uint32_t i = idx_of(old);
        if (i == NIL) return NIL;
        uint32_t next = __atomic_load_n(&s->pool[i].next, __ATOMIC_RELAXED);   /* may be stale: the CAS decides */
        if (atomic_compare_exchange_weak_explicit(&s->head, &old, pack(tag_of(old) + 1, next),
                                                  memory_order_acquire, memory_order_acquire))
            return i;
    }
}

/* ---- seqlock protecting a pair that must be read consistently ---- */
struct seqpair { atomic_uint seq; atomic_long a, b; };

static inline void seq_write(struct seqpair *p, long a, long b)       /* single writer */
{
    unsigned s = atomic_load_explicit(&p->seq, memory_order_relaxed);
    atomic_store_explicit(&p->seq, s + 1, memory_order_relaxed);       /* odd: write in progress */
    atomic_thread_fence(memory_order_release);
    atomic_store_explicit(&p->a, a, memory_order_relaxed);
    atomic_store_explicit(&p->b, b, memory_order_relaxed);
    atomic_store_explicit(&p->seq, s + 2, memory_order_release);       /* even again: done */
}

static inline void seq_read(struct seqpair *p, long *a, long *b)
{
    unsigned s1, s2;
    do {
        s1 = atomic_load_explicit(&p->seq, memory_order_acquire);
        *a = atomic_load_explicit(&p->a, memory_order_relaxed);
        *b = atomic_load_explicit(&p->b, memory_order_relaxed);
        atomic_thread_fence(memory_order_acquire);
        s2 = atomic_load_explicit(&p->seq, memory_order_relaxed);
    } while ((s1 & 1) || s1 != s2);                                    /* retry if a write overlapped */
}

#endif
