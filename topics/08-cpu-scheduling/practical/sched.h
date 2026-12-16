#ifndef SCHED_H
#define SCHED_H

#include <stdint.h>

enum policy { FCFS, SJF, STCF, RR, MLFQ, LOTTERY, STRIDE, EEVDF };

struct job {
    /* input */
    int arrival, burst;
    int share;              /* tickets (lottery, stride) or weight (EEVDF); default 1 */
    /* output */
    int first_run, finish;  /* -1 until it happens */
    int ran;                /* ticks of CPU received */
};

struct sim {
    enum policy policy;
    int quantum;            /* RR */
    int levels;             /* MLFQ: number of queues (top = 0) */
    int level_quantum[8];   /* MLFQ: time slice per level */
    int boost;              /* MLFQ: move every job to the top every `boost` ticks (0 = never) */
    int slice;              /* EEVDF: requested slice, sets the virtual deadline */
    uint64_t seed;          /* lottery */
    int max_ticks;          /* stop after this many ticks even if jobs remain */
    char *timeline;         /* optional: one char per tick, 'A'+job or '-' for idle */
};

/* Runs the simulation one tick at a time; fills each job's outputs. Returns the number of ticks simulated. */
int simulate(struct job *jobs, int n, const struct sim *s);

/* Average turnaround (finish − arrival) and response (first_run − arrival) over finished jobs. */
double avg_turnaround(const struct job *jobs, int n);
double avg_response(const struct job *jobs, int n);

#endif
