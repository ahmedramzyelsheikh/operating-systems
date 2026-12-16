/*
 * test_ipc — the guarantees of each IPC mechanism, checked:
 *   pipes have a capacity (64 KiB by default) and writes up to PIPE_BUF are atomic;
 *   a FIFO is a pipe with a name; shared memory + semaphores move data with no copies through the kernel;
 *   message queues deliver by priority; UNIX sockets can pass open file descriptors and identify the peer.
 */
#define _GNU_SOURCE
#include <errno.h>
#include <fcntl.h>
#include <limits.h>
#include <mqueue.h>
#include <string.h>
#include <sys/mman.h>
#include <sys/socket.h>
#include <sys/stat.h>
#include <sys/wait.h>
#include <unistd.h>
#include "check.h"
#include "shmring.h"

static void test_pipe_capacity(void)
{
    int p[2];
    CHECK(pipe2(p, O_NONBLOCK) == 0, "pipe2");
    int cap = fcntl(p[1], F_GETPIPE_SZ);
    char buf[4096] = {0};
    long total = 0;
    ssize_t n;
    while ((n = write(p[1], buf, sizeof buf)) > 0) total += n;
    CHECK(n == -1 && errno == EAGAIN, "a full non-blocking pipe says EAGAIN");
    CHECK_EQ_INT(total, cap);                       /* usually 65536: 16 pages */
    printf("  pipe capacity: %d bytes\n", cap);
    close(p[0]); close(p[1]);
}

static void test_pipe_atomicity(void)
{
    /* four writers, 2000 records each of 512 bytes (≤ PIPE_BUF = 4096): records must never interleave */
    enum { WRITERS = 4, RECORDS = 2000, SZ = 512 };
    int p[2];
    CHECK(pipe(p) == 0, "pipe");
    for (int w = 0; w < WRITERS; w++) {
        if (fork() == 0) {
            close(p[0]);
            char rec[SZ];
            memset(rec, 'A' + w, SZ);
            for (int i = 0; i < RECORDS; i++) if (write(p[1], rec, SZ) != SZ) _exit(1);
            _exit(0);
        }
    }
    close(p[1]);
    char rec[SZ];
    int counts[WRITERS] = {0}, torn = 0;
    for (;;) {
        size_t got = 0;
        ssize_t n = 0;
        while (got < SZ && (n = read(p[0], rec + got, SZ - got)) > 0) got += (size_t)n;
        if (got == 0) break;
        for (int i = 1; i < SZ; i++) if (rec[i] != rec[0]) { torn++; break; }
        if (rec[0] >= 'A' && rec[0] < 'A' + WRITERS) counts[rec[0] - 'A']++;
    }
    while (wait(NULL) > 0) {}
    close(p[0]);
    CHECK_EQ_INT(torn, 0);
    for (int w = 0; w < WRITERS; w++) CHECK_EQ_INT(counts[w], RECORDS);
    CHECK(PIPE_BUF >= 512, "PIPE_BUF is %d", PIPE_BUF);
}

static void test_fifo(void)
{
    char path[] = "/tmp/ipc-fifo-XXXXXX";
    int tmp = mkstemp(path);
    close(tmp);
    unlink(path);
    CHECK(mkfifo(path, 0600) == 0, "mkfifo");
    if (fork() == 0) {
        int fd = open(path, O_WRONLY);              /* blocks until a reader opens the other end */
        if (write(fd, "via fifo", 8) != 8) _exit(1);
        _exit(0);
    }
    int fd = open(path, O_RDONLY);
    char buf[16] = {0};
    CHECK(read(fd, buf, sizeof buf) == 8 && strcmp(buf, "via fifo") == 0, "fifo read '%s'", buf);
    close(fd);
    wait(NULL);
    unlink(path);
}

static void test_shared_memory(void)
{
    /* POSIX shared memory: a named object (/dev/shm/...) mapped by both processes */
    char name[64];
    snprintf(name, sizeof name, "/ipclab-%d", getpid());
    int fd = shm_open(name, O_CREAT | O_EXCL | O_RDWR, 0600);
    CHECK(fd >= 0, "shm_open");
    CHECK(ftruncate(fd, sizeof(struct ring)) == 0, "ftruncate");
    struct ring *r = mmap(NULL, sizeof *r, PROT_READ | PROT_WRITE, MAP_SHARED, fd, 0);
    ring_init(r);
    enum { COUNT = 200000 };
    if (fork() == 0) {
        for (long i = 1; i <= COUNT; i++) ring_put(r, i);
        _exit(0);
    }
    long sum = 0, prev = 0, ordered = 1;
    for (long i = 0; i < COUNT; i++) {
        long v = ring_get(r);
        if (v != prev + 1) ordered = 0;
        prev = v;
        sum += v;
    }
    wait(NULL);
    CHECK(ordered, "values arrive in order through the ring");
    CHECK_EQ_INT(sum, (long)COUNT * (COUNT + 1) / 2);
    munmap(r, sizeof *r);
    close(fd);
    shm_unlink(name);
}

