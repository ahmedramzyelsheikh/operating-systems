/*
 * sandbox — run a command confined by Landlock (file access) and seccomp (no network sockets), without root.
 *
 *   sandbox [-r PATH]... [-w PATH]... [-n] [--] cmd [args...]
 *     -r PATH   allow reading and executing beneath PATH
 *     -w PATH   allow reading and writing beneath PATH
 *     -n        no network: socket() fails with EACCES
 *   e.g. sandbox -r /usr -r /etc -w /tmp -n -- /bin/sh
 * Exit status 3 means Landlock isn't available on this kernel.
 */
#define _GNU_SOURCE
#include <stdio.h>
#include <string.h>
#include "sandbox.h"

int main(int argc, char **argv)
{
    const char *ro[32], *rw[32];
    int nro = 0, nrw = 0, nonet = 0, opt;
    while ((opt = getopt(argc, argv, "+r:w:n")) != -1) {
        if (opt == 'r' && nro < 32) ro[nro++] = optarg;
        else if (opt == 'w' && nrw < 32) rw[nrw++] = optarg;
        else if (opt == 'n') nonet = 1;
        else { fprintf(stderr, "usage: %s [-r path]... [-w path]... [-n] cmd [args]\n", argv[0]); return 2; }
    }
    if (optind >= argc) { fprintf(stderr, "sandbox: no command\n"); return 2; }

    if (nro || nrw) {
        int abi = sb_landlock_abi();
        if (abi <= 0) { fprintf(stderr, "sandbox: Landlock unavailable: %s\n", strerror(-abi)); return 3; }
        int rs = sb_landlock_begin();
        for (int i = 0; i < nro; i++)
            if (sb_landlock_allow(rs, ro[i], SB_FS_READ)) fprintf(stderr, "sandbox: %s: %s\n", ro[i], strerror(errno));
        for (int i = 0; i < nrw; i++)
            if (sb_landlock_allow(rs, rw[i], SB_FS_READ | SB_FS_WRITE)) fprintf(stderr, "sandbox: %s: %s\n", rw[i], strerror(errno));
        if (sb_landlock_enforce(rs)) { perror("landlock_restrict_self"); return 1; }
    }
    if (nonet) {
        struct sb_rule r[] = {{SYS_socket, SECCOMP_RET_ERRNO | EACCES}};
        if (sb_seccomp(r, 1)) { perror("seccomp"); return 1; }
    }
    execvp(argv[optind], argv + optind);
    perror(argv[optind]);
    return 127;
}
