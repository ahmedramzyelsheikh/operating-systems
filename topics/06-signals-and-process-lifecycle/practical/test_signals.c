/*
 * test_signals — the rules of signals, demonstrated:
 *   1. a blocked signal stays pending until unblocked;
 *   2. standard signals don't queue (5 sends while blocked → 1 delivery), real-time signals do;
 *   3. a handler interrupts a blocking read: EINTR without SA_RESTART, transparent restart with it;
 *   4. SIGCHLD coalesces too, so a reaper must loop with WNOHANG;
 *   5. the self-pipe trick and signalfd turn signals into readable file descriptors;
 *   6. SIGKILL can't be caught; exec resets handled signals to default but keeps ignored ones ignored.
 */
#define _GNU_SOURCE
#include <errno.h>
#include <fcntl.h>
#include <poll.h>
#include <signal.h>
#include <string.h>
#include <sys/signalfd.h>
#include <sys/time.h>
#include <sys/wait.h>
#include <unistd.h>
#include "check.h"

static volatile sig_atomic_t usr1_count, rt_count, alarm_count, reaped;
static int self_pipe[2];

static void on_usr1(int s) { (void)s; usr1_count++; }
static void on_rt(int s) { (void)s; rt_count++; }
static void on_alarm(int s) { (void)s; alarm_count++; }

static void on_chld(int s)
{
    (void)s;
    int saved = errno;                              /* handlers must preserve errno */
    while (waitpid(-1, NULL, WNOHANG) > 0) reaped++;
    errno = saved;
}

static void on_usr2_selfpipe(int s)
{
    (void)s;
    int saved = errno;
    if (write(self_pipe[1], "!", 1) < 0) {}
    errno = saved;
}

static void handle(int sig, void (*fn)(int), int flags)
{
    struct sigaction sa;
    memset(&sa, 0, sizeof sa);
    sa.sa_handler = fn;
    sa.sa_flags = flags;
    sigemptyset(&sa.sa_mask);
    sigaction(sig, &sa, NULL);
}

static void block(int sig, int how)
{
    sigset_t s;
    sigemptyset(&s);
    sigaddset(&s, sig);
    sigprocmask(how, &s, NULL);
}

/* read() from a pipe that receives data after 200 ms, while an alarm fires at 50 ms */
static ssize_t read_with_interruption(int flags, int *err)
{
    int p[2];
    if (pipe(p) != 0) return -2;
    handle(SIGALRM, on_alarm, flags);
    pid_t child = fork();
    if (child == 0) { usleep(200 * 1000); if (write(p[1], "x", 1) < 0) {} _exit(0); }
    struct itimerval it = { .it_value = { .tv_usec = 50 * 1000 } };
    setitimer(ITIMER_REAL, &it, NULL);
    char c;
    ssize_t n = read(p[0], &c, 1);
    *err = errno;
    waitpid(child, NULL, 0);
    close(p[0]); close(p[1]);
    return n;
}

int main(void)
{
    /* 1 + 2: pending while blocked; standard signals coalesce */
    handle(SIGUSR1, on_usr1, 0);
    block(SIGUSR1, SIG_BLOCK);
    for (int i = 0; i < 5; i++) kill(getpid(), SIGUSR1);
    sigset_t pending;
    sigpending(&pending);
    CHECK(sigismember(&pending, SIGUSR1), "SIGUSR1 is pending while blocked");
    CHECK_EQ_INT(usr1_count, 0);
    block(SIGUSR1, SIG_UNBLOCK);
    CHECK_EQ_INT(usr1_count, 1);                    /* five sends, one delivery */

    /* real-time signals queue: five sends, five deliveries */
    handle(SIGRTMIN, on_rt, 0);
    block(SIGRTMIN, SIG_BLOCK);
    for (int i = 0; i < 5; i++) {
        union sigval v = { .sival_int = i };
        sigqueue(getpid(), SIGRTMIN, v);
    }
    block(SIGRTMIN, SIG_UNBLOCK);
    CHECK_EQ_INT(rt_count, 5);

    /* 3: EINTR vs SA_RESTART */
    int err = 0;
    ssize_t n = read_with_interruption(0, &err);
    CHECK(n == -1 && err == EINTR, "without SA_RESTART read fails with EINTR (n=%zd, errno=%d)", n, err);
    n = read_with_interruption(SA_RESTART, &err);
    CHECK(n == 1, "with SA_RESTART the kernel restarts read, which returns the byte (n=%zd)", n);
    CHECK_EQ_INT(alarm_count, 2);

    /* 4: twenty children exit almost at once; SIGCHLDs coalesce, the WNOHANG loop still reaps them all */
    handle(SIGCHLD, on_chld, SA_RESTART | SA_NOCLDSTOP);
    for (int i = 0; i < 20; i++) if (fork() == 0) _exit(0);
    for (int i = 0; i < 100 && reaped < 20; i++) usleep(10 * 1000);
    CHECK_EQ_INT(reaped, 20);
    handle(SIGCHLD, SIG_DFL, 0);

    /* 5a: the self-pipe trick — a handler writes a byte, poll() wakes up */
    CHECK(pipe2(self_pipe, O_NONBLOCK | O_CLOEXEC) == 0, "pipe2");
    handle(SIGUSR2, on_usr2_selfpipe, SA_RESTART);
    kill(getpid(), SIGUSR2);
    struct pollfd pfd = { .fd = self_pipe[0], .events = POLLIN };
    CHECK(poll(&pfd, 1, 1000) == 1 && (pfd.revents & POLLIN), "poll wakes on the self-pipe");

    /* 5b: signalfd — block the signal, then read it as a structure, no handler at all */
    block(SIGUSR2, SIG_BLOCK);
    sigset_t s;
    sigemptyset(&s);
    sigaddset(&s, SIGUSR2);
    int sfd = signalfd(-1, &s, SFD_CLOEXEC);
    CHECK(sfd >= 0, "signalfd");
    kill(getpid(), SIGUSR2);
    struct signalfd_siginfo info;
    CHECK(read(sfd, &info, sizeof info) == sizeof info, "read signalfd");
    CHECK_EQ_INT(info.ssi_signo, SIGUSR2);
    CHECK_EQ_INT(info.ssi_pid, getpid());           /* signalfd says who sent it */

    /* 6: SIGKILL and SIGSTOP can't be caught or ignored */
    struct sigaction sa;
    memset(&sa, 0, sizeof sa);
    sa.sa_handler = on_usr1;
    errno = 0;
    CHECK(sigaction(SIGKILL, &sa, NULL) == -1 && errno == EINVAL, "SIGKILL can't be caught");

    /* exec: a caught signal goes back to default (kills), an ignored one stays ignored (survives) */
    int status;
    pid_t c = fork();
    if (c == 0) { signal(SIGUSR1, SIG_IGN); execlp("sh", "sh", "-c", "kill -USR1 $$; exit 7", (char *)NULL); _exit(1); }
    waitpid(c, &status, 0);
    CHECK(WIFEXITED(status) && WEXITSTATUS(status) == 7, "ignored SIGUSR1 stays ignored across exec");
    c = fork();
    if (c == 0) { handle(SIGUSR1, on_usr1, 0); execlp("sh", "sh", "-c", "kill -USR1 $$; exit 7", (char *)NULL); _exit(1); }
    waitpid(c, &status, 0);
    CHECK(WIFSIGNALED(status) && WTERMSIG(status) == SIGUSR1, "a handled signal is reset to default by exec");

    return check_done();
}
