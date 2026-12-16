/*
 * test_sync — each pattern under real concurrency:
 *   bounded buffer: 4 producers, 4 consumers, every item delivered exactly once, the buffer never over/underflows;
 *   semaphore: at most K threads inside at once;
 *   RW lock: readers overlap, writers are exclusive, a writer isn't starved by a stream of readers;
 *   barrier: no thread starts round r+1 before every thread finished round r.
 */
#include <stdatomic.h>
#include <string.h>
#include <time.h>
#include <unistd.h>
#include "check.h"
#include "sync.h"

#define P 4
#define C 4
#define PER 50000

static struct bbuf bb;
static atomic_long consumed_sum, consumed_count;
static unsigned char seen[P * PER];
static atomic_int dup_or_bad;

static void *producer(void *arg)
{
    long id = (long)arg;
    for (long i = 0; i < PER; i++) bb_put(&bb, id * PER + i);
    return NULL;
}

static void *consumer(void *arg)
{
    (void)arg;
    for (;;) {
        long v = bb_get(&bb);
        if (v < 0) return NULL;                        /* poison pill: stop */
        if (v >= P * PER || __atomic_exchange_n(&seen[v], 1, __ATOMIC_RELAXED)) atomic_fetch_add(&dup_or_bad, 1);
        atomic_fetch_add(&consumed_sum, v);
        atomic_fetch_add(&consumed_count, 1);
    }
}

static struct csem sem;
static atomic_int inside, max_inside;
static void *limited(void *arg)
{
    (void)arg;
    for (int i = 0; i < 200; i++) {
        csem_wait(&sem);
        int now = atomic_fetch_add(&inside, 1) + 1;
        int m = atomic_load(&max_inside);
        while (now > m && !atomic_compare_exchange_weak(&max_inside, &m, now)) {}
        usleep(50);
        atomic_fetch_sub(&inside, 1);
        csem_post(&sem);
    }
    return NULL;
}

static struct rwlock rw;
static atomic_int readers_in, writers_in, max_readers, violations, stop_readers;
static void *reader(void *arg)
{
    (void)arg;
    while (!atomic_load(&stop_readers)) {
        rw_rdlock(&rw);
        int r = atomic_fetch_add(&readers_in, 1) + 1;
        if (atomic_load(&writers_in)) atomic_fetch_add(&violations, 1);
        int m = atomic_load(&max_readers);
        while (r > m && !atomic_compare_exchange_weak(&max_readers, &m, r)) {}
        usleep(200);
        atomic_fetch_sub(&readers_in, 1);
        rw_rdunlock(&rw);
    }
    return NULL;
}
static double writer_wait_ms;
static void *writer(void *arg)
{
    (void)arg;
    usleep(20 * 1000);                                 /* let the readers flood in first */
    struct timespec a, b;
    clock_gettime(CLOCK_MONOTONIC, &a);
    rw_wrlock(&rw);
    clock_gettime(CLOCK_MONOTONIC, &b);
    writer_wait_ms = (b.tv_sec - a.tv_sec) * 1e3 + (b.tv_nsec - a.tv_nsec) / 1e6;
    atomic_fetch_add(&writers_in, 1);
    if (atomic_load(&readers_in)) atomic_fetch_add(&violations, 1);
    usleep(1000);
    atomic_fetch_sub(&writers_in, 1);
    rw_wrunlock(&rw);
    return NULL;
}

#define BT 6
#define ROUNDS 200
static struct barrier bar;
static atomic_int finished_round[ROUNDS];
static atomic_int barrier_violations;
static void *phased(void *arg)
{
    (void)arg;
    for (int r = 0; r < ROUNDS; r++) {
        if (r > 0 && atomic_load(&finished_round[r - 1]) != BT) atomic_fetch_add(&barrier_violations, 1);
        atomic_fetch_add(&finished_round[r], 1);
        barrier_wait(&bar);
    }
    return NULL;
}

int main(void)
{
    pthread_t t[16];

    bb_init(&bb);
    for (long i = 0; i < P; i++) pthread_create(&t[i], NULL, producer, (void *)i);
    for (long i = 0; i < C; i++) pthread_create(&t[P + i], NULL, consumer, NULL);
    for (int i = 0; i < P; i++) pthread_join(t[i], NULL);
    for (int i = 0; i < C; i++) bb_put(&bb, -1);       /* one poison pill per consumer */
    for (int i = 0; i < C; i++) pthread_join(t[P + i], NULL);
    long n = (long)P * PER;
    CHECK_EQ_INT(atomic_load(&consumed_count), n);
    CHECK_EQ_INT(atomic_load(&consumed_sum), n * (n - 1) / 2);
    CHECK_EQ_INT(atomic_load(&dup_or_bad), 0);
    CHECK_EQ_INT(bb.count, 0);

    csem_init(&sem, 3);
    for (int i = 0; i < 8; i++) pthread_create(&t[i], NULL, limited, NULL);
    for (int i = 0; i < 8; i++) pthread_join(t[i], NULL);
    CHECK(atomic_load(&max_inside) <= 3, "semaphore(3) admitted %d at once", atomic_load(&max_inside));
    CHECK(atomic_load(&max_inside) >= 2, "and did allow concurrency (%d)", atomic_load(&max_inside));

    rw_init(&rw);
    for (int i = 0; i < 6; i++) pthread_create(&t[i], NULL, reader, NULL);
    pthread_create(&t[6], NULL, writer, NULL);
    pthread_join(t[6], NULL);
    atomic_store(&stop_readers, 1);
    for (int i = 0; i < 6; i++) pthread_join(t[i], NULL);
    CHECK_EQ_INT(atomic_load(&violations), 0);
    CHECK(atomic_load(&max_readers) >= 2, "readers overlap (max %d)", atomic_load(&max_readers));
    CHECK(writer_wait_ms < 100, "writer-preferring: the writer got in after %.1f ms despite 6 busy readers", writer_wait_ms);

    barrier_init(&bar, BT);
    for (int i = 0; i < BT; i++) pthread_create(&t[i], NULL, phased, NULL);
    for (int i = 0; i < BT; i++) pthread_join(t[i], NULL);
    CHECK_EQ_INT(atomic_load(&barrier_violations), 0);
    CHECK_EQ_INT(atomic_load(&finished_round[ROUNDS - 1]), BT);

    return check_done();
}
