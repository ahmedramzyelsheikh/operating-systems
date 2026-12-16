/*
 * test_hierarchy — two facts the OS depends on:
 *   1. memory is a hierarchy: a working set far bigger than the caches is much slower per access;
 *   2. the CPU refuses privileged instructions in user mode: executing one traps into the kernel, which delivers
 *      SIGSEGV to the process (on x86, HLT and CLI raise a general-protection fault in ring 3).
 */
#define _GNU_SOURCE
#include <setjmp.h>
#include <signal.h>
#include <string.h>
#include "check.h"
#include "chase.h"

static sigjmp_buf env;
static volatile sig_atomic_t got_signal;

static void on_fault(int sig)
{
    got_signal = sig;
    siglongjmp(env, 1);
}

int main(void)
{
    /* Sattolo's permutation is one single cycle over every slot */
    struct slot *s = build_cycle(10007, 42);
    CHECK_EQ_INT(cycle_length(s), 10007);
    free(s);

    double small = chase_ns(16 * 1024, 5 * 1000 * 1000);          /* fits in L1 */
    double big = chase_ns(256u * 1024 * 1024, 5 * 1000 * 1000);    /* far beyond any L3: DRAM + TLB misses */
    printf("  16 KiB: %.2f ns/load, 256 MiB: %.2f ns/load (%.0fx)\n", small, big, big / small);
    CHECK(big > 3 * small, "DRAM should be several times slower than L1 (got %.2f vs %.2f)", big, small);

#if defined(__x86_64__) || defined(__i386__)
    struct sigaction sa;
    memset(&sa, 0, sizeof sa);
    sa.sa_handler = on_fault;
    sigaction(SIGSEGV, &sa, NULL);
    sigaction(SIGILL, &sa, NULL);
    if (sigsetjmp(env, 1) == 0) {
        __asm__ volatile("hlt");                                   /* privileged: only ring 0 may halt the CPU */
        CHECK(0, "hlt executed in user mode?!");
    }
    CHECK(got_signal == SIGSEGV, "expected SIGSEGV from the #GP fault, got %d", (int)got_signal);
#else
    printf("  (privileged-instruction check is x86-only; skipped on this architecture)\n");
#endif
    return check_done();
}