static void test_message_queue(void)
{
    char name[64];
    snprintf(name, sizeof name, "/ipclab-mq-%d", getpid());
    struct mq_attr attr = { .mq_maxmsg = 8, .mq_msgsize = 32 };
    mqd_t q = mq_open(name, O_CREAT | O_EXCL | O_RDWR, 0600, &attr);
    if (q == (mqd_t)-1) { printf("  (POSIX message queues unavailable here: %s)\n", strerror(errno)); return; }
    mq_send(q, "low", 4, 1);
    mq_send(q, "high", 5, 9);
    mq_send(q, "mid", 4, 5);
    char buf[32];
    unsigned prio;
    const char *expect[] = { "high", "mid", "low" };
    for (int i = 0; i < 3; i++) {
        mq_receive(q, buf, sizeof buf, &prio);
        CHECK(strcmp(buf, expect[i]) == 0, "message %d: got '%s' (priority %u)", i, buf, prio);
    }
    mq_close(q);
    mq_unlink(name);
}

static void test_fd_passing(void)
{
    /* the child opens a file the parent never opened, and sends the OPEN DESCRIPTOR over a UNIX socket */
    int sv[2];
    CHECK(socketpair(AF_UNIX, SOCK_STREAM, 0, sv) == 0, "socketpair");
    char path[] = "/tmp/ipc-secret-XXXXXX";
    int tmp = mkstemp(path);
    if (write(tmp, "contents only the child opened", 30) != 30) return;
    close(tmp);
    pid_t child = fork();
    if (child == 0) {
        int fd = open(path, O_RDONLY);
        char dummy = '!';
        struct iovec io = { &dummy, 1 };
        char ctrl[CMSG_SPACE(sizeof(int))];
        struct msghdr m = { .msg_iov = &io, .msg_iovlen = 1, .msg_control = ctrl, .msg_controllen = sizeof ctrl };
        struct cmsghdr *c = CMSG_FIRSTHDR(&m);
        c->cmsg_level = SOL_SOCKET;
        c->cmsg_type = SCM_RIGHTS;
        c->cmsg_len = CMSG_LEN(sizeof(int));
        memcpy(CMSG_DATA(c), &fd, sizeof fd);
        _exit(sendmsg(sv[1], &m, 0) == 1 ? 0 : 1);
    }
    close(sv[1]);                                    /* so recvmsg sees EOF instead of hanging if the child fails */
    char dummy;
    struct iovec io = { &dummy, 1 };
    char ctrl[CMSG_SPACE(sizeof(int))];
    struct msghdr m = { .msg_iov = &io, .msg_iovlen = 1, .msg_control = ctrl, .msg_controllen = sizeof ctrl };
    waitpid(child, NULL, 0);
    CHECK(recvmsg(sv[0], &m, 0) == 1, "recvmsg");
    struct cmsghdr *cm = CMSG_FIRSTHDR(&m);
    CHECK(cm && cm->cmsg_type == SCM_RIGHTS, "a descriptor arrived");
    if (!cm) return;
    int received;
    memcpy(&received, CMSG_DATA(cm), sizeof received);
    unlink(path);                                    /* the name is gone, but the passed descriptor keeps the file alive */
    char buf[64] = {0};
    CHECK(read(received, buf, sizeof buf) == 30, "read through the passed descriptor");
    CHECK(strcmp(buf, "contents only the child opened") == 0, "got '%s'", buf);
    close(received);

    /* SO_PEERCRED: the kernel tells us who is on the other end of a UNIX socket */
    int sv2[2];
    CHECK(socketpair(AF_UNIX, SOCK_STREAM, 0, sv2) == 0, "socketpair");
    struct ucred cred;
    socklen_t len = sizeof cred;
    getsockopt(sv2[0], SOL_SOCKET, SO_PEERCRED, &cred, &len);
    CHECK_EQ_INT(cred.pid, getpid());
    CHECK_EQ_INT(cred.uid, getuid());
}

int main(void)
{
    test_pipe_capacity();
    test_pipe_atomicity();
    test_fifo();
    test_shared_memory();
    test_message_queue();
    test_fd_passing();
    return check_done();
}
