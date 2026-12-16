/* layout — print where each kind of object lives in this process, with the mapping that contains it */
#define _GNU_SOURCE
#include <stdio.h>
#include <stdlib.h>
#include <sys/auxv.h>
#include <unistd.h>
#include "maps.h"

int initialised_global = 42;        /* .data */
int zeroed_global;                  /* .bss */
const char rodata[] = "read-only";  /* .rodata */

static void show(const char *what, const void *p)
{
    struct mapping m = {0};
    if (find_mapping(p, &m))
        printf("%-26s %18p  %s  %s\n", what, p, m.perms, m.name[0] ? m.name : "(anonymous)");
    else
        printf("%-26s %18p  (not mapped)\n", what, p);
}

int main(void)
{
    int on_stack = 0;
    void *small = malloc(64), *large = malloc(4 << 20);
    show("code (main)", (void *)main);
    show("read-only data", rodata);
    show("initialised global", &initialised_global);
    show("zeroed global (.bss)", &zeroed_global);
    show("small malloc (64 B)", small);
    show("large malloc (4 MiB)", large);
    show("libc code (printf)", (void *)printf);
    show("stack variable", &on_stack);
    show("vDSO", (void *)getauxval(AT_SYSINFO_EHDR));
    printf("\nfull map: cat /proc/%d/maps   (run twice: with ASLR the addresses change)\n", getpid());
    free(small);
    free(large);
    return 0;
}
