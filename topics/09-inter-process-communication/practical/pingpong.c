/* pingpong — round-trip latency between two processes over a pipe pair and over a UNIX socketpair */
#define _GNU_SOURCE
#include <stdio.h>
#include <sys/socket.h>
#include <sys/wait.h>
#include <time.h>
#include <unistd.h>

#define N 100000

static double now(void) { struct timespec t; clock_gettime(CLOCK_MONOTONIC, &t); return t.tv_sec * 1e9 + t.tv_nsec; }

static double bounce(int to_child[2], int to_parent[2], int sock)
{
    char c = 'x';
    pid_t pid = fork();
    if (pid == 0) {
        int in = sock ? to_child[1] : to_child[0], out = sock ? to_child[1] : to_parent[1];
        for (int i = 0; i < N; i++) if (read(in, &c, 1) != 1 || write(out, &c, 1) != 1) _exit(1);
        _exit(0);
    }
    int in = sock ? to_child[0] : to_parent[0], out = sock ? to_child[0] : to_child[1];
    double t0 = now();
    for (int i = 0; i < N; i++) if (write(out, &c, 1) != 1 || read(in, &c, 1) != 1) return -1;
    double t1 = now();
    waitpid(pid, NULL, 0);
    return (t1 - t0) / N;
}

int main(void)
{
    int a[2], b[2], s[2];
    if (pipe(a) || pipe(b) || socketpair(AF_UNIX, SOCK_STREAM, 0, s)) return 1;
    printf("pipe pair round trip:        %7.0f ns\n", bounce(a, b, 0));
    printf("UNIX socketpair round trip:  %7.0f ns\n", bounce(s, NULL, 1));
    printf("(each round trip = 2 writes, 2 reads and 2 wake-ups/context switches)\n");
    return 0;
}
