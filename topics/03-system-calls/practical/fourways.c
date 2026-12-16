/* fourways — the same message written four ways. Run it under `strace -e trace=write ./bin/fourways`. */
#define _GNU_SOURCE
#include <stdio.h>
#include <string.h>
#include <unistd.h>
#include "rawsys.h"

int main(void)
{
    const char *m2 = "2: write() — the libc wrapper\n";
    const char *m3 = "3: syscall(SYS_write, ...) — the generic libc entry point\n";
    const char *m4 = "4: raw syscall instruction — no libc involved\n";

    printf("1: printf — formatted in user space, buffered, then write()\n");
    fflush(stdout);                                  /* force the buffered write now, so the order is visible */
    if (write(STDOUT_FILENO, m2, strlen(m2)) < 0) return 1;
    syscall(SYS_write, STDOUT_FILENO, m3, strlen(m3));
    raw_syscall3(SYS_write, STDOUT_FILENO, (long)m4, (long)strlen(m4));
    return 0;
}
