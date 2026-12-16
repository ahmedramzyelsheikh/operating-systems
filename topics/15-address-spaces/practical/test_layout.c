/*
 * test_layout — the layout of a Linux process, checked against /proc/self/maps:
 *   code is r-x from our own file, data is rw-, the stack is [stack], small mallocs come from [heap] (brk),
 *   large ones from their own anonymous mmap; ASLR moves everything between runs unless disabled; the kernel half of
 *   the address space can't be touched from user mode.
 */
#define _GNU_SOURCE
#include <setjmp.h>
#include <signal.h>
#include <stdlib.h>
#include <string.h>
#include <sys/personality.h>
#include <sys/wait.h>
#include <unistd.h>
#include "check.h"
#include "maps.h"

int global_data = 7;
int main(int argc, char **argv);

static void report_addresses(void)      /* child mode: print main's and a stack variable's address */
{
    int local;
    printf("%p %p\n", (void *)main, (void *)&local);
}

static int spawn_report(int no_random, char *out, size_t len)
{
    int p[2];
    if (pipe(p)) return -1;
    pid_t c = fork();
    if (c == 0) {
        if (no_random) personality(ADDR_NO_RANDOMIZE);   /* what `setarch -R` does */
        dup2(p[1], 1);
        execl("/proc/self/exe", "test_layout", "--report", (char *)NULL);
        _exit(127);
    }
    close(p[1]);
    ssize_t n = read(p[0], out, len - 1);
    out[n > 0 ? n : 0] = '\0';
    close(p[0]);
    waitpid(c, NULL, 0);
    return 0;
}

static sigjmp_buf env;
static void on_segv(int s) { (void)s; siglongjmp(env, 1); }

int main(int argc, char **argv)
{
    if (argc > 1 && strcmp(argv[1], "--report") == 0) { report_addresses(); return 0; }

    struct mapping m;
    CHECK(find_mapping((void *)main, &m), "main is mapped");
    CHECK(strncmp(m.perms, "r-x", 3) == 0, "code is readable+executable, not writable (%s)", m.perms);
    CHECK(strstr(m.name, "test_layout") != NULL, "code comes from our executable (%s)", m.name);

    CHECK(find_mapping(&global_data, &m) && strncmp(m.perms, "rw-", 3) == 0, "data is rw- (%s)", m.perms);

    int local = 0;
    CHECK(find_mapping(&local, &m) && strcmp(m.name, "[stack]") == 0, "locals are on [stack] (%s)", m.name);

    void *small = malloc(100);
    CHECK(find_mapping(small, &m) && strcmp(m.name, "[heap]") == 0, "small malloc from the brk heap (%s)", m.name);
    void *large = malloc(8 << 20);
    CHECK(find_mapping(large, &m) && m.name[0] == '\0', "8 MiB malloc is its own anonymous mmap (%s)", m.name);
    free(small);
    free(large);

    /* ASLR: two runs place the stack (and the PIE executable) differently; with ADDR_NO_RANDOMIZE they match */
    FILE *f = fopen("/proc/sys/kernel/randomize_va_space", "r");
    int aslr = 0;
    if (f) { if (fscanf(f, "%d", &aslr) != 1) aslr = 0; fclose(f); }
    char a[128], b[128];
    spawn_report(1, a, sizeof a);
    spawn_report(1, b, sizeof b);
    CHECK(strcmp(a, b) == 0 && a[0], "without randomisation two runs agree: '%s' vs '%s'", a, b);
    if (aslr >= 1) {
        spawn_report(0, a, sizeof a);
        spawn_report(0, b, sizeof b);
        CHECK(strcmp(a, b) != 0, "with ASLR (randomize_va_space=%d) runs differ: '%s'", aslr, a);
    } else {
        printf("  (ASLR is disabled on this machine: randomize_va_space=0)\n");
    }

    /* the upper half belongs to the kernel: a user-mode access faults */
    struct sigaction sa;
    memset(&sa, 0, sizeof sa);
    sa.sa_handler = on_segv;
    sigaction(SIGSEGV, &sa, NULL);
    volatile int faulted = 0;
    if (sigsetjmp(env, 1) == 0) {
        volatile char *kernel = (volatile char *)0xffffffff81000000UL;   /* typical x86-64 kernel text address */
        (void)*kernel;
    } else {
        faulted = 1;
    }
    CHECK(faulted, "reading a kernel address from user mode raises SIGSEGV");
    return check_done();
}
