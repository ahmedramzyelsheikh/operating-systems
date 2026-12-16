/*
 * sched.c — a tick-based CPU scheduling simulator.
 *
 * Every tick: admit jobs that arrive now, let the policy pick one runnable job (or idle), run it for one tick.
 * Non-preemptive policies (FCFS, SJF) keep the current job until it finishes; preemptive ones re-decide every tick.
 * Proportional-share policies (lottery, stride, EEVDF) are usually run with long jobs and a max_ticks limit, and judged
 * by how CPU time was divided.
 */
#include <math.h>
#include <string.h>
#include "sched.h"

#define MAXJ 1024

static uint64_t rng(uint64_t *s) { *s ^= *s << 13; *s ^= *s >> 7; *s ^= *s << 17; return *s; }

static int runnable(const struct job *j, int t) { return j->arrival <= t && j->ran < j->burst; }

int simulate(struct job *jobs, int n, const struct sim *s)
{
    int queue[MAXJ], qh = 0, qt = 0;                 /* RR: circular FIFO of job indices */
    int level[MAXJ], used[MAXJ];                     /* MLFQ: current level, ticks used in the current slice */
    int stamp[MAXJ];                                 /* MLFQ: when the job joined the back of its level's queue (FIFO order) */
    int inq[MAXJ];
    double pass[MAXJ], vrt[MAXJ];                    /* stride pass values; EEVDF virtual runtimes */
    uint64_t seed = s->seed ? s->seed : 1;
    int cur = -1, slice_used = 0, done = 0, t = 0;

    for (int i = 0; i < n; i++) {
        jobs[i].first_run = jobs[i].finish = -1;
        jobs[i].ran = 0;
        if (jobs[i].share <= 0) jobs[i].share = 1;
        level[i] = used[i] = inq[i] = 0;
        stamp[i] = jobs[i].arrival;
        pass[i] = vrt[i] = 0;
    }

    for (t = 0; done < n && t < s->max_ticks; t++) {
        /* arrivals: RR appends newcomers; stride and EEVDF start them at the current "virtual now" (no catch-up) */
        double vnow = 0, wsum = 0, minpass = -1;
        for (int i = 0; i < n; i++)
            if (jobs[i].arrival < t && runnable(&jobs[i], t)) {
                vnow += vrt[i] * jobs[i].share; wsum += jobs[i].share;
                if (minpass < 0 || pass[i] < minpass) minpass = pass[i];
            }
        vnow = wsum > 0 ? vnow / wsum : 0;
        for (int i = 0; i < n; i++)
            if (jobs[i].arrival == t) {
                if (s->policy == RR) { queue[qt++ % MAXJ] = i; inq[i] = 1; }
                pass[i] = minpass < 0 ? 0 : minpass;
                vrt[i] = vnow;
            }

        if (s->policy == MLFQ && s->boost > 0 && t > 0 && t % s->boost == 0)
            for (int i = 0; i < n; i++) { level[i] = 0; used[i] = 0; stamp[i] = t; }

        int pick = -1;
        switch (s->policy) {
        case FCFS:
        case SJF:
            if (cur >= 0 && runnable(&jobs[cur], t)) { pick = cur; break; }   /* never preempt */
            for (int i = 0; i < n; i++)
                if (runnable(&jobs[i], t) &&
                    (pick < 0 || (s->policy == FCFS ? jobs[i].arrival < jobs[pick].arrival
                                                    : jobs[i].burst < jobs[pick].burst)))
                    pick = i;
            break;
        case STCF:                                      /* shortest time-to-completion first, preemptive */
            for (int i = 0; i < n; i++)
                if (runnable(&jobs[i], t) &&
                    (pick < 0 || jobs[i].burst - jobs[i].ran < jobs[pick].burst - jobs[pick].ran))
                    pick = i;
            break;
        case RR:
            if (cur >= 0 && runnable(&jobs[cur], t) && slice_used < s->quantum) { pick = cur; break; }
            if (cur >= 0 && runnable(&jobs[cur], t)) queue[qt++ % MAXJ] = cur;   /* slice over: to the back */
            pick = qh < qt ? queue[qh++ % MAXJ] : -1;
            slice_used = 0;
            break;
        case MLFQ: {
            int best = s->levels;                          /* highest-priority non-empty level */
            for (int i = 0; i < n; i++) if (runnable(&jobs[i], t) && level[i] < best) best = level[i];
            if (best == s->levels) break;
            if (cur >= 0 && runnable(&jobs[cur], t) && level[cur] == best && used[cur] < s->level_quantum[best]) {
                pick = cur;                                /* keep running within its slice at this level */
                break;
            }
            /* round-robin within the level: the job that has waited longest at the front of this level's queue */
            for (int i = 0; i < n; i++)
                if (runnable(&jobs[i], t) && level[i] == best && (pick < 0 || stamp[i] < stamp[pick])) pick = i;
            break;
        }
        case LOTTERY: {
            long total = 0;
            for (int i = 0; i < n; i++) if (runnable(&jobs[i], t)) total += jobs[i].share;
            if (!total) break;
            long winner = (long)(rng(&seed) % (uint64_t)total);
            for (int i = 0; i < n; i++)
                if (runnable(&jobs[i], t) && (winner -= jobs[i].share) < 0) { pick = i; break; }
            break;
        }
        case STRIDE:                                     /* lowest pass runs; pass += stride = BIG / tickets */
            for (int i = 0; i < n; i++)
                if (runnable(&jobs[i], t) && (pick < 0 || pass[i] < pass[pick])) pick = i;
            if (pick >= 0) pass[pick] += 10000.0 / jobs[pick].share;
            break;
        case EEVDF: {
            /* virtual time V = weighted average vruntime; eligible if vruntime <= V (lag >= 0);
               among eligible, earliest virtual deadline = vruntime + slice / weight */
            double v = 0, w = 0;
            for (int i = 0; i < n; i++) if (runnable(&jobs[i], t)) { v += vrt[i] * jobs[i].share; w += jobs[i].share; }
            if (w == 0) break;
            v /= w;
            double bestd = INFINITY;
            for (int i = 0; i < n; i++) {
                if (!runnable(&jobs[i], t) || vrt[i] > v + 1e-9) continue;
                double d = vrt[i] + (double)s->slice / jobs[i].share;
                if (d < bestd) { bestd = d; pick = i; }
            }
            if (pick >= 0) vrt[pick] += 1.0 / jobs[pick].share;
            break;
        }
        }

        if (s->timeline) s->timeline[t] = pick < 0 ? '-' : (char)('A' + pick);
        if (pick < 0) { cur = -1; continue; }
        if (pick != cur) slice_used = 0;
        cur = pick;
        struct job *j = &jobs[pick];
        if (j->first_run < 0) j->first_run = t;
        j->ran++;
        slice_used++;
        if (s->policy == MLFQ && ++used[pick] >= s->level_quantum[level[pick]]) {
            used[pick] = 0;                               /* used its allotment: demote, to the back of the queue */
            stamp[pick] = t + 1;
            if (level[pick] < s->levels - 1) level[pick]++;
            cur = -1;                                     /* and give others at this level a turn */
        }
        if (j->ran == j->burst) { j->finish = t + 1; done++; cur = -1; }
    }
    if (s->timeline) s->timeline[t] = '\0';
    return t;
}

double avg_turnaround(const struct job *jobs, int n)
{
    double sum = 0; int k = 0;
    for (int i = 0; i < n; i++) if (jobs[i].finish >= 0) { sum += jobs[i].finish - jobs[i].arrival; k++; }
    return k ? sum / k : 0;
}

double avg_response(const struct job *jobs, int n)
{
    double sum = 0; int k = 0;
    for (int i = 0; i < n; i++) if (jobs[i].first_run >= 0) { sum += jobs[i].first_run - jobs[i].arrival; k++; }
    return k ? sum / k : 0;
}
