/* test_sched — the textbook results, reproduced exactly (OSTEP ch. 7–9) */
#include <math.h>
#include <string.h>
#include "check.h"
#include "sched.h"

#define J(a, b) { (a), (b), 1, 0, 0, 0 }
#define NEAR(x, y) (fabs((x) - (y)) < 1e-9)

static struct sim simple(enum policy p) { return (struct sim){ .policy = p, .quantum = 1, .max_ticks = 100000 }; }

int main(void)
{
    /* the convoy effect: a long job first makes everyone wait (OSTEP fig. 7.2–7.3) */
    struct job a[] = { J(0, 100), J(0, 10), J(0, 10) };
    struct sim s = simple(FCFS);
    simulate(a, 3, &s);
    CHECK(NEAR(avg_turnaround(a, 3), 110), "FCFS avg turnaround %.1f, expected 110", avg_turnaround(a, 3));
    s = simple(SJF);
    simulate(a, 3, &s);
    CHECK(NEAR(avg_turnaround(a, 3), 50), "SJF avg turnaround %.1f, expected 50", avg_turnaround(a, 3));

    /* late arrivals: SJF is stuck behind A, STCF preempts it (fig. 7.4–7.5) */
    struct job b[] = { J(0, 100), J(10, 10), J(10, 10) };
    s = simple(SJF);
    simulate(b, 3, &s);
    CHECK(NEAR(avg_turnaround(b, 3), (100 + 100 + 110) / 3.0), "SJF %.2f", avg_turnaround(b, 3));
    s = simple(STCF);
    simulate(b, 3, &s);
    CHECK(NEAR(avg_turnaround(b, 3), 50), "STCF avg turnaround %.2f, expected 50", avg_turnaround(b, 3));

    /* round robin: great response, terrible turnaround (fig. 7.6–7.7) */
    struct job c[] = { J(0, 5), J(0, 5), J(0, 5) };
    char tl[64];
    s = simple(RR);
    s.timeline = tl;
    simulate(c, 3, &s);
    CHECK(NEAR(avg_response(c, 3), 1), "RR response %.2f, expected 1", avg_response(c, 3));
    CHECK(NEAR(avg_turnaround(c, 3), 14), "RR turnaround %.2f, expected 14", avg_turnaround(c, 3));
    CHECK(strcmp(tl, "ABCABCABCABCABC") == 0, "RR timeline %s", tl);
    s = simple(SJF);
    simulate(c, 3, &s);
    CHECK(NEAR(avg_response(c, 3), 5), "SJF response %.2f, expected 5", avg_response(c, 3));
    CHECK(NEAR(avg_turnaround(c, 3), 10), "SJF turnaround %.2f, expected 10", avg_turnaround(c, 3));

    /* MLFQ: a short job arriving later starts at top priority and finishes as if it were alone (fig. 8.4) */
    struct sim m = { .policy = MLFQ, .levels = 3, .level_quantum = {2, 4, 8}, .max_ticks = 100000 };
    struct job d[] = { J(0, 200), J(100, 6) };
    simulate(d, 2, &m);
    CHECK_EQ_INT(d[1].finish - d[1].arrival, 6);   /* SJF-like behaviour without knowing job lengths */
    /* a medium job sinks to the bottom queue and then shares it round-robin with the long job */
    struct job d2[] = { J(0, 200), J(100, 20) };
    simulate(d2, 2, &m);
    /* 2 + 4 at the upper levels, then A finishes the 2 ticks left of the slice it was preempted in, then B 8, A 8, B 6 */
    CHECK_EQ_INT(d2[1].finish - d2[1].arrival, 2 + 4 + 2 + 8 + 8 + 6);

    /* MLFQ starvation: a stream of short jobs keeps the long job at the bottom forever... unless we boost */
    struct job e[300];
    e[0] = (struct job)J(0, 100);
    for (int i = 1; i < 291; i++) e[i] = (struct job)J(9 + i, 1);          /* one short job every tick, t=10..299 */
    m.max_ticks = 300;
    simulate(e, 291, &m);
    int starved = e[0].ran;
    m.boost = 50;
    simulate(e, 291, &m);
    int boosted = e[0].ran;
    printf("  long job got %d ticks without boost, %d with boost every 50\n", starved, boosted);
    CHECK(starved <= 10, "without boost, ran only before the stream started (%d)", starved);
    CHECK(boosted > starved + 4, "priority boost prevents starvation (%d vs %d)", boosted, starved);

    /* proportional share: lottery is probabilistically right, stride is exactly right */
    struct job f[] = { {0, 1 << 30, 3, 0, 0, 0}, {0, 1 << 30, 1, 0, 0, 0} };
    struct sim p = { .policy = LOTTERY, .seed = 7, .max_ticks = 20000 };
    simulate(f, 2, &p);
    double share = (double)f[0].ran / 20000;
    CHECK(fabs(share - 0.75) < 0.02, "lottery 3:1 tickets → share %.3f ≈ 0.75", share);
    p.policy = STRIDE;
    p.max_ticks = 400;
    simulate(f, 2, &p);
    CHECK(f[0].ran == 300 && f[1].ran == 100, "stride 3:1 → exactly %d:%d", f[0].ran, f[1].ran);

    /* EEVDF (Linux's fair scheduler since 6.6): CPU time proportional to weight, a late arrival doesn't catch up */
    struct job g[] = { {0, 1 << 30, 2, 0, 0, 0}, {0, 1 << 30, 1, 0, 0, 0}, {300, 1 << 30, 1, 0, 0, 0} };
    struct sim ev = { .policy = EEVDF, .slice = 3, .max_ticks = 600 };
    simulate(g, 3, &ev);
    /* t<300: 2:1 → A≈200, B≈100; t≥300: 2:1:1 → A≈150, B≈75, C≈75 */
    CHECK(abs(g[0].ran - 350) <= 3 && abs(g[1].ran - 175) <= 3 && abs(g[2].ran - 75) <= 3,
          "EEVDF weights 2:1(:1 later) → %d %d %d, expected ≈350 175 75", g[0].ran, g[1].ran, g[2].ran);

    return check_done();
}
