/* sandbox.h — process self-sandboxing on Linux:
 *   seccomp-bpf: a classic-BPF program the kernel runs on every system call (number, architecture, arguments),
 *                returning ALLOW, ERRNO(e), TRAP, or KILL;
 *   Landlock:    unprivileged file-system access control: a ruleset of allowed paths and rights, enforced on the
 *                calling thread and all its future children; it can only ever be tightened.
 * Both require no_new_privs (so a sandboxed process can't regain privileges through a setuid binary). */
#ifndef SANDBOX_H
#define SANDBOX_H

#ifndef _GNU_SOURCE
#define _GNU_SOURCE
#endif
#include <errno.h>
#include <fcntl.h>
#include <linux/audit.h>
#include <linux/filter.h>
#include <linux/landlock.h>
#include <linux/seccomp.h>
#include <stddef.h>
#include <stdint.h>
#include <sys/prctl.h>
#include <sys/stat.h>
#include <sys/syscall.h>
#include <unistd.h>

#if defined(__x86_64__)
#define SB_AUDIT_ARCH AUDIT_ARCH_X86_64
#elif defined(__aarch64__)
#define SB_AUDIT_ARCH AUDIT_ARCH_AARCH64
#else
#error "add your architecture's AUDIT_ARCH"
#endif

#define SB_MAX_RULES 16
struct sb_rule { int nr; uint32_t action; }; /* action: SECCOMP_RET_ERRNO | e, SECCOMP_RET_KILL_PROCESS, ... */

/* install a filter: listed system calls get their action, everything else is allowed (a denylist, for teaching;
 * production sandboxes use allowlists). Returns 0 or -1. */
static inline int sb_seccomp(const struct sb_rule *rules, int n)
{
    struct sock_filter prog[4 + 2 * SB_MAX_RULES + 1];
    int k = 0;
    if (n > SB_MAX_RULES) return -1;
    /* 1. wrong architecture (e.g. a 32-bit syscall from a 64-bit process): kill, or numbers would mean other calls */
    prog[k++] = (struct sock_filter)BPF_STMT(BPF_LD | BPF_W | BPF_ABS, offsetof(struct seccomp_data, arch));
    prog[k++] = (struct sock_filter)BPF_JUMP(BPF_JMP | BPF_JEQ | BPF_K, SB_AUDIT_ARCH, 1, 0);
    prog[k++] = (struct sock_filter)BPF_STMT(BPF_RET | BPF_K, SECCOMP_RET_KILL_PROCESS);
    /* 2. load the system call number, compare with each rule */
    prog[k++] = (struct sock_filter)BPF_STMT(BPF_LD | BPF_W | BPF_ABS, offsetof(struct seccomp_data, nr));
    for (int i = 0; i < n; i++) {
        prog[k++] = (struct sock_filter)BPF_JUMP(BPF_JMP | BPF_JEQ | BPF_K, (uint32_t)rules[i].nr, 0, 1);
        prog[k++] = (struct sock_filter)BPF_STMT(BPF_RET | BPF_K, rules[i].action);
    }
    prog[k++] = (struct sock_filter)BPF_STMT(BPF_RET | BPF_K, SECCOMP_RET_ALLOW);
    struct sock_fprog fprog = {.len = (unsigned short)k, .filter = prog};
    if (prctl(PR_SET_NO_NEW_PRIVS, 1, 0, 0, 0)) return -1;
    return (int)syscall(SYS_seccomp, SECCOMP_SET_MODE_FILTER, 0, &fprog);
}

/* ---- Landlock (system call numbers are the same on every architecture) ---- */
#ifndef __NR_landlock_create_ruleset
#define __NR_landlock_create_ruleset 444
#define __NR_landlock_add_rule 445
#define __NR_landlock_restrict_self 446
#endif

/* the ABI-1 file-system rights (Linux 5.13); later ABIs add REFER (2), TRUNCATE (3), IOCTL_DEV (5) */
#define SB_FS_READ (LANDLOCK_ACCESS_FS_EXECUTE | LANDLOCK_ACCESS_FS_READ_FILE | LANDLOCK_ACCESS_FS_READ_DIR)
#define SB_FS_WRITE                                                                                              \
    (LANDLOCK_ACCESS_FS_WRITE_FILE | LANDLOCK_ACCESS_FS_REMOVE_DIR | LANDLOCK_ACCESS_FS_REMOVE_FILE |            \
     LANDLOCK_ACCESS_FS_MAKE_CHAR | LANDLOCK_ACCESS_FS_MAKE_DIR | LANDLOCK_ACCESS_FS_MAKE_REG |                  \
     LANDLOCK_ACCESS_FS_MAKE_SOCK | LANDLOCK_ACCESS_FS_MAKE_FIFO | LANDLOCK_ACCESS_FS_MAKE_BLOCK |               \
     LANDLOCK_ACCESS_FS_MAKE_SYM)

/* the Landlock ABI version, or -errno (ENOSYS: kernel too old; EOPNOTSUPP: Landlock not enabled at boot) */
static inline int sb_landlock_abi(void)
{
    long v = syscall(__NR_landlock_create_ruleset, NULL, 0, LANDLOCK_CREATE_RULESET_VERSION);
    return v < 0 ? -errno : (int)v;
}

static inline int sb_landlock_begin(void)
{
    struct landlock_ruleset_attr attr = {.handled_access_fs = SB_FS_READ | SB_FS_WRITE};
    return (int)syscall(__NR_landlock_create_ruleset, &attr, sizeof attr, 0);
}

/* allow `rights` beneath `path` (a directory) or on it (a file) */
static inline int sb_landlock_allow(int ruleset, const char *path, uint64_t rights)
{
    int fd = open(path, O_PATH | O_CLOEXEC);
    if (fd < 0) return -1;
    struct stat st;
    if (fstat(fd, &st) == 0 && !S_ISDIR(st.st_mode)) rights &= LANDLOCK_ACCESS_FS_EXECUTE | LANDLOCK_ACCESS_FS_READ_FILE | LANDLOCK_ACCESS_FS_WRITE_FILE;
    struct landlock_path_beneath_attr pb = {.allowed_access = rights, .parent_fd = fd};
    int rc = (int)syscall(__NR_landlock_add_rule, ruleset, LANDLOCK_RULE_PATH_BENEATH, &pb, 0);
    close(fd);
    return rc;
}

static inline int sb_landlock_enforce(int ruleset)
{
    if (prctl(PR_SET_NO_NEW_PRIVS, 1, 0, 0, 0)) return -1;
    int rc = (int)syscall(__NR_landlock_restrict_self, ruleset, 0);
    close(ruleset);
    return rc;
}

#endif
