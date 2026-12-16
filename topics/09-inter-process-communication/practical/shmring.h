/*
 * shmring.h — a bounded ring buffer that lives in shared memory and works across processes.
 * Synchronisation is the classic three-semaphore solution (empty slots, full slots, a mutex), with process-shared
 * POSIX semaphores stored inside the shared region itself.
 */
#ifndef SHMRING_H
#define SHMRING_H

#include <semaphore.h>
#include <stddef.h>

#define RING_SLOTS 64

struct ring {
    sem_t empty, full, lock;
    size_t head, tail;
    long slots[RING_SLOTS];
};

static inline void ring_init(struct ring *r)
{
    sem_init(&r->empty, 1, RING_SLOTS);   /* pshared = 1: usable by any process mapping this memory */
    sem_init(&r->full, 1, 0);
    sem_init(&r->lock, 1, 1);
    r->head = r->tail = 0;
}

static inline void ring_put(struct ring *r, long v)
{
    sem_wait(&r->empty);
    sem_wait(&r->lock);
    r->slots[r->tail++ % RING_SLOTS] = v;
    sem_post(&r->lock);
    sem_post(&r->full);
}

static inline long ring_get(struct ring *r)
{
    sem_wait(&r->full);
    sem_wait(&r->lock);
    long v = r->slots[r->head++ % RING_SLOTS];
    sem_post(&r->lock);
    sem_post(&r->empty);
    return v;
}

#endif
