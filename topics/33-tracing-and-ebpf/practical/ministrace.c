/* ministrace — `bin/ministrace ls /tmp`  (or `bin/ministrace -d mkdir mkdir /tmp/x` to deny a call) */
#include <stdlib.h>
#include "tracer.h"

static void print(const struct trace_event *e, void *arg)
{
    (void)arg;
    const char *name = syscall_name(e->nr);
    char num[24];
    if (!name) { snprintf(num, sizeof num, "syscall_%ld", e->nr); name = num; }
    if (e->path[0]) fprintf(stderr, "%s(\"%s\") = %ld\n", name, e->path, e->ret);
    else fprintf(stderr, "%s(0x%lx, 0x%lx, 0x%lx) = %ld\n", name, e->args[0], e->args[1], e->args[2], e->ret);
}

int main(int argc, char **argv)
{
    long deny[1];
    int ndeny = 0, first = 1;
    if (argc > 3 && strcmp(argv[1], "-d") == 0) {
        for (long nr = 0; nr < 512; nr++) if (syscall_name(nr) && !strcmp(syscall_name(nr), argv[2])) { deny[0] = nr; ndeny = 1; }
        first = 3;
    }
    if (argc <= first) { fprintf(stderr, "usage: ministrace [-d syscall] command [args...]\n"); return 2; }
    int rc = trace_run(argv + first, deny, ndeny, print, NULL);
    if (rc < 0) { fprintf(stderr, "ptrace not available here\n"); return 1; }
    fprintf(stderr, "+++ exited with %d +++\n", rc);
    return rc;
}
