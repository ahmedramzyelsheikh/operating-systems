/*
 * test_deadlock — the deadlock toolbox:
 *   avoidance: the banker's algorithm on the classic Silberschatz example;
 *   detection: find the processes stuck in a circular wait;
 *   validation: lockdep catches an ABBA order although the run itself never deadlocks;
 *   prevention: dining philosophers with a global lock order always finish.
 */
#include <errno.h>
#include <string.h>
#include <time.h>
#include "banker.h"
#include "check.h"
#include "lockdep.h"

static void silberschatz(struct state *s)
{
    /* Operating System Concepts, §8.6.3: 5 processes, resources A=10, B=5, C=7 */
    int max[5][3] = { {7, 5, 3}, {3, 2, 2}, {9, 0, 2}, {2, 2, 2}, {4, 3, 3} };
    int alloc[5][3] = { {0, 1, 0}, {2, 0, 0}, {3, 0, 2}, {2, 1, 1}, {0, 0, 2} };
    memset(s, 0, sizeof *s);
    s->n = 5; s->m = 3;
    s->available[0] = 3; s->available[1] = 3; s->available[2] = 2;
    for (int p = 0; p < 5; p++)
        for (int r = 0; r < 3; r++) { s->max[p][r] = max[p][r]; s->alloc[p][r] = alloc[p][r]; }
}

/* ---- dining philosophers: each picks up the LOWER-numbered fork first (resource ordering) ---- */
#define PHIL 5
static pthread_mutex_t fork_m[PHIL];
static int meals[PHIL];
static void *philosopher(void *arg)
{
    int i = (int)(long)arg, left = i, right = (i + 1) % PHIL;
    int first = left < right ? left : right, second = left < right ? right : left;
    for (int k = 0; k < 20000; k++) {
        pthread_mutex_lock(&fork_m[first]);
        pthread_mutex_lock(&fork_m[second]);
        meals[i]++;
        pthread_mutex_unlock(&fork_m[second]);
        pthread_mutex_unlock(&fork_m[first]);
    }
    return NULL;
}

static struct ld_mutex A, B, C;
static void *path_ab(void *arg) { (void)arg; ld_lock(&A); ld_lock(&B); ld_unlock(&B); ld_unlock(&A); return NULL; }
static void *path_ba(void *arg) { (void)arg; ld_lock(&B); ld_lock(&A); ld_unlock(&A); ld_unlock(&B); return NULL; }
static void *path_bc(void *arg) { (void)arg; ld_lock(&B); ld_lock(&C); ld_unlock(&C); ld_unlock(&B); return NULL; }
static void *path_ca(void *arg) { (void)arg; ld_lock(&C); ld_lock(&A); ld_unlock(&A); ld_unlock(&C); return NULL; }

static void run_alone(void *(*fn)(void *))
{
    pthread_t t;
    pthread_create(&t, NULL, fn, NULL);
    pthread_join(t, NULL);                       /* one at a time: no actual deadlock can happen */
}

int main(void)
{
    /* avoidance */
    struct state s;
    silberschatz(&s);
    int seq[MAXP];
    CHECK(is_safe(&s, seq), "the initial state is safe");
    printf("  safe sequence: P%d P%d P%d P%d P%d\n", seq[0], seq[1], seq[2], seq[3], seq[4]);
    CHECK(seq[0] == 1 && seq[1] == 3, "P1 then P3 can finish first (P%d, P%d)", seq[0], seq[1]);

    int r1[3] = {1, 0, 2};
    CHECK(request(&s, 1, r1) == 1, "P1 requests (1,0,2): granted, still safe");
    CHECK(s.available[0] == 2 && s.available[1] == 3 && s.available[2] == 0, "available is now (2,3,0)");
    int r4[3] = {3, 3, 0};
    CHECK(request(&s, 4, r4) == 0, "P4 requests (3,3,0): not available, must wait");
    int r0[3] = {0, 2, 0};
    CHECK(request(&s, 0, r0) == 0, "P0 requests (0,2,0): available, but the state would be unsafe");
    CHECK(s.alloc[0][1] == 1, "a refused request changes nothing");

    /* detection: P0 waits for what P1 holds, P1 for P2, P2 for P0; P3 is fine */
    struct state d = { .n = 4, .m = 3 };
    d.alloc[0][0] = 1; d.alloc[1][1] = 1; d.alloc[2][2] = 1;
    int req[MAXP][MAXR] = { {0, 1, 0}, {0, 0, 1}, {1, 0, 0}, {0, 0, 0} };
    int dead[MAXP];
    int k = detect(&d, req, dead);
    CHECK(k == 3 && dead[0] == 0 && dead[1] == 1 && dead[2] == 2, "circular wait P0→P1→P2→P0 detected (%d)", k);
    d.available[2] = 1;                                     /* one more C appears: P1 can proceed, which frees B for P0... */
    CHECK_EQ_INT(detect(&d, req, dead), 0);

    /* lockdep */
    ld_init(&A, 0, "A"); ld_init(&B, 1, "B"); ld_init(&C, 2, "C");
    run_alone(path_ab);
    run_alone(path_ab);
    CHECK_EQ_INT(ld_reports, 0);                            /* consistent order: nothing to report */
    run_alone(path_ba);                                     /* never deadlocks here, but could with different timing */
    CHECK_EQ_INT(ld_reports, 1);
    run_alone(path_bc);                                     /* B → C: fine on its own */
    run_alone(path_ca);                                     /* C → A closes A → B → C → A: a 3-lock cycle */
    CHECK_EQ_INT(ld_reports, 2);

    /* prevention by lock ordering */
    for (int i = 0; i < PHIL; i++) pthread_mutex_init(&fork_m[i], NULL);
    pthread_t t[PHIL];
    for (long i = 0; i < PHIL; i++) pthread_create(&t[i], NULL, philosopher, (void *)i);
    for (int i = 0; i < PHIL; i++) pthread_join(t[i], NULL);
    for (int i = 0; i < PHIL; i++) CHECK_EQ_INT(meals[i], 20000);

    /* detection-and-recovery at run time: a timed lock gives up instead of waiting forever */
    pthread_mutex_t held = PTHREAD_MUTEX_INITIALIZER;
    pthread_mutex_lock(&held);
    struct timespec deadline;
    clock_gettime(CLOCK_REALTIME, &deadline);
    deadline.tv_nsec += 50 * 1000 * 1000;
    if (deadline.tv_nsec >= 1000000000) { deadline.tv_sec++; deadline.tv_nsec -= 1000000000; }
    CHECK(pthread_mutex_timedlock(&held, &deadline) == ETIMEDOUT, "timedlock times out on a lock that is never released");
    CHECK(pthread_mutex_trylock(&held) == EBUSY, "trylock fails immediately");
    pthread_mutex_unlock(&held);

    return check_done();
}
