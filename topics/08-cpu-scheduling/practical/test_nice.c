/*
 * test_nice — the real Linux scheduler: two CPU-bound processes pinned to the same CPU, one at nice 0 and one at
 * nice 5. Their weights are 1024 and 335 (kernel/sched/core.c sched_prio_to_weight), so the CPU should split ~3:1.
 */
#define _GNU_SOURCE
#include <sched.h>
#include <sys/resource.h>
#include <sys/wait.h>
#include <time.h>
#include <unistd.h>
#include "check.h"

static double now(void) { struct timespec t; clock_gettime(CLOCK_MONOTONIC, &t); return t.tv_sec + t.tv_nsec / 1e9; }

static pid_t spinner(int niceness, int fd, double until)
{
    pid_t pid = fork();
    if (pid) return pid;
    cpu_set_t set;
    CPU_ZERO(&set);
    CPU_SET(0, &set);
    sched_setaffinity(0, sizeof set, &set);        /* share one CPU, so they compete */
    setpriority(PRIO_PROCESS, 0, niceness);        /* raising nice (lowering priority) needs no privilege */
    unsigned long long loops = 0;
    while (now() < until) for (int i = 0; i < 10000; i++) loops++;
    if (write(fd, &loops, sizeof loops) < 0) _exit(1);
    _exit(0);
}

int main(void)
{
    int p0[2], p5[2];
    if (pipe(p0) || pipe(p5)) return 1;
    double until = now() + 1.5;
    pid_t a = spinner(0, p0[1], until), b = spinner(5, p5[1], until);
    unsigned long long l0 = 0, l5 = 0;
    if (read(p0[0], &l0, sizeof l0) != sizeof l0 || read(p5[0], &l5, sizeof l5) != sizeof l5) return 1;
    waitpid(a, NULL, 0);
    waitpid(b, NULL, 0);
    double ratio = (double)l0 / (double)l5;
    printf("  nice 0 vs nice 5 on one CPU: work ratio %.2f (weights predict 1024/335 = 3.06)\n", ratio);
    CHECK(ratio > 1.8 && ratio < 5.0, "expected roughly 3:1, got %.2f", ratio);
    return check_done();
}
