/*
 * test_net — what the kernel's network stack promises, through the socket API on loopback:
 *   TCP is a byte stream (no message boundaries: three sends can arrive as one read), so applications frame messages;
 *   shutdown(SHUT_WR) half-closes (the peer sees EOF but can still reply); connecting to a closed port → ECONNREFUSED;
 *   UDP keeps datagram boundaries, and truncates a datagram bigger than the buffer (MSG_TRUNC tells you);
 *   Linux doubles SO_SNDBUF for bookkeeping; TCP_INFO exposes the connection's RTT, congestion window and state.
 */
#define _GNU_SOURCE
#include <arpa/inet.h>
#include <errno.h>
#include <netinet/in.h>
#include <netinet/tcp.h>
#include <string.h>
#include <sys/socket.h>
#include <unistd.h>
#include "check.h"

static struct sockaddr_in loopback(int port)
{
    return (struct sockaddr_in){ .sin_family = AF_INET, .sin_port = htons((uint16_t)port), .sin_addr.s_addr = htonl(INADDR_LOOPBACK) };
}

static int tcp_listener(int *port)
{
    int s = socket(AF_INET, SOCK_STREAM, 0);
    struct sockaddr_in a = loopback(0);
    bind(s, (struct sockaddr *)&a, sizeof a);
    listen(s, 8);
    socklen_t l = sizeof a;
    getsockname(s, (struct sockaddr *)&a, &l);           /* the kernel picked a free ephemeral port */
    *port = ntohs(a.sin_port);
    return s;
}

static int tcp_connect(int port)
{
    int c = socket(AF_INET, SOCK_STREAM, 0);
    struct sockaddr_in a = loopback(port);
    return connect(c, (struct sockaddr *)&a, sizeof a) == 0 ? c : -1;
}

/* length-prefixed framing: the standard fix for "TCP has no message boundaries" */
static int send_msg(int fd, const char *m)
{
    uint32_t len = htonl((uint32_t)strlen(m));
    return write(fd, &len, 4) == 4 && write(fd, m, strlen(m)) == (ssize_t)strlen(m) ? 0 : -1;
}
static int read_full(int fd, void *buf, size_t n)
{
    size_t got = 0;
    while (got < n) { ssize_t k = read(fd, (char *)buf + got, n - got); if (k <= 0) return -1; got += (size_t)k; }
    return 0;
}
static int recv_msg(int fd, char *out, size_t cap)
{
    uint32_t len;
    if (read_full(fd, &len, 4)) return -1;
    len = ntohl(len);
    if (len >= cap || read_full(fd, out, len)) return -1;
    out[len] = '\0';
    return (int)len;
}

int main(void)
{
    int port, ls = tcp_listener(&port);
    CHECK(port > 1024, "ephemeral port %d", port);
    int c = tcp_connect(port), s = accept(ls, NULL, NULL);
    CHECK(c >= 0 && s >= 0, "connect + accept (the 3-way handshake happened in the kernel)");

    /* a byte stream: three writes, read back in one go */
    CHECK(write(c, "one", 3) == 3 && write(c, "two", 3) == 3 && write(c, "three", 5) == 5, "three sends");
    usleep(50 * 1000);
    char buf[256] = {0};
    ssize_t n = read(s, buf, sizeof buf);
    printf("  three send()s arrived as %zd bytes in one read(): '%s'\n", n, buf);
    CHECK(n == 11 && strcmp(buf, "onetwothree") == 0, "boundaries are gone: '%s'", buf);

    /* framing restores them */
    send_msg(c, "hello");
    send_msg(c, "framed world");
    char m[64];
    CHECK(recv_msg(s, m, sizeof m) == 5 && strcmp(m, "hello") == 0, "framed message 1");
    CHECK(recv_msg(s, m, sizeof m) == 12 && strcmp(m, "framed world") == 0, "framed message 2");

    /* half-close: the client says "no more data", but can still receive the reply */
    shutdown(c, SHUT_WR);
    CHECK(read(s, buf, sizeof buf) == 0, "server reads EOF after the client's FIN");
    CHECK(write(s, "bye", 3) == 3, "server can still send");
    memset(buf, 0, sizeof buf);
    CHECK(read(c, buf, sizeof buf) == 3 && strcmp(buf, "bye") == 0, "client still receives after SHUT_WR");

    /* TCP_INFO: the kernel's view of the connection */
    struct tcp_info ti;
    socklen_t tl = sizeof ti;
    CHECK(getsockopt(s, IPPROTO_TCP, TCP_INFO, &ti, &tl) == 0, "TCP_INFO");
    printf("  TCP_INFO: state %u, rtt %u µs, cwnd %u segments, mss %u bytes\n", ti.tcpi_state, ti.tcpi_rtt, ti.tcpi_snd_cwnd, ti.tcpi_snd_mss);
    CHECK(ti.tcpi_snd_cwnd >= 1 && ti.tcpi_snd_mss > 0, "a congestion window and an MSS exist");
    close(c);
    close(s);

    /* nobody listening: the kernel answers SYN with RST */
    int lport;
    int tmp = tcp_listener(&lport);
    close(tmp);                                           /* the port is now closed */
    errno = 0;
    CHECK(tcp_connect(lport) == -1 && errno == ECONNREFUSED, "connect to a closed port → ECONNREFUSED");

    /* buffer sizes: Linux doubles the requested value to account for its own bookkeeping */
    int sock = socket(AF_INET, SOCK_STREAM, 0), want = 64 * 1024, got = 0;
    socklen_t gl = sizeof got;
    setsockopt(sock, SOL_SOCKET, SO_SNDBUF, &want, sizeof want);
    getsockopt(sock, SOL_SOCKET, SO_SNDBUF, &got, &gl);
    CHECK_EQ_INT(got, 2 * want);
    close(sock);

    /* UDP: each send is one datagram; boundaries are preserved; a too-small buffer truncates */
    int u1 = socket(AF_INET, SOCK_DGRAM, 0), u2 = socket(AF_INET, SOCK_DGRAM, 0);
    struct sockaddr_in a = loopback(0);
    bind(u2, (struct sockaddr *)&a, sizeof a);
    socklen_t al = sizeof a;
    getsockname(u2, (struct sockaddr *)&a, &al);
    sendto(u1, "first", 5, 0, (struct sockaddr *)&a, sizeof a);
    sendto(u1, "second datagram", 15, 0, (struct sockaddr *)&a, sizeof a);
    memset(buf, 0, sizeof buf);
    CHECK(recv(u2, buf, sizeof buf, 0) == 5 && strcmp(buf, "first") == 0, "datagram 1 intact");
    memset(buf, 0, sizeof buf);
    n = recv(u2, buf, 6, MSG_TRUNC);                      /* MSG_TRUNC: return the real length even if truncated */
    CHECK(n == 15 && memcmp(buf, "second", 6) == 0, "a 15-byte datagram into a 6-byte buffer: truncated (n=%zd)", n);
    close(u1);
    close(u2);
    close(ls);
    return check_done();
}
