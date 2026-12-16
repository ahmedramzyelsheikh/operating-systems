/*
 * test_proc — what /proc tells us about processes, checked against the system calls that should agree:
 *   our own pid/ppid/name/state; a sleeping child; a zombie; thread count; and a deliberately nasty name.
 */
#define _GNU_SOURCE
#include <pthread.h>
#include <signal.h>
#include <string.h>
#include <sys/prctl.h>
#include <sys/wait.h>
#include <unistd.h>
#include "check.h"
#include "proc.h"

static void *idle(void *arg) { (void)arg; pause(); return NULL; }

int main(void)
{
    struct procinfo me;
    CHECK(proc_read(getpid(), &me) == 0, "read /proc/self");
    CHECK_EQ_INT(me.pid, getpid());
    CHECK_EQ_INT(me.ppid, getppid());
    CHECK(me.state == 'R', "we are running while reading our own stat (got %c)", me.state);
    CHECK(strcmp(me.comm, "test_proc") == 0, "comm is the executable name, got '%s'", me.comm);
    CHECK_EQ_INT(me.threads, 1);
    CHECK(me.rss_kb > 0, "a running process has resident pages");

    /* a thread shows up in the thread count (and as /proc/<pid>/task/<tid>) */
    pthread_t t;
    pthread_create(&t, NULL, idle, NULL);
    usleep(50 * 1000);
    proc_read(getpid(), &me);
    CHECK_EQ_INT(me.threads, 2);

    /* a child blocked in pause() is Sleeping; after it exits and before we wait(), it is a Zombie */
    pid_t child = fork();
    if (child == 0) { pause(); _exit(7); }
    usleep(100 * 1000);
    struct procinfo c;
    CHECK(proc_read(child, &c) == 0, "child visible in /proc");
    CHECK(c.state == 'S', "child in pause() should be S, got %c", c.state);
    CHECK_EQ_INT(c.ppid, getpid());

    kill(child, SIGTERM);
    usleep(100 * 1000);
    proc_read(child, &c);
    CHECK(c.state == 'Z', "an exited but un-waited child is a zombie, got %c", c.state);
    int status;
    waitpid(child, &status, 0);
    CHECK(proc_read(child, &c) == -1, "after wait() the zombie is gone");

    /* names can contain ')' and spaces: parse up to the LAST ')' */
    prctl(PR_SET_NAME, "x) y (z");
    proc_read(getpid(), &me);
    CHECK(strcmp(me.comm, "x) y (z") == 0, "tricky name parsed as '%s'", me.comm);
    CHECK_EQ_INT(me.ppid, getppid());

    struct procinfo parsed;
    CHECK(proc_parse_stat("42 (a) b) S 1 42 42 0 -1 4194560 100 0 0 0 7 3 0 0 20 0 3 0 1000 0 0", &parsed) == 0, "parse");
    CHECK(strcmp(parsed.comm, "a) b") == 0 && parsed.state == 'S' && parsed.ppid == 1 && parsed.threads == 3,
          "comm '%s' state %c ppid %d threads %ld", parsed.comm, parsed.state, parsed.ppid, parsed.threads);
    CHECK(parsed.utime_ticks == 7 && parsed.stime_ticks == 3, "times %llu %llu", parsed.utime_ticks, parsed.stime_ticks);

    return check_done();
}
