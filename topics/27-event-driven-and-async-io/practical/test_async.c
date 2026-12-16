/*
 * test_async — two ways to do many I/Os without a thread per I/O:
 *   epoll: one server thread serves 64 concurrent clients, each doing 100 round trips; non-blocking reads say EAGAIN;
 *   io_uring: 8 reads at different offsets submitted with ONE system call, completions matched by user_data,
 *            and a batch of 32 no-ops; read errors come back as negative results in the completion.
 */
#define _GNU_SOURCE
#include <arpa/inet.h>
#include <pthread.h>
#include <stdio.h>
#include <string.h>
#include "check.h"
#include "echo.h"
#include "uring.h"

#define CLIENTS 64
#define ROUNDS 100
static int port;
static atomic_int stop, client_failures;
static struct echo_stats stats;

static void *server(void *arg) { echo_loop(*(int *)arg, &stop, &stats); return NULL; }

static void *client(void *arg)
{
    long id = (long)arg;
    int s = socket(AF_INET, SOCK_STREAM, 0);
    struct sockaddr_in a = { .sin_family = AF_INET, .sin_port = htons((uint16_t)port), .sin_addr.s_addr = htonl(INADDR_LOOPBACK) };
    if (connect(s, (struct sockaddr *)&a, sizeof a)) { atomic_fetch_add(&client_failures, 1); return NULL; }
    char msg[64], back[64];
    for (int r = 0; r < ROUNDS; r++) {
        int n = snprintf(msg, sizeof msg, "client %ld round %d", id, r);
        if (write(s, msg, (size_t)n) != n) { atomic_fetch_add(&client_failures, 1); break; }
        int got = 0;
        while (got < n) { ssize_t k = read(s, back + got, (size_t)(n - got)); if (k <= 0) break; got += (int)k; }
        if (got != n || memcmp(msg, back, (size_t)n)) { atomic_fetch_add(&client_failures, 1); break; }
    }
    close(s);
    return NULL;
}

int main(void)
{
    /* epoll echo server */
    int ls = listen_tcp(0, &port);
    CHECK(ls >= 0, "listen");
    pthread_t srv, cl[CLIENTS];
    pthread_create(&srv, NULL, server, &ls);
    for (long i = 0; i < CLIENTS; i++) pthread_create(&cl[i], NULL, client, (void *)i);
    for (int i = 0; i < CLIENTS; i++) pthread_join(cl[i], NULL);
    atomic_store(&stop, 1);
    pthread_join(srv, NULL);
    printf("  epoll: 1 server thread, %ld connections, %ld bytes echoed, %ld wake-ups\n",
           atomic_load(&stats.accepted), atomic_load(&stats.bytes), atomic_load(&stats.wakeups));
    CHECK_EQ_INT(atomic_load(&client_failures), 0);
    CHECK_EQ_INT(atomic_load(&stats.accepted), CLIENTS);
    CHECK(atomic_load(&stats.wakeups) < CLIENTS * ROUNDS, "events are batched: fewer wake-ups than messages");

    int p[2];
    CHECK(pipe(p) == 0, "pipe");
    set_nonblocking(p[0]);
    char c;
    errno = 0;
    CHECK(read(p[0], &c, 1) == -1 && errno == EAGAIN, "a non-blocking read with no data says EAGAIN instead of sleeping");

    /* io_uring */
    struct uring r;
    if (uring_init(&r, 64) != 0) {
        printf("  SKIP io_uring: not available here (%s)\n", strerror(errno));
        return check_done();
    }
    char path[] = "/tmp/uring-XXXXXX";
    int fd = mkstemp(path);
    unlink(path);
    char data[8 * 4096];
    for (int i = 0; i < 8; i++) memset(data + i * 4096, 'A' + i, 4096);
    CHECK(write(fd, data, sizeof data) == sizeof data, "write test file");

    static char out[8][4096];
    for (int i = 7; i >= 0; i--) {                           /* submit in reverse order: completion order is free */
        struct io_uring_sqe *sqe = uring_sqe(&r);
        sqe->opcode = IORING_OP_READ;
        sqe->fd = fd;
        sqe->addr = (uint64_t)(uintptr_t)out[i];
        sqe->len = 4096;
        sqe->off = (uint64_t)i * 4096;
        sqe->user_data = (uint64_t)i;                        /* how we'll recognise the completion */
    }
    int submitted = uring_submit_and_wait(&r, 8);
    CHECK_EQ_INT(submitted, 8);                              /* 8 reads, one system call */
    int done = 0, good = 0;
    struct io_uring_cqe cqe;
    while (done < 8 && uring_reap(&r, &cqe)) {
        int i = (int)cqe.user_data;
        if (cqe.res == 4096 && out[i][0] == 'A' + i && out[i][4095] == 'A' + i) good++;
        done++;
    }
    CHECK_EQ_INT(good, 8);

    for (int i = 0; i < 32; i++) { struct io_uring_sqe *sqe = uring_sqe(&r); sqe->opcode = IORING_OP_NOP; sqe->user_data = 1000 + i; }
    CHECK_EQ_INT(uring_submit_and_wait(&r, 32), 32);
    int nops = 0;
    while (uring_reap(&r, &cqe)) nops += cqe.res == 0 && cqe.user_data >= 1000;
    CHECK_EQ_INT(nops, 32);

    struct io_uring_sqe *sqe = uring_sqe(&r);                /* errors are results, not errno */
    sqe->opcode = IORING_OP_READ;
    sqe->fd = 9999;
    sqe->addr = (uint64_t)(uintptr_t)out[0];
    sqe->len = 16;
    sqe->user_data = 77;
    uring_submit_and_wait(&r, 1);
    CHECK(uring_reap(&r, &cqe) && cqe.user_data == 77 && cqe.res == -EBADF, "bad fd → cqe.res = -EBADF (%d)", cqe.res);
    close(fd);
    close(r.fd);
    return check_done();
}
