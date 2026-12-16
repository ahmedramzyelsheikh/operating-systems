/*
 * sync.h — the classic synchronisation patterns, each built from one mutex and condition variables
 * (a "monitor": shared state + a lock + conditions to wait on).
 *
 * The rule that makes all of them correct: wait in a WHILE loop that re-checks the condition.
 * pthread condition variables have Mesa semantics: a signal is a hint, not a hand-off. By the time the waiter
 * runs, another thread may have taken the item, and wake-ups can even be spurious.
 */
#ifndef SYNC_H
#define SYNC_H

#include <pthread.h>

/* ---- bounded buffer (producer–consumer) ---- */
#define BB_CAP 16
struct bbuf {
    pthread_mutex_t m;
    pthread_cond_t not_full, not_empty;
    long items[BB_CAP];
    int head, count;
};

static inline void bb_init(struct bbuf *b)
{
    pthread_mutex_init(&b->m, NULL);
    pthread_cond_init(&b->not_full, NULL);
    pthread_cond_init(&b->not_empty, NULL);
    b->head = b->count = 0;
}

static inline void bb_put(struct bbuf *b, long v)
{
    pthread_mutex_lock(&b->m);
    while (b->count == BB_CAP) pthread_cond_wait(&b->not_full, &b->m);   /* releases m while asleep */
    b->items[(b->head + b->count++) % BB_CAP] = v;
    pthread_cond_signal(&b->not_empty);
    pthread_mutex_unlock(&b->m);
}

static inline long bb_get(struct bbuf *b)
{
    pthread_mutex_lock(&b->m);
    while (b->count == 0) pthread_cond_wait(&b->not_empty, &b->m);
    long v = b->items[b->head];
    b->head = (b->head + 1) % BB_CAP;
    b->count--;
    pthread_cond_signal(&b->not_full);
    pthread_mutex_unlock(&b->m);
    return v;
}

/* ---- a counting semaphore made from a mutex and a condition variable ---- */
struct csem { pthread_mutex_t m; pthread_cond_t c; int value; };

static inline void csem_init(struct csem *s, int v) { pthread_mutex_init(&s->m, NULL); pthread_cond_init(&s->c, NULL); s->value = v; }
static inline void csem_wait(struct csem *s)
{
    pthread_mutex_lock(&s->m);
    while (s->value <= 0) pthread_cond_wait(&s->c, &s->m);
    s->value--;
    pthread_mutex_unlock(&s->m);
}
static inline void csem_post(struct csem *s)
{
    pthread_mutex_lock(&s->m);
    s->value++;
    pthread_cond_signal(&s->c);
    pthread_mutex_unlock(&s->m);
}

/* ---- readers–writer lock, writer-preferring: once a writer waits, new readers queue behind it ---- */
struct rwlock {
    pthread_mutex_t m;
    pthread_cond_t readers_ok, writer_ok;
    int active_readers, active_writer, waiting_writers;
};

static inline void rw_init(struct rwlock *l)
{
    pthread_mutex_init(&l->m, NULL);
    pthread_cond_init(&l->readers_ok, NULL);
    pthread_cond_init(&l->writer_ok, NULL);
    l->active_readers = l->active_writer = l->waiting_writers = 0;
}
static inline void rw_rdlock(struct rwlock *l)
{
    pthread_mutex_lock(&l->m);
    while (l->active_writer || l->waiting_writers) pthread_cond_wait(&l->readers_ok, &l->m);
    l->active_readers++;
    pthread_mutex_unlock(&l->m);
}
static inline void rw_rdunlock(struct rwlock *l)
{
    pthread_mutex_lock(&l->m);
    if (--l->active_readers == 0) pthread_cond_signal(&l->writer_ok);
    pthread_mutex_unlock(&l->m);
}
static inline void rw_wrlock(struct rwlock *l)
{
    pthread_mutex_lock(&l->m);
    l->waiting_writers++;
    while (l->active_writer || l->active_readers) pthread_cond_wait(&l->writer_ok, &l->m);
    l->waiting_writers--;
    l->active_writer = 1;
    pthread_mutex_unlock(&l->m);
}
static inline void rw_wrunlock(struct rwlock *l)
{
    pthread_mutex_lock(&l->m);
    l->active_writer = 0;
    if (l->waiting_writers) pthread_cond_signal(&l->writer_ok);
    else pthread_cond_broadcast(&l->readers_ok);          /* all readers may proceed together */
    pthread_mutex_unlock(&l->m);
}

/* ---- reusable barrier: the generation counter stops fast threads from slipping through the next round ---- */
struct barrier { pthread_mutex_t m; pthread_cond_t c; int n, arrived, generation; };

static inline void barrier_init(struct barrier *b, int n) { pthread_mutex_init(&b->m, NULL); pthread_cond_init(&b->c, NULL); b->n = n; b->arrived = 0; b->generation = 0; }
static inline void barrier_wait(struct barrier *b)
{
    pthread_mutex_lock(&b->m);
    int gen = b->generation;
    if (++b->arrived == b->n) {
        b->arrived = 0;
        b->generation++;
        pthread_cond_broadcast(&b->c);
    } else {
        while (gen == b->generation) pthread_cond_wait(&b->c, &b->m);
    }
    pthread_mutex_unlock(&b->m);
}

#endif
