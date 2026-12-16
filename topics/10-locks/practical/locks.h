/*
 * locks.h — three locks built from atomic instructions, smallest first.
 *
 *  tas_lock     test-and-test-and-set spinlock: spin reading (cache-friendly), then try an atomic exchange
 *  ticket_lock  FIFO spinlock: take a number, wait until it's served (fair, no starvation)
 *  futex_mutex  sleeps in the kernel instead of spinning (Drepper's "Futexes Are Tricky", mutex #2/#3):
 *               state 0 = unlocked, 1 = locked with no waiters, 2 = locked and someone may be waiting.
 *               The uncontended path is one atomic instruction; only contention costs a system call.
 */
#ifndef LOCKS_H
#define LOCKS_H

#define _GNU_SOURCE
#include <linux/futex.h>
#include <stdatomic.h>
#include <sys/syscall.h>
#include <unistd.h>

static inline void cpu_relax(void)
{
#if defined(__x86_64__) || defined(__i386__)
    __builtin_ia32_pause();          /* tell the core we're spinning: saves power, helps the SMT sibling */
#elif defined(__aarch64__)
    __asm__ volatile("yield");
#endif
}

/* ---- test-and-test-and-set ---- */
typedef struct { atomic_int held; } tas_lock;

static inline void tas_acquire(tas_lock *l)
{
    for (;;) {
        if (!atomic_exchange_explicit(&l->held, 1, memory_order_acquire)) return;
        while (atomic_load_explicit(&l->held, memory_order_relaxed)) cpu_relax();   /* spin on a cached copy */
    }
}
static inline void tas_release(tas_lock *l) { atomic_store_explicit(&l->held, 0, memory_order_release); }

/* ---- ticket lock ---- */
typedef struct { atomic_uint next, serving; } ticket_lock;

static inline void ticket_acquire(ticket_lock *l)
{
    unsigned me = atomic_fetch_add_explicit(&l->next, 1, memory_order_relaxed);
    while (atomic_load_explicit(&l->serving, memory_order_acquire) != me) cpu_relax();
}
static inline void ticket_release(ticket_lock *l)
{
    atomic_fetch_add_explicit(&l->serving, 1, memory_order_release);
}

/* ---- futex mutex ---- */
typedef struct { atomic_int state; atomic_long sleeps; } futex_mutex;

static inline long futex(atomic_int *addr, int op, int val)
{
    return syscall(SYS_futex, addr, op, val, NULL, NULL, 0);
}

static inline void futex_lock(futex_mutex *m)
{
    int c = 0;
    if (atomic_compare_exchange_strong_explicit(&m->state, &c, 1, memory_order_acquire, memory_order_relaxed))
        return;                                       /* fast path: 0 → 1, no system call */
    if (c != 2) c = atomic_exchange_explicit(&m->state, 2, memory_order_acquire);
    while (c != 0) {                                  /* mark "contended", then sleep while it stays 2 */
        atomic_fetch_add_explicit(&m->sleeps, 1, memory_order_relaxed);
        futex(&m->state, FUTEX_WAIT_PRIVATE, 2);      /* returns immediately if state is no longer 2 */
        c = atomic_exchange_explicit(&m->state, 2, memory_order_acquire);
    }
}

static inline void futex_unlock(futex_mutex *m)
{
    if (atomic_fetch_sub_explicit(&m->state, 1, memory_order_release) != 1) {
        atomic_store_explicit(&m->state, 0, memory_order_release);
        futex(&m->state, FUTEX_WAKE_PRIVATE, 1);      /* someone may be sleeping: wake one */
    }
}

#endif
