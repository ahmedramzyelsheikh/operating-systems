/*
 * echo.h — an event loop: one thread, non-blocking sockets, epoll. The loop sleeps in epoll_wait until some socket is
 * ready, then does exactly the non-blocking work that's possible (accept, read, write) and goes back to sleep.
 * No thread per connection, so 10,000 idle connections cost almost nothing.
 */
#ifndef ECHO_H
#define ECHO_H

#ifndef _GNU_SOURCE
#define _GNU_SOURCE                          /* accept4 */
#endif

#include <errno.h>
#include <fcntl.h>
#include <netinet/in.h>
#include <stdatomic.h>
#include <sys/epoll.h>
#include <sys/socket.h>
#include <unistd.h>

static inline void set_nonblocking(int fd) { fcntl(fd, F_SETFL, fcntl(fd, F_GETFL) | O_NONBLOCK); }

/* listen on 127.0.0.1:port (0 = any free port); returns the fd and stores the port actually chosen */
static inline int listen_tcp(int port, int *chosen)
{
    int s = socket(AF_INET, SOCK_STREAM, 0), one = 1;
    setsockopt(s, SOL_SOCKET, SO_REUSEADDR, &one, sizeof one);
    struct sockaddr_in a = { .sin_family = AF_INET, .sin_port = htons((uint16_t)port), .sin_addr.s_addr = htonl(INADDR_LOOPBACK) };
    if (bind(s, (struct sockaddr *)&a, sizeof a) || listen(s, 512)) return -1;
    socklen_t len = sizeof a;
    getsockname(s, (struct sockaddr *)&a, &len);
    *chosen = ntohs(a.sin_port);
    set_nonblocking(s);
    return s;
}

struct echo_stats { atomic_long accepted, bytes, wakeups; };

/* Serve until *stop becomes 1. Echoes everything back (simplified: assumes the reply fits the socket buffer). */
static inline void echo_loop(int listener, atomic_int *stop, struct echo_stats *st)
{
    int ep = epoll_create1(EPOLL_CLOEXEC);
    struct epoll_event ev = { .events = EPOLLIN, .data.fd = listener }, events[64];
    epoll_ctl(ep, EPOLL_CTL_ADD, listener, &ev);
    char buf[4096];
    while (!atomic_load(stop)) {
        int n = epoll_wait(ep, events, 64, 50);              /* sleep until something is ready (or 50 ms) */
        if (n > 0) atomic_fetch_add(&st->wakeups, 1);
        for (int i = 0; i < n; i++) {
            int fd = events[i].data.fd;
            if (fd == listener) {
                int c;
                while ((c = accept4(listener, NULL, NULL, SOCK_NONBLOCK)) >= 0) {   /* drain all pending connections */
                    struct epoll_event cev = { .events = EPOLLIN | EPOLLRDHUP, .data.fd = c };
                    epoll_ctl(ep, EPOLL_CTL_ADD, c, &cev);
                    atomic_fetch_add(&st->accepted, 1);
                }
                continue;
            }
            ssize_t r;
            while ((r = read(fd, buf, sizeof buf)) > 0) {    /* drain what's readable now */
                if (write(fd, buf, (size_t)r) != r) break;
                atomic_fetch_add(&st->bytes, r);
            }
            if (r == 0 || (r < 0 && errno != EAGAIN)) { epoll_ctl(ep, EPOLL_CTL_DEL, fd, NULL); close(fd); }
        }
    }
    close(ep);
}

#endif
