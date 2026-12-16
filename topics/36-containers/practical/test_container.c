/*
 * test_container — a container is an ordinary process with a different view and a budget.
 *   Namespaces: the child is PID 1 in its PID namespace, has its own hostname (UTS), sees only a loopback interface
 *   (network), is root inside its user namespace while unprivileged outside, and after pivot_root sees only the files
 *   we gave it: /usr (read-only) but not the host's /etc, and a /proc listing just itself.
 *   cgroups (as root): pids.max stops a fork bomb, memory.max OOM-kills inside the group only, cpu.max throttles.
 */
#define _GNU_SOURCE
#include <net/if.h>
#include <sys/mman.h>
#include <sys/resource.h>
#include <sys/statvfs.h>
#include <time.h>
#include "check.h"
#include "container.h"

struct report {
    pid_t pid_inside;
    uid_t uid_inside;
    char hostname[65];
    int hostname_set, nifs;
    char ifname[IF_NAMESIZE];
    int rootfs_ok, rootfs_errno, nprocs, etc_visible, usr_ro, true_status;
};

struct ctx { int sync[2], rep[2]; const char *root; };

static int child(void *arg)
{
    struct ctx *c = arg;
    char ch;
    close(c->sync[1]);
    if (read(c->sync[0], &ch, 1) != 1) return 1; /* wait for the parent to write our uid/gid maps */
    struct report r;
    memset(&r, 0, sizeof r);
    r.pid_inside = getpid();
    r.uid_inside = getuid();
    r.hostname_set = sethostname("box", 3) == 0;
    gethostname(r.hostname, sizeof r.hostname - 1);
    struct if_nameindex *ifs = if_nameindex();
    if (ifs) {
        for (struct if_nameindex *i = ifs; i->if_index; i++) r.nifs++;
        if (r.nifs) snprintf(r.ifname, sizeof r.ifname, "%s", ifs[0].if_name);
        if_freenameindex(ifs);
    }
    if (enter_rootfs(c->root) == 0) {
        r.rootfs_ok = 1;
        r.nprocs = count_pids("/proc");
        r.etc_visible = access("/etc/hostname", F_OK) == 0;
        struct statvfs sv;
        r.usr_ro = statvfs("/usr", &sv) == 0 && (sv.f_flag & ST_RDONLY);
        pid_t p = fork();
        if (p == 0) { execl("/bin/true", "true", (char *)NULL); _exit(127); }
        int st = 0;
        waitpid(p, &st, 0);
        r.true_status = WIFEXITED(st) ? WEXITSTATUS(st) : -1;
    } else {
        r.rootfs_errno = errno;
    }
    return write(c->rep[1], &r, sizeof r) == sizeof r ? 0 : 1;
}

