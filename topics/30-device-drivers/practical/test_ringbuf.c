/*
 * test_ringbuf — exercises /dev/ringbuf_lab from user space (run by test.sh after loading the module):
 *   write then read; wrap-around; partial writes when full; EAGAIN with O_NONBLOCK; poll readiness;
 *   a blocked reader woken by a writer in another process; ioctls; -ENOTTY for unknown ioctls.
 */
#define _GNU_SOURCE
#include <errno.h>
#include <fcntl.h>
#include <poll.h>
#include <string.h>
#include <sys/ioctl.h>
#include <sys/wait.h>
#include <time.h>
#include <unistd.h>
#include "check.h"
#include "ringbuf_lab.h"

int main(void)
{
    int fd = open("/dev/ringbuf_lab", O_RDWR);
    if (fd < 0) SKIP("/dev/ringbuf_lab not present (module not loaded)");
    ioctl(fd, RB_IOC_CLEAR);

    char buf[RB_SIZE * 2];
    CHECK_EQ_INT(write(fd, "hello, driver", 13), 13);
    int count = -1;
    CHECK(ioctl(fd, RB_IOC_COUNT, &count) == 0 && count == 13, "ioctl count = %d", count);
    memset(buf, 0, sizeof buf);
    CHECK(read(fd, buf, sizeof buf) == 13 && strcmp(buf, "hello, driver") == 0, "read back '%s'", buf);

    /* wrap-around: fill most of the buffer, drain it, then write across the end */
    memset(buf, 'x', 3000);
    CHECK_EQ_INT(write(fd, buf, 3000), 3000);
    CHECK_EQ_INT(read(fd, buf, 3000), 3000);
    char pattern[2000];
    for (int i = 0; i < 2000; i++) pattern[i] = (char)('a' + i % 26);
    CHECK_EQ_INT(write(fd, pattern, 2000), 2000);              /* starts at offset 3013, wraps past 4096 */
    CHECK(read(fd, buf, 2000) == 2000 && memcmp(buf, pattern, 2000) == 0, "data intact across the wrap");

    /* full buffer: a partial write, then EAGAIN in non-blocking mode */
    memset(buf, 'y', sizeof buf);
    CHECK_EQ_INT(write(fd, buf, sizeof buf), RB_SIZE);          /* only 4096 of 8192 fit */
    int nb = open("/dev/ringbuf_lab", O_RDWR | O_NONBLOCK);
    errno = 0;
    CHECK(write(nb, "z", 1) == -1 && errno == EAGAIN, "write to a full buffer with O_NONBLOCK → EAGAIN");
    struct pollfd p = { .fd = nb, .events = POLLIN | POLLOUT };
    CHECK(poll(&p, 1, 0) == 1 && (p.revents & POLLIN) && !(p.revents & POLLOUT), "poll: readable, not writable");
    ioctl(fd, RB_IOC_CLEAR);
    errno = 0;
    CHECK(read(nb, buf, 1) == -1 && errno == EAGAIN, "read from an empty buffer with O_NONBLOCK → EAGAIN");
    p.revents = 0;
    CHECK(poll(&p, 1, 0) == 1 && !(p.revents & POLLIN) && (p.revents & POLLOUT), "poll: writable, not readable");

    /* blocking: a child reads (and sleeps in the driver's wait queue) until the parent writes 200 ms later */
    pid_t c = fork();
    if (c == 0) {
        struct timespec a, b;
        clock_gettime(CLOCK_MONOTONIC, &a);
        char r[8] = {0};
        ssize_t n = read(fd, r, sizeof r - 1);
        clock_gettime(CLOCK_MONOTONIC, &b);
        long waited = (b.tv_sec - a.tv_sec) * 1000 + (b.tv_nsec - a.tv_nsec) / 1000000;
        _exit(n == 4 && strcmp(r, "wake") == 0 && waited >= 150 ? 0 : 1);
    }
    usleep(200 * 1000);
    CHECK_EQ_INT(write(fd, "wake", 4), 4);
    int st;
    waitpid(c, &st, 0);
    CHECK(WIFEXITED(st) && WEXITSTATUS(st) == 0, "the blocked reader slept until the write woke it");

    errno = 0;
    CHECK(ioctl(fd, _IO('q', 99)) == -1 && errno == ENOTTY, "unknown ioctl → ENOTTY");
    close(nb);
    close(fd);
    return check_done();
}
