/* banker.c — Dijkstra's banker's algorithm (avoidance) and the matching detection algorithm */
#include <string.h>
#include "banker.h"

int is_safe(const struct state *s, int *seq)
{
    int work[MAXR], finish[MAXP] = {0}, k = 0;
    memcpy(work, s->available, sizeof work);
    for (int round = 0; round < s->n; round++) {
        int progressed = 0;
        for (int p = 0; p < s->n; p++) {
            if (finish[p]) continue;
            int ok = 1;
            for (int r = 0; r < s->m; r++)
                if (s->max[p][r] - s->alloc[p][r] > work[r]) { ok = 0; break; }
            if (ok) {                                    /* p can get everything it may still ask for, finish, and return it all */
                for (int r = 0; r < s->m; r++) work[r] += s->alloc[p][r];
                finish[p] = 1;
                if (seq) seq[k] = p;
                k++;
                progressed = 1;
            }
        }
        if (!progressed) break;
    }
    return k == s->n;
}

int request(struct state *s, int p, const int *req)
{
    for (int r = 0; r < s->m; r++) {
        if (req[r] > s->max[p][r] - s->alloc[p][r]) return 0;   /* exceeds its declared claim: an error, refuse */
        if (req[r] > s->available[r]) return 0;                  /* not available now: wait */
    }
    struct state trial = *s;                                     /* pretend to grant, then check safety */
    for (int r = 0; r < s->m; r++) { trial.available[r] -= req[r]; trial.alloc[p][r] += req[r]; }
    if (!is_safe(&trial, NULL)) return 0;
    *s = trial;
    return 1;
}

int detect(const struct state *s, int req[][MAXR], int *deadlocked)
{
    int work[MAXR], finish[MAXP];
    memcpy(work, s->available, sizeof work);
    for (int p = 0; p < s->n; p++) {
        int holds = 0;
        for (int r = 0; r < s->m; r++) holds |= s->alloc[p][r];
        finish[p] = !holds;                                      /* holding nothing: can't be part of a deadlock */
    }
    for (int changed = 1; changed;) {
        changed = 0;
        for (int p = 0; p < s->n; p++) {
            if (finish[p]) continue;
            int ok = 1;
            for (int r = 0; r < s->m; r++) if (req[p][r] > work[r]) { ok = 0; break; }
            if (ok) {                                            /* optimistic: its current request can be met */
                for (int r = 0; r < s->m; r++) work[r] += s->alloc[p][r];
                finish[p] = 1;
                changed = 1;
            }
        }
    }
    int k = 0;
    for (int p = 0; p < s->n; p++) if (!finish[p]) deadlocked[k++] = p;
    return k;
}
