/*
 * fakepid.c — LD_PRELOAD interposition: this library is loaded before libc, so ITS getpid() is the one the program's
 * PLT/GOT resolves to. It can call the real one with dlsym(RTLD_NEXT, ...), which is how tracing and mocking tools work.
 */
#define _GNU_SOURCE
#include <dlfcn.h>
#include <unistd.h>

pid_t getpid(void)
{
    pid_t (*real)(void) = (pid_t (*)(void))dlsym(RTLD_NEXT, "getpid");
    (void)real();                                        /* we could log or adjust the real value here */
    return 4242;
}
