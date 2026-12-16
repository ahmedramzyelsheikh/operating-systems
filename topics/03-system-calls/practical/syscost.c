/*
 * syscost — what does crossing into the kernel cost?
 *   - a plain function call (baseline)
 *   - getppid(): a real system call that does almost nothing
 *   - clock_gettime() through the vDSO: kernel-provided code that runs in user space, no crossing
 *   - clock_gettime() forced through the syscall instruction
 */
#define _GNU_SOURCE
#include <stdio.h>
#include <sys/syscall.h>
#include <time.h>
#include <unistd.h>

#define N 2000000

static double now_ns(void)
{
    struct timespec ts;
    clock_gettime(CLOCK_MONOTONIC, &ts);
    return ts.tv_sec * 1e9 + ts.tv_nsec;
}

__attribute__((noinline)) static long nothing(long x) { __asm__ volatile("" ::: "memory"); return x + 1; }

int main(void)
{
    struct timespec ts;
    long sink = 0;
    double t0, t1;

    t0 = now_ns(); for (int i = 0; i < N; i++) sink += nothing(i); t1 = now_ns();
    printf("%-40s %8.1f ns\n", "function call", (t1 - t0) / N);

    t0 = now_ns(); for (int i = 0; i < N; i++) sink += syscall(SYS_getppid); t1 = now_ns();
    printf("%-40s %8.1f ns\n", "getppid() system call", (t1 - t0) / N);

    t0 = now_ns(); for (int i = 0; i < N; i++) { clock_gettime(CLOCK_MONOTONIC, &ts); sink += ts.tv_nsec; } t1 = now_ns();
    printf("%-40s %8.1f ns\n", "clock_gettime() via vDSO", (t1 - t0) / N);

    t0 = now_ns(); for (int i = 0; i < N; i++) { syscall(SYS_clock_gettime, CLOCK_MONOTONIC, &ts); sink += ts.tv_nsec; } t1 = now_ns();
    printf("%-40s %8.1f ns\n", "clock_gettime() as a real system call", (t1 - t0) / N);

    return sink == 42;   /* use sink so the loops aren't optimised away */
}
