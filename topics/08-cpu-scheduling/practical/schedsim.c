/* schedsim — the classic OSTEP workloads under each policy, with a timeline */
#include <stdio.h>
#include "sched.h"

static void show(const char *name, enum policy p, struct job *jobs, int n, int quantum)
{
    char tl[512];
    struct sim s = { .policy = p, .quantum = quantum, .levels = 3, .level_quantum = {2, 4, 8}, .boost = 50,
                     .max_ticks = 400, .timeline = tl };
    simulate(jobs, n, &s);
    printf("%-6s turnaround %6.1f  response %5.1f  %.70s\n", name, avg_turnaround(jobs, n), avg_response(jobs, n), tl);
}

int main(void)
{
    puts("Workload: A=30 at t=0, B=5 at t=2, C=5 at t=4");
    const char *names[] = { "FCFS", "SJF", "STCF", "RR(2)", "MLFQ" };
    enum policy ps[] = { FCFS, SJF, STCF, RR, MLFQ };
    for (int k = 0; k < 5; k++) {
        struct job jobs[] = { {0, 30, 1, 0, 0, 0}, {2, 5, 1, 0, 0, 0}, {4, 5, 1, 0, 0, 0} };
        show(names[k], ps[k], jobs, 3, 2);
    }
    return 0;
}