static void namespaces(void)
{
    int unpriv = geteuid() != 0;
    int flags = CLONE_NEWPID | CLONE_NEWUTS | CLONE_NEWNS | CLONE_NEWNET | CLONE_NEWIPC | (unpriv ? CLONE_NEWUSER : 0);
    char root[] = "/tmp/oslab-root-XXXXXX";
    if (make_rootfs(root)) { CHECK(0, "make_rootfs: %s", strerror(errno)); return; }
    struct ctx c = {.root = root};
    if (pipe(c.sync) || pipe(c.rep)) { CHECK(0, "pipe"); return; }
    size_t stack_size = 1 << 20;
    char *stack = mmap(NULL, stack_size, PROT_READ | PROT_WRITE, MAP_PRIVATE | MAP_ANONYMOUS | MAP_STACK, -1, 0);
    pid_t pid = clone(child, stack + stack_size, flags | SIGCHLD, &c);
    if (pid < 0) {
        remove_rootfs(root);
        if (unpriv) SKIP("can't create namespaces unprivileged (%s): user namespaces disabled here", strerror(errno));
        CHECK(0, "clone with new namespaces: %s", strerror(errno));
        return;
    }
    char map[64] = "";
    if (unpriv) {
        CHECK(map_root_to(pid, getuid(), getgid()) == 0, "uid/gid maps written: %s", strerror(errno));
        char path[64];
        snprintf(path, sizeof path, "/proc/%d/uid_map", pid);
        FILE *f = fopen(path, "r");
        if (f) {
            unsigned a, b, n2;
            if (fscanf(f, "%u %u %u", &a, &b, &n2) == 3) snprintf(map, sizeof map, "%u %u %u", a, b, n2);
            fclose(f);
        }
    }
    close(c.sync[0]);
    if (write(c.sync[1], "x", 1) != 1) CHECK(0, "sync write");
    close(c.rep[1]);
    struct report r;
    ssize_t n = read(c.rep[0], &r, sizeof r);
    waitpid(pid, NULL, 0);
    remove_rootfs(root);
    if (n != sizeof r) { CHECK(0, "the child reported back"); return; }

    if (unpriv && !r.hostname_set && !r.rootfs_ok)
        SKIP("the user namespace has no capabilities (e.g. AppArmor's restrict_unprivileged_userns); rerun as root");

    char host[65] = "";
    gethostname(host, sizeof host - 1);
    printf("  child: pid %d inside / %d outside, uid %u inside%s%s, hostname \"%s\" (host: \"%s\"), interfaces: %d (%s)\n",
           r.pid_inside, pid, r.uid_inside, unpriv ? ", uid_map: " : "", unpriv ? map : "", r.hostname,
           host, r.nifs, r.ifname);
    CHECK_EQ_INT(r.pid_inside, 1);
    CHECK(pid > 1, "the parent sees an ordinary pid (%d)", pid);
    CHECK(strcmp(r.hostname, "box") == 0 && strcmp(host, "box") != 0, "the hostname changed inside only");
    CHECK_EQ_INT(r.uid_inside, 0);
    if (unpriv)
    {
        unsigned in = 1, out = 0, count = 0;
        CHECK(sscanf(map, "%u %u %u", &in, &out, &count) == 3 && in == 0 && out == getuid() && count == 1,
              "root inside maps to our unprivileged uid outside (uid_map \"%s\")", map);
    }
    CHECK(r.nifs == 1 && strcmp(r.ifname, "lo") == 0, "a new network namespace has only lo (%d: %s)", r.nifs, r.ifname);
    CHECK(r.rootfs_ok, "pivot_root into the new root (%s)", strerror(r.rootfs_errno));
    if (r.rootfs_ok) {
        CHECK_EQ_INT(r.nprocs, 1); /* /proc shows our PID namespace: just PID 1 */
        CHECK(!r.etc_visible, "the host's /etc is invisible after pivot_root");
        CHECK_EQ_INT(r.true_status, 0); /* binaries and libraries from the bind-mounted /usr work */
        printf("  rootfs: /proc lists %d process, host /etc %s, /usr %s\n", r.nprocs,
               r.etc_visible ? "visible" : "invisible", r.usr_ro ? "read-only" : "read-write");
    }
}

static double now(void)
{
    struct timespec ts;
    clock_gettime(CLOCK_MONOTONIC, &ts);
    return ts.tv_sec + ts.tv_nsec / 1e9;
}

/* fork a child that waits on a gate, put it in cgroup cg, open the gate; the child runs fn */
static pid_t start_in_cgroup(const char *cg, void (*fn)(int), int out_fd)
{
    int gate[2];
    if (pipe(gate)) return -1;
    pid_t pid = fork();
    if (pid == 0) {
        char ch;
        close(gate[1]);
        if (read(gate[0], &ch, 1) != 1) _exit(1);
        fn(out_fd);
        _exit(0);
    }
    close(gate[0]);
    if (cgroup_add(cg, pid)) CHECK(0, "move the child into %s: %s", cg, strerror(errno));
    if (write(gate[1], "x", 1) != 1) CHECK(0, "gate");
    close(gate[1]);
    return pid;
}

static void fork_many(int out)
{
    int hold[2], ok = 0;
    if (pipe(hold)) _exit(1);
    for (int i = 0; i < 20; i++) {
        pid_t p = fork();
        if (p == 0) { char ch; close(hold[1]); ssize_t r = read(hold[0], &ch, 1); (void)r; _exit(0); }
        if (p > 0) ok++;
    }
    close(hold[1]); /* release the children */
    while (wait(NULL) > 0) {}
    if (write(out, &ok, sizeof ok) != sizeof ok) _exit(1);
}

