/*
 * test_fork — the process API's guarantees, checked:
 *   fork returns twice; the child gets a COPY of memory; exec replaces the program but keeps the pid and open fds;
 *   wait reports how a child ended; an orphan is re-parented.
 */
#define _GNU_SOURCE
#include <signal.h>
#include <string.h>
#include <sys/prctl.h>
#include <sys/wait.h>
#include <unistd.h>
#include "check.h"

int main(void)
{
    /* the child's memory is a copy: its writes don't reach the parent */
    int value = 1;
    int p[2];
    CHECK(pipe(p) == 0, "pipe");
    pid_t pid = fork();
    if (pid == 0) {
        value = 99;
        pid_t me = getpid(), parent = getppid();
        if (write(p[1], &me, sizeof me) < 0 || write(p[1], &parent, sizeof parent) < 0) _exit(1);
        _exit(value == 99 ? 0 : 1);
    }
    pid_t child_pid, child_parent;
    CHECK(read(p[0], &child_pid, sizeof child_pid) == sizeof child_pid, "read");
    CHECK(read(p[0], &child_parent, sizeof child_parent) == sizeof child_parent, "read");
    int st;
    waitpid(pid, &st, 0);
    CHECK_EQ_INT(child_pid, pid);                     /* fork returned the child's pid to the parent */
    CHECK_EQ_INT(child_parent, getpid());
    CHECK(WIFEXITED(st) && WEXITSTATUS(st) == 0, "child exited 0");
    CHECK_EQ_INT(value, 1);                           /* untouched in the parent */

    /* exec keeps the pid and the open file descriptors, replaces everything else */
    pid = fork();
    if (pid == 0) {
        dup2(p[1], STDOUT_FILENO);
        execlp("sh", "sh", "-c", "echo $$", (char *)NULL);
        _exit(127);
    }
    char buf[32] = {0};
    ssize_t n = read(p[0], buf, sizeof buf - 1);
    waitpid(pid, &st, 0);
    CHECK(n > 0 && atoi(buf) == pid, "sh's $$ (%s) should equal the forked pid %d", buf, (int)pid);

    /* wait() distinguishes exit codes from deaths by signal */
    pid = fork();
    if (pid == 0) _exit(42);
    waitpid(pid, &st, 0);
    CHECK(WIFEXITED(st) && WEXITSTATUS(st) == 42, "exit status 42");
    pid = fork();
    if (pid == 0) { pause(); _exit(0); }
    kill(pid, SIGKILL);
    waitpid(pid, &st, 0);
    CHECK(WIFSIGNALED(st) && WTERMSIG(st) == SIGKILL, "killed by SIGKILL");

    /* an orphan is adopted: by init, or by the nearest "subreaper" ancestor — make ourselves one */
    prctl(PR_SET_CHILD_SUBREAPER, 1);
    pid = fork();
    if (pid == 0) {
        pid_t grandchild = fork();
        if (grandchild == 0) {
            usleep(200 * 1000);                       /* by now our parent has exited */
            pid_t newparent = getppid();
            if (write(p[1], &newparent, sizeof newparent) < 0) _exit(1);
            _exit(0);
        }
        _exit(0);                                     /* orphan the grandchild */
    }
    waitpid(pid, &st, 0);
    pid_t adopted_by;
    CHECK(read(p[0], &adopted_by, sizeof adopted_by) == sizeof adopted_by, "read");
    CHECK_EQ_INT(adopted_by, getpid());               /* the subreaper (us) adopted the orphan */
    while (wait(NULL) > 0) {}                         /* reap it */

    return check_done();
}
