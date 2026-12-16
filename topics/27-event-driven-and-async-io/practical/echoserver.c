#define _GNU_SOURCE
/* echoserver — `bin/echoserver 9000`, then connect many clients: `nc 127.0.0.1 9000` */
#include <stdio.h>
#include <stdlib.h>
#include "echo.h"

int main(int argc, char **argv)
{
    int port = 0, s = listen_tcp(argc > 1 ? atoi(argv[1]) : 9000, &port);
    if (s < 0) { perror("listen"); return 1; }
    printf("echo server on 127.0.0.1:%d, one thread, epoll\n", port);
    atomic_int stop = 0;
    struct echo_stats st = {0};
    echo_loop(s, &stop, &st);
    return 0;
}
