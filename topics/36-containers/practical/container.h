/* container.h — the building blocks of a container runtime, with no runtime:
 *   namespaces (clone flags) for what a process can SEE, a root file system switched with pivot_root,
 *   and cgroup v2 files for how much it can USE. */
#ifndef CONTAINER_H
#define CONTAINER_H

#ifndef _GNU_SOURCE
#define _GNU_SOURCE
#endif
#include <dirent.h>
#include <errno.h>
#include <fcntl.h>
#include <limits.h>
#include <sched.h>
#include <signal.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include <sys/mount.h>
#include <sys/stat.h>
#include <sys/syscall.h>
#include <sys/types.h>
#include <sys/wait.h>
#include <unistd.h>

static inline int write_file(const char *path, const char *text)
{
    int fd = open(path, O_WRONLY | O_CLOEXEC);
    if (fd < 0) return -1;
    ssize_t n = write(fd, text, strlen(text));
    int saved = errno;
    close(fd);
    errno = saved;
    return n == (ssize_t)strlen(text) ? 0 : -1;
}

static inline long read_file_long(const char *path)
{
    FILE *f = fopen(path, "r");
    long v = -1;
    if (f) { if (fscanf(f, "%ld", &v) != 1) v = -1; fclose(f); }
    return v;
}

/* "key value" lines, as in memory.events or pids.events */
static inline long read_key(const char *path, const char *key)
{
    FILE *f = fopen(path, "r");
    char line[256];
    size_t k = strlen(key);
    long v = -1;
    while (f && fgets(line, sizeof line, f))
        if (strncmp(line, key, k) == 0 && line[k] == ' ') { v = atol(line + k + 1); break; }
    if (f) fclose(f);
    return v;
}

/* map root inside a new user namespace to our unprivileged uid/gid outside (done by the parent, for the child) */
static inline int map_root_to(pid_t pid, uid_t uid, gid_t gid)
{
    char path[64], map[64];
    snprintf(path, sizeof path, "/proc/%d/setgroups", pid);
    write_file(path, "deny"); /* required before an unprivileged gid_map write */
    snprintf(path, sizeof path, "/proc/%d/uid_map", pid);
    snprintf(map, sizeof map, "0 %u 1", uid);
    if (write_file(path, map)) return -1;
    snprintf(path, sizeof path, "/proc/%d/gid_map", pid);
    snprintf(map, sizeof map, "0 %u 1", gid);
    return write_file(path, map);
}

/* an empty root directory with the merged-/usr symlinks; /usr itself is bind-mounted read-only by enter_rootfs */
static inline int make_rootfs(char *tmpl /* "/tmp/xxx-XXXXXX" */)
{
    if (!mkdtemp(tmpl)) return -1;
    const char *dirs[] = {"usr", "proc", "tmp", "oldroot"};
    const char *links[][2] = {{"usr/bin", "bin"}, {"usr/sbin", "sbin"}, {"usr/lib", "lib"}, {"usr/lib64", "lib64"}};
    char p[PATH_MAX + 32];
    for (size_t i = 0; i < sizeof dirs / sizeof *dirs; i++) {
        snprintf(p, sizeof p, "%s/%s", tmpl, dirs[i]);
        if (mkdir(p, 0755)) return -1;
    }
    for (size_t i = 0; i < sizeof links / sizeof *links; i++) {
        snprintf(p, sizeof p, "%s/%s", tmpl, links[i][1]);
        if (symlink(links[i][0], p)) return -1;
    }
    return 0;
}

static inline void remove_rootfs(const char *root)
{
    const char *names[] = {"bin", "sbin", "lib", "lib64", "usr", "proc", "tmp", "oldroot"};
    char p[PATH_MAX + 32];
    for (size_t i = 0; i < sizeof names / sizeof *names; i++) {
        snprintf(p, sizeof p, "%s/%s", root, names[i]);
        if (unlink(p)) rmdir(p);
    }
    rmdir(root);
}

/* inside new mount + pid namespaces: make mounts private, bind /usr read-only into root, pivot_root into it, drop the
 * old root, and mount a /proc that shows only this PID namespace. Returns 0 or -1 (errno set). */
static inline int enter_rootfs(const char *root)
{
    char p[PATH_MAX + 32];
    if (mount(NULL, "/", NULL, MS_REC | MS_PRIVATE, NULL)) return -1; /* don't propagate anything to the host */
    if (mount(root, root, NULL, MS_BIND, NULL)) return -1;            /* pivot_root needs a mount point */
    snprintf(p, sizeof p, "%s/usr", root);
    if (mount("/usr", p, NULL, MS_BIND | MS_REC, NULL)) return -1;
    mount(NULL, p, NULL, MS_REMOUNT | MS_BIND | MS_RDONLY, NULL);       /* best effort: read-only /usr */
    if (chdir(root)) return -1;
    if (syscall(SYS_pivot_root, ".", "oldroot")) return -1;
    if (chdir("/")) return -1;
    if (umount2("/oldroot", MNT_DETACH)) return -1;                    /* the host's tree is now unreachable */
    rmdir("/oldroot");
    if (mount("proc", "/proc", "proc", MS_NOSUID | MS_NOEXEC | MS_NODEV, NULL)) return -1;
    mount("tmpfs", "/tmp", "tmpfs", MS_NOSUID | MS_NODEV, "size=16m");
    return 0;
}

static inline int count_pids(const char *proc)
{
    DIR *d = opendir(proc);
    int n = 0;
    struct dirent *e;
    while (d && (e = readdir(d)))
        if (e->d_name[0] >= '1' && e->d_name[0] <= '9') n++;
    if (d) closedir(d);
    return n;
}

/* ---- cgroup v2 ---- */
#define CGROOT "/sys/fs/cgroup"

/* is `ctrl` (cpu, memory, pids) enabled for children of the cgroup root, and can we create cgroups? */
static inline int cgroup_usable(const char *ctrl)
{
    char buf[256] = "";
    FILE *f = fopen(CGROOT "/cgroup.subtree_control", "r");
    if (!f) return 0;
    if (!fgets(buf, sizeof buf, f)) buf[0] = 0;
    fclose(f);
    char *hit = strstr(buf, ctrl);
    size_t n = strlen(ctrl);
    return hit && (hit[n] == ' ' || hit[n] == '\n' || hit[n] == 0) && access(CGROOT, W_OK) == 0;
}

static inline int cgroup_create(char *path, size_t len, const char *name)
{
    snprintf(path, len, CGROOT "/%s-%d", name, getpid());
    return mkdir(path, 0755) && errno != EEXIST ? -1 : 0;
}

static inline int cgroup_set(const char *cg, const char *file, const char *value)
{
    char p[PATH_MAX];
    snprintf(p, sizeof p, "%s/%s", cg, file);
    return write_file(p, value);
}

static inline int cgroup_add(const char *cg, pid_t pid)
{
    char v[32];
    snprintf(v, sizeof v, "%d", pid);
    return cgroup_set(cg, "cgroup.procs", v);
}

#endif
