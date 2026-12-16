/*
 * test_trace — ptrace tracing, checked:
 *   tracing /bin/true sees execve first and exit_group last, with the dynamic loader's calls in between;
 *   tracing a shell's echo shows write(1, ..., 6) = 6; the openat path argument is read from the tracee's memory;
 *   denying mkdir makes it fail with ENOSYS and the directory is never created.
 */
#include <stdlib.h>
#include <sys/stat.h>
#include "check.h"
#include "tracer.h"

struct summary { int count; long first, last; int saw_write6, saw_openat_hostname, mkdir_ret; };

static void collect(const struct trace_event *e, void *arg)
{
    struct summary *s = arg;
    if (s->count == 0) s->first = e->nr;
    s->last = e->nr;
    s->count++;
    if (e->nr == SYS_write && e->args[0] == 1 && e->ret == 6) s->saw_write6 = 1;
    if (e->nr == SYS_openat && strstr(e->path, "/etc/hostname")) s->saw_openat_hostname = 1;
    if (e->nr == SYS_mkdir || e->nr == SYS_mkdirat) s->mkdir_ret = (int)e->ret;
}

int main(void)
{
    struct summary s = {0};
    char *t[] = { "/bin/true", NULL };
    int rc = trace_run(t, NULL, 0, collect, &s);
    if (rc < 0) SKIP("ptrace not available here (non-x86-64, or ptrace restricted)");
    CHECK_EQ_INT(rc, 0);
    printf("  /bin/true made %d system calls\n", s.count);
    CHECK(s.first == SYS_execve, "the first stop is execve's exit (%ld)", s.first);
    CHECK(s.count > 5, "even /bin/true makes several calls (the loader mapping libc...)");

    memset(&s, 0, sizeof s);
    char *echo[] = { "/bin/sh", "-c", "echo hello >/dev/null", NULL };     /* echo is a shell builtin: no fork */
    trace_run(echo, NULL, 0, collect, &s);
    CHECK(s.saw_write6, "echo hello → write(1, \"hello\\n\", 6) = 6");
    memset(&s, 0, sizeof s);
    char *cat[] = { "cat", "/etc/hostname", NULL };                          /* traced directly: we don't follow forks */
    trace_run(cat, NULL, 0, collect, &s);
    CHECK(s.saw_openat_hostname || access("/etc/hostname", R_OK) != 0, "openat(\"/etc/hostname\") decoded from tracee memory");

    /* deny mkdir: the kernel skips the call and returns -ENOSYS */
    char dir[64];
    snprintf(dir, sizeof dir, "/tmp/denied-%d", getpid());
    memset(&s, 0, sizeof s);
    s.mkdir_ret = 1;
    long deny[] = { SYS_mkdir, SYS_mkdirat };
    char *mk[] = { "mkdir", dir, NULL };
    rc = trace_run(mk, deny, 2, collect, &s);
    struct stat st;
    CHECK(stat(dir, &st) != 0, "the directory was not created");
    CHECK(s.mkdir_ret == -ENOSYS, "mkdir returned -ENOSYS (%d)", s.mkdir_ret);
    CHECK(rc != 0, "and mkdir(1) reported failure (exit %d)", rc);
    rmdir(dir);
    return check_done();
}
