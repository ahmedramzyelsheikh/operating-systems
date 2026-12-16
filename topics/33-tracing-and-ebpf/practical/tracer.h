/*
 * tracer.h — strace's core, with ptrace(2):
 *   the child calls PTRACE_TRACEME and execs the target; the parent resumes it with PTRACE_SYSCALL, which stops it at
 *   every system-call entry and exit; at each stop the tracer reads the registers (number, arguments, result).
 *   Changing the number at entry to -1 makes the kernel skip the call and return -ENOSYS: a deny policy.
 */
#ifndef TRACER_H
#define TRACER_H

#define _GNU_SOURCE
#include <errno.h>
#include <signal.h>
#include <stdio.h>
#include <string.h>
#include <sys/ptrace.h>
#include <sys/syscall.h>
#include <sys/user.h>
#include <sys/wait.h>
#include <unistd.h>

static inline const char *syscall_name(long nr)
{
    switch (nr) {
#define N(x) case SYS_##x: return #x;
    N(read) N(write) N(close) N(fstat) N(mmap) N(mprotect) N(munmap) N(brk) N(rt_sigaction) N(rt_sigprocmask)
    N(ioctl) N(pread64) N(execve) N(exit_group) N(openat) N(newfstatat) N(set_tid_address) N(set_robust_list)
    N(prlimit64) N(getrandom) N(mkdir) N(mkdirat) N(getpid) N(clone) N(clone3) N(wait4) N(fcntl) N(dup2) N(getdents64)
#ifdef SYS_arch_prctl
    N(arch_prctl)
#endif
#ifdef SYS_access
    N(access)
#endif
#ifdef SYS_rseq
    N(rseq)
#endif
#undef N
    default: return NULL;
    }
}

struct trace_event { long nr; long args[3]; long ret; char path[128]; };

/* read a NUL-terminated string from the tracee's memory, a word at a time */
static inline void peek_string(pid_t pid, long addr, char *out, size_t cap)
{
    size_t i = 0;
    while (i + sizeof(long) < cap) {
        errno = 0;
        long word = ptrace(PTRACE_PEEKDATA, pid, addr + (long)i, NULL);
        if (errno) break;
        memcpy(out + i, &word, sizeof word);
        if (memchr(&word, 0, sizeof word)) { out[cap - 1] = '\0'; return; }
        i += sizeof word;
    }
    out[i < cap ? i : cap - 1] = '\0';
}

/*
 * Runs argv under the tracer. Calls on_event for each completed system call. Any call whose number is in deny[]
 * is blocked. Returns the tracee's exit status, or -1 if tracing isn't possible here.
 */
static inline int trace_run(char *const argv[], const long *deny, int ndeny, void (*on_event)(const struct trace_event *, void *), void *arg)
{
#if !defined(__x86_64__)
    (void)argv; (void)deny; (void)ndeny; (void)on_event; (void)arg;
    return -1;                                            /* register layout below is x86-64 */
#else
    int sync[2];
    if (pipe(sync)) return -1;
    pid_t child = fork();
    if (child == 0) {
        close(sync[0]);
        if (ptrace(PTRACE_TRACEME, 0, NULL, NULL) != 0) { char e = 1; if (write(sync[1], &e, 1) < 0) {} _exit(127); }
        close(sync[1]);
        raise(SIGSTOP);                                   /* let the parent set options before exec */
        execvp(argv[0], argv);
        _exit(127);
    }
    close(sync[1]);
    char err;
    int traceme_failed = read(sync[0], &err, 1) == 1;
    close(sync[0]);
    int status;
    waitpid(child, &status, 0);
    if (traceme_failed || !WIFSTOPPED(status)) return -1;
    ptrace(PTRACE_SETOPTIONS, child, NULL, PTRACE_O_TRACESYSGOOD | PTRACE_O_EXITKILL);

    struct trace_event ev;
    int in_syscall = 0;
    for (;;) {
        ptrace(PTRACE_SYSCALL, child, NULL, NULL);
        waitpid(child, &status, 0);
        if (WIFEXITED(status)) return WEXITSTATUS(status);
        if (WIFSIGNALED(status)) return 128 + WTERMSIG(status);
        if (!(WIFSTOPPED(status) && WSTOPSIG(status) == (SIGTRAP | 0x80))) continue;   /* not a syscall stop */
        struct user_regs_struct regs;
        ptrace(PTRACE_GETREGS, child, NULL, &regs);
        if (!in_syscall) {                                /* entry: number in orig_rax, args in rdi, rsi, rdx */
            memset(&ev, 0, sizeof ev);
            ev.nr = (long)regs.orig_rax;
            ev.args[0] = (long)regs.rdi; ev.args[1] = (long)regs.rsi; ev.args[2] = (long)regs.rdx;
            if (ev.nr == SYS_openat || ev.nr == SYS_mkdir) peek_string(child, ev.nr == SYS_openat ? ev.args[1] : ev.args[0], ev.path, sizeof ev.path);
            for (int i = 0; i < ndeny; i++)
                if (ev.nr == deny[i]) { regs.orig_rax = (unsigned long long)-1; ptrace(PTRACE_SETREGS, child, NULL, &regs); }
        } else {                                          /* exit: result (or -errno) in rax */
            ev.ret = (long)regs.rax;
            if (on_event) on_event(&ev, arg);
        }
        in_syscall = !in_syscall;
    }
#endif
}

#endif