static void eat_memory(int out)
{
    (void)out;
    size_t len = 256u << 20;
    volatile char *p = malloc(len); /* volatile: otherwise the compiler may delete the unused allocation */
    for (size_t i = 0; p && i < len; i += 4096) p[i] = 1; /* touch every page: the cgroup charges it */
}

static void spin_one_second(int out)
{
    (void)out;
    double t0 = now();
    volatile unsigned long x = 0;
    while (now() - t0 < 1.0) x++;
}

static void cgroups(void)
{
    if (geteuid() != 0) { printf("  (cgroup checks need root: skipped; test.sh reruns as root where possible)\n"); return; }
    char cg[PATH_MAX];

    if (cgroup_usable("pids") && cgroup_create(cg, sizeof cg, "oslab-pids") == 0) {
        cgroup_set(cg, "pids.max", "5");
        int res[2];
        if (pipe(res)) return;
        pid_t pid = start_in_cgroup(cg, fork_many, res[1]);
        int ok = -1;
        if (read(res[0], &ok, sizeof ok) != sizeof ok) ok = -1;
        waitpid(pid, NULL, 0);
        long events = read_key(strcat(strcpy((char[PATH_MAX + 16]){0}, cg), "/pids.events"), "max");
        printf("  pids.max=5: %d of 20 forks succeeded; pids.events max=%ld\n", ok, events);
        CHECK_EQ_INT(ok, 4); /* 5 tasks: the child itself + 4 */
        CHECK(events >= 1, "pids.events counts the refused forks (%ld)", events);
        close(res[0]);
        close(res[1]);
        rmdir(cg);
    } else printf("  (pids controller not available: skipped)\n");

    if (cgroup_usable("memory") && cgroup_create(cg, sizeof cg, "oslab-mem") == 0) {
        cgroup_set(cg, "memory.max", "32M");
        cgroup_set(cg, "memory.swap.max", "0"); /* may not exist without swap accounting */
        pid_t pid = start_in_cgroup(cg, eat_memory, -1);
        int st = 0;
        waitpid(pid, &st, 0);
        char ev[PATH_MAX + 16];
        snprintf(ev, sizeof ev, "%s/memory.events", cg);
        long kills = read_key(ev, "oom_kill");
        printf("  memory.max=32M: a child touching 256 MiB was %s; memory.events oom_kill=%ld\n",
               WIFSIGNALED(st) ? strsignal(WTERMSIG(st)) : "not killed", kills);
        CHECK(WIFSIGNALED(st) && WTERMSIG(st) == SIGKILL, "the group's OOM killer killed it (status 0x%x)", st);
        CHECK(kills >= 1, "memory.events records the OOM kill (%ld)", kills);
        rmdir(cg);
    } else printf("  (memory controller not available: skipped)\n");

    if (cgroup_usable("cpu") && cgroup_create(cg, sizeof cg, "oslab-cpu") == 0) {
        cgroup_set(cg, "cpu.max", "20000 100000"); /* 20 ms of CPU per 100 ms period = 20% of one CPU */
        pid_t pid = start_in_cgroup(cg, spin_one_second, -1);
        struct rusage ru;
        int st;
        wait4(pid, &st, 0, &ru);
        double cpu = ru.ru_utime.tv_sec + ru.ru_utime.tv_usec / 1e6 + ru.ru_stime.tv_sec + ru.ru_stime.tv_usec / 1e6;
        char stat[PATH_MAX + 16];
        snprintf(stat, sizeof stat, "%s/cpu.stat", cg);
        long throttled = read_key(stat, "nr_throttled");
        printf("  cpu.max=20%%: spinning for 1 s of wall time used %.2f s of CPU; throttled %ld times\n", cpu, throttled);
        CHECK(cpu > 0.10 && cpu < 0.40, "CPU time ≈ 20%% of the wall time (%.2f s)", cpu);
        CHECK(throttled >= 3, "cpu.stat counts the throttled periods (%ld)", throttled);
        rmdir(cg);
    } else printf("  (cpu controller not available: skipped)\n");
}

int main(void)
{
    namespaces();
    cgroups();
    return check_done();
}
