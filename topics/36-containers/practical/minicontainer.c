/*
 * minicontainer — run a command in a container built from scratch:
 *   new PID, UTS, mount, network, IPC (and, when not root, user) namespaces; a root file system with only a
 *   read-only /usr, a private /proc and /tmp; and, as root, cgroup v2 limits.
 *
 *   minicontainer [-n hostname] [-m MiB] [-p max_pids] [-c cpu_percent] [cmd [args...]]     (default: /bin/sh)
 *   e.g.  minicontainer -- /bin/sh -c 'hostname; id; ps -e; ls /'
 */
#define _GNU_SOURCE
#include <sys/mman.h>
#include "container.h"

struct opts { const char *host; char **argv; int sync[2]; const char *root; };

static int child(void *arg)
{
    struct opts *o = arg;
    char ch;
    close(o->sync[1]);
    if (read(o->sync[0], &ch, 1) != 1) return 1;
    if (sethostname(o->host, strlen(o->host))) perror("sethostname");
    if (enter_rootfs(o->root)) { perror("enter_rootfs"); return 1; }
    char *env[] = {"PATH=/usr/sbin:/usr/bin:/sbin:/bin", "HOME=/", "TERM=xterm", "PS1=[box] # ", NULL};
    execve(o->argv[0], o->argv, env);
    perror(o->argv[0]);
    return 127;
}

int main(int argc, char **argv)
{
    struct opts o = {.host = "box"};
    long mem_mib = 0, pids = 0, cpu_pct = 0;
    int opt;
    while ((opt = getopt(argc, argv, "+n:m:p:c:")) != -1) {
        if (opt == 'n') o.host = optarg;
        else if (opt == 'm') mem_mib = atol(optarg);
        else if (opt == 'p') pids = atol(optarg);
        else if (opt == 'c') cpu_pct = atol(optarg);
        else { fprintf(stderr, "usage: %s [-n host] [-m MiB] [-p pids] [-c cpu%%] [cmd args...]\n", argv[0]); return 2; }
    }
    static char *sh[] = {"/bin/sh", NULL};
    o.argv = optind < argc ? argv + optind : sh;

    int unpriv = geteuid() != 0;
    char root[] = "/tmp/minicontainer-XXXXXX";
    if (make_rootfs(root)) { perror("make_rootfs"); return 1; }
    o.root = root;
    if (pipe(o.sync)) return 1;

    int flags = CLONE_NEWPID | CLONE_NEWUTS | CLONE_NEWNS | CLONE_NEWNET | CLONE_NEWIPC | (unpriv ? CLONE_NEWUSER : 0);
    size_t ss = 1 << 20;
    char *stack = mmap(NULL, ss, PROT_READ | PROT_WRITE, MAP_PRIVATE | MAP_ANONYMOUS | MAP_STACK, -1, 0);
    pid_t pid = clone(child, stack + ss, flags | SIGCHLD, &o);
    if (pid < 0) { perror("clone"); remove_rootfs(root); return 1; }
    if (unpriv && map_root_to(pid, getuid(), getgid())) perror("uid_map");

    char cg[PATH_MAX] = "";
    if ((mem_mib || pids || cpu_pct) && unpriv) fprintf(stderr, "minicontainer: cgroup limits need root: ignored\n");
    if ((mem_mib || pids || cpu_pct) && !unpriv && cgroup_create(cg, sizeof cg, "minicontainer") == 0) {
        char v[64];
        if (mem_mib) { snprintf(v, sizeof v, "%ldM", mem_mib); cgroup_set(cg, "memory.max", v); }
        if (pids) { snprintf(v, sizeof v, "%ld", pids); cgroup_set(cg, "pids.max", v); }
        if (cpu_pct) { snprintf(v, sizeof v, "%ld 100000", cpu_pct * 1000); cgroup_set(cg, "cpu.max", v); }
        if (cgroup_add(cg, pid)) perror("cgroup.procs");
        fprintf(stderr, "minicontainer: cgroup %s\n", cg);
    }
    close(o.sync[0]);
    if (write(o.sync[1], "x", 1) != 1) return 1; /* go */
    int st = 0;
    waitpid(pid, &st, 0);
    if (cg[0]) rmdir(cg);
    remove_rootfs(root);
    if (WIFSIGNALED(st)) { fprintf(stderr, "minicontainer: killed by %s\n", strsignal(WTERMSIG(st))); return 128 + WTERMSIG(st); }
    return WEXITSTATUS(st);
}
