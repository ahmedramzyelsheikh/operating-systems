#ifndef BANKER_H
#define BANKER_H

#define MAXP 16
#define MAXR 8

struct state {
    int n, m;                     /* processes, resource types */
    int available[MAXR];
    int max[MAXP][MAXR];          /* maximum claim (avoidance) */
    int alloc[MAXP][MAXR];        /* currently allocated */
};

/* Banker's safety algorithm: is there an order in which every process can finish? Fills seq if non-NULL. */
int is_safe(const struct state *s, int *seq);

/* Grant the request only if the resulting state is safe. Returns 1 (granted, state updated) or 0 (must wait). */
int request(struct state *s, int p, const int *req);

/* Detection (no max claims): given current requests, which processes are deadlocked? Returns their count. */
int detect(const struct state *s, int req[][MAXR], int *deadlocked);

#endif
