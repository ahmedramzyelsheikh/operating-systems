/* prof.h — a sampling profiler built the way perf works: a timer interrupts the program every N microseconds of CPU
 * time (ITIMER_PROF → SIGPROF), the handler records the interrupted program counter from the signal's ucontext, and
 * afterwards each address is mapped to the function containing it (dladdr; link with -rdynamic so the executable's
 * own functions are in its dynamic symbol table). Functions that appear in more samples used more CPU. */
#ifndef PROF_H
#define PROF_H

#ifndef _GNU_SOURCE
#define _GNU_SOURCE /* REG_RIP, dladdr */
#endif

#include <dlfcn.h>
#include <signal.h>
#include <stdint.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include <sys/time.h>
#include <ucontext.h>

#define PROF_MAX 200000

static void *prof_pc[PROF_MAX];
static volatile sig_atomic_t prof_n;

static void prof_handler(int sig, siginfo_t *si, void *ctx)
{
    (void)sig;
    (void)si;
    ucontext_t *uc = ctx;
    void *pc = NULL;
#if defined(__x86_64__)
    pc = (void *)uc->uc_mcontext.gregs[REG_RIP];
#elif defined(__aarch64__)
    pc = (void *)uc->uc_mcontext.pc;
#else
    (void)uc;
#endif
    if (prof_n < PROF_MAX) prof_pc[prof_n++] = pc; /* async-signal-safe: just store the address */
}

static inline void prof_start(int hz)
{
    struct sigaction sa = {0};
    sa.sa_sigaction = prof_handler;
    sa.sa_flags = SA_SIGINFO | SA_RESTART;
    sigemptyset(&sa.sa_mask);
    sigaction(SIGPROF, &sa, NULL);
    long us = 1000000L / hz;
    struct itimerval it = {{0, us}, {0, us}};
    prof_n = 0;
    setitimer(ITIMER_PROF, &it, NULL);
}

static inline int prof_stop(void)
{
    struct itimerval off = {{0, 0}, {0, 0}};
    setitimer(ITIMER_PROF, &off, NULL);
    signal(SIGPROF, SIG_IGN);
    return prof_n;
}

struct prof_entry { const char *name; int samples; };

static int prof_cmp(const void *a, const void *b)
{
    return ((const struct prof_entry *)b)->samples - ((const struct prof_entry *)a)->samples;
}

/* a flat profile: samples per function, most first. Returns the number of distinct functions. */
static inline int prof_report(struct prof_entry *out, int max)
{
    int n = 0;
    for (int i = 0; i < prof_n; i++) {
        Dl_info info;
        const char *name = "[unknown]";
        if (prof_pc[i] && dladdr(prof_pc[i], &info)) {
            if (info.dli_sname) name = info.dli_sname; /* an exported symbol */
            else if (info.dli_fname) {                 /* an internal function of a library: name the library */
                const char *slash = strrchr(info.dli_fname, '/');
                name = slash ? slash + 1 : info.dli_fname;
            }
        }
        int j;
        for (j = 0; j < n; j++)
            if (strcmp(out[j].name, name) == 0) break;
        if (j == n) {
            if (n == max) continue;
            out[n].name = name;
            out[n].samples = 0;
            n++;
        }
        out[j].samples++;
    }
    qsort(out, (size_t)n, sizeof *out, prof_cmp);
    return n;
}

static inline int prof_samples(const struct prof_entry *e, int n, const char *name)
{
    for (int i = 0; i < n; i++)
        if (strcmp(e[i].name, name) == 0) return e[i].samples;
    return 0;
}

#endif
