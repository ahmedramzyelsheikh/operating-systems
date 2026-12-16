/*
 * rawsys.h — issue a system call with no C library at all.
 *
 * x86-64 Linux ABI: number in rax; arguments in rdi, rsi, rdx, r10, r8, r9; the `syscall` instruction clobbers rcx
 * (saved RIP) and r11 (saved RFLAGS); the result comes back in rax, as -errno on failure.
 * AArch64: number in x8; arguments in x0–x5; `svc #0`; result in x0.
 */
#ifndef RAWSYS_H
#define RAWSYS_H

#include <sys/syscall.h>

static inline long raw_syscall3(long nr, long a1, long a2, long a3)
{
    long ret;
#if defined(__x86_64__)
    __asm__ volatile("syscall"
                     : "=a"(ret)
                     : "a"(nr), "D"(a1), "S"(a2), "d"(a3)
                     : "rcx", "r11", "memory");
#elif defined(__aarch64__)
    register long x8 __asm__("x8") = nr;
    register long x0 __asm__("x0") = a1;
    register long x1 __asm__("x1") = a2;
    register long x2 __asm__("x2") = a3;
    __asm__ volatile("svc #0" : "+r"(x0) : "r"(x8), "r"(x1), "r"(x2) : "memory");
    ret = x0;
#else
#error "raw_syscall3: add your architecture"
#endif
    return ret;
}

#endif
