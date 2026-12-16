/*
 * test_security — the kernel's protection mechanisms, each observed in a child process:
 *   seccomp strict mode and seccomp-bpf (ERRNO, KILL, TRAP actions; filters survive execve; no_new_privs is required),
 *   Landlock (an unprivileged process confines its own file access), capabilities (an ordinary user can't chown to
 *   root), NX (a writable page can't be executed until mprotect makes it executable), and ASLR (two runs, two layouts).
 */
#define _GNU_SOURCE
#include <signal.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include <sys/mman.h>
#include <sys/utsname.h>
#include <sys/wait.h>
#include "check.h"
#include "sandbox.h"

static int run_child(int (*fn)(void *), void *arg)
{
    fflush(stdout);
    pid_t pid = fork();
    if (pid == 0) _exit(fn(arg));
    int st = 0;
    waitpid(pid, &st, 0);
    return st;
}

static int strict_mode(void *arg)
{
    (void)arg;
    prctl(PR_SET_SECCOMP, SECCOMP_MODE_STRICT);
    static const char msg[] = "  (strict mode: write still works)\n";
    if (write(1, msg, sizeof msg - 1) < 0) syscall(SYS_exit, 2);
    syscall(SYS_getpid); /* anything but read, write, exit, sigreturn: SIGKILL */
    syscall(SYS_exit, 0);
    return 0;
}

static char tmpdir[] = "/tmp/oslab-sec-XXXXXX";

static int deny_mkdir(void *arg)
{
    (void)arg;
    struct sb_rule r[] = {
#ifdef SYS_mkdir
        {SYS_mkdir, SECCOMP_RET_ERRNO | EPERM},
#endif
        {SYS_mkdirat, SECCOMP_RET_ERRNO | EPERM}};
    if (sb_seccomp(r, sizeof r / sizeof *r)) return 10;
    char p[64];
    snprintf(p, sizeof p, "%s/blocked", tmpdir);
    if (mkdir(p, 0755) == 0) return 11;
    if (errno != EPERM) return 12;
    if (getpid() <= 0) return 13; /* other system calls unaffected */
    return 0;
}

static int kill_uname(void *arg)
{
    (void)arg;
    struct sb_rule r[] = {{SYS_uname, SECCOMP_RET_KILL_PROCESS}};
    if (sb_seccomp(r, 1)) return 10;
    struct utsname u;
    uname(&u);
    return 0; /* not reached */
}

static volatile sig_atomic_t trapped_nr = -1;
static void on_sigsys(int sig, siginfo_t *si, void *ctx)
{
    (void)sig;
    (void)ctx;
    trapped_nr = si->si_syscall; /* a user-space handler could now emulate the call (gVisor's systrap idea) */
}

static int trap_uname(void *arg)
{
    (void)arg;
    struct sigaction sa = {0};
    sa.sa_sigaction = on_sigsys;
    sa.sa_flags = SA_SIGINFO;
    sigaction(SIGSYS, &sa, NULL);
    struct sb_rule r[] = {{SYS_uname, SECCOMP_RET_TRAP}};
    if (sb_seccomp(r, 1)) return 10;
    struct utsname u;
    uname(&u);
    return trapped_nr == SYS_uname ? 0 : 11;
}

static int filter_survives_exec(void *arg)
{
    (void)arg;
    struct sb_rule r[] = {
#ifdef SYS_mkdir
        {SYS_mkdir, SECCOMP_RET_ERRNO | EPERM},
#endif
        {SYS_mkdirat, SECCOMP_RET_ERRNO | EPERM}};
    if (sb_seccomp(r, sizeof r / sizeof *r)) return 10;
    char p[64];
    snprintf(p, sizeof p, "%s/viaexec", tmpdir);
    int devnull = open("/dev/null", O_WRONLY);
    dup2(devnull, 2);
    execlp("mkdir", "mkdir", p, (char *)NULL); /* a fresh program, same filter */
    return 127;
}

static int seccomp_without_nnp(void *arg)
{
    (void)arg;
    struct sock_filter allow = BPF_STMT(BPF_RET | BPF_K, SECCOMP_RET_ALLOW);
    struct sock_fprog prog = {.len = 1, .filter = &allow};
    long rc = syscall(SYS_seccomp, SECCOMP_SET_MODE_FILTER, 0, &prog);
    return rc < 0 && errno == EACCES ? 0 : 1;
}

static int landlock_child(void *arg)
{
    (void)arg;
    int rs = sb_landlock_begin();
    if (rs < 0) return 10;
    if (sb_landlock_allow(rs, "/usr", SB_FS_READ)) return 11;
    if (sb_landlock_allow(rs, tmpdir, SB_FS_READ | SB_FS_WRITE)) return 12;
    if (sb_landlock_enforce(rs)) return 13;
    int fd = open("/etc/passwd", O_RDONLY);
    if (fd >= 0 || errno != EACCES) return 14; /* outside the ruleset: denied */
    char p[64];
    snprintf(p, sizeof p, "%s/allowed.txt", tmpdir);
    fd = open(p, O_CREAT | O_RDWR, 0644); /* inside the writable directory: fine */
    if (fd < 0 || write(fd, "ok", 2) != 2) return 15;
    close(fd);
    fd = open("/usr/bin/true", O_RDONLY); /* read-only area: reading is fine */
    if (fd < 0) return 16;
    close(fd);
    snprintf(p, sizeof p, "%s/../oslab-escape", tmpdir);
    fd = open(p, O_CREAT | O_WRONLY, 0644); /* ".." doesn't escape: rules apply to the resolved location */
    if (fd >= 0 || errno != EACCES) return 17;
    return 0;
}

static int nx_child(void *arg)
{
    int make_exec = *(int *)arg;
    uint32_t *page = mmap(NULL, 4096, PROT_READ | PROT_WRITE, MAP_PRIVATE | MAP_ANONYMOUS, -1, 0);
#if defined(__x86_64__)
    *(uint8_t *)page = 0xC3; /* ret */
#elif defined(__aarch64__)
    page[0] = 0xd65f03c0;    /* ret */
#endif
    __builtin___clear_cache((char *)page, (char *)page + 4);
    if (make_exec && mprotect(page, 4096, PROT_READ | PROT_EXEC)) return 10;
    void (*fn)(void) = (void (*)(void))(uintptr_t)page;
    fn(); /* without PROT_EXEC: SIGSEGV (the NX bit) */
    return 0;
}

static void stack_line(char *out, size_t n)
{
    FILE *p = popen("grep -m1 '\\[stack\\]' /proc/self/maps", "r");
    out[0] = 0;
    if (p) { if (!fgets(out, (int)n, p)) out[0] = 0; pclose(p); }
    out[strcspn(out, " ")] = 0;
}

int main(void)
{
    if (!mkdtemp(tmpdir)) { perror("mkdtemp"); return 1; }
    int st;

    st = run_child(strict_mode, NULL);
    CHECK(WIFSIGNALED(st) && WTERMSIG(st) == SIGKILL, "strict mode: getpid() is fatal (SIGKILL), status 0x%x", st);

    st = run_child(deny_mkdir, NULL);
    CHECK(WIFEXITED(st) && WEXITSTATUS(st) == 0, "seccomp ERRNO: mkdir fails with EPERM, getpid still works (code %d)",
          WEXITSTATUS(st));
    char p[64];
    snprintf(p, sizeof p, "%s/blocked", tmpdir);
    CHECK(access(p, F_OK) != 0, "and the directory really wasn't created");

    st = run_child(kill_uname, NULL);
    CHECK(WIFSIGNALED(st) && WTERMSIG(st) == SIGSYS, "seccomp KILL_PROCESS: uname kills with SIGSYS (status 0x%x)", st);

    st = run_child(trap_uname, NULL);
    CHECK(WIFEXITED(st) && WEXITSTATUS(st) == 0, "seccomp TRAP: SIGSYS handler sees si_syscall = uname (code %d)",
          WEXITSTATUS(st));

    st = run_child(filter_survives_exec, NULL);
    snprintf(p, sizeof p, "%s/viaexec", tmpdir);
    CHECK(WIFEXITED(st) && WEXITSTATUS(st) != 0 && access(p, F_OK) != 0,
          "the filter survives execve: the mkdir program fails too (exit %d)", WEXITSTATUS(st));

    if (geteuid() != 0) {
        st = run_child(seccomp_without_nnp, NULL);
        CHECK(WIFEXITED(st) && WEXITSTATUS(st) == 0, "without no_new_privs an unprivileged filter is refused (EACCES)");

        char cap[128] = "";
        FILE *f = fopen("/proc/self/status", "r");
        while (f && fgets(cap, sizeof cap, f) && strncmp(cap, "CapEff:", 7)) {}
        if (f) fclose(f);
        CHECK(strtoull(cap + 7, NULL, 16) == 0, "an ordinary user has no effective capabilities (%s)", strtok(cap + 7, "\n\t"));
        snprintf(p, sizeof p, "%s/mine", tmpdir);
        int fd = open(p, O_CREAT | O_WRONLY, 0644);
        close(fd);
        CHECK(chown(p, 0, 0) != 0 && errno == EPERM, "so chown to root fails with EPERM (needs CAP_CHOWN)");
        unlink(p);
    }

    int abi = sb_landlock_abi();
    if (abi > 0) {
        printf("  Landlock ABI %d\n", abi);
        st = run_child(landlock_child, NULL);
        CHECK(WIFEXITED(st) && WEXITSTATUS(st) == 0,
              "Landlock: /etc/passwd denied, the sandbox dir writable, /usr readable, '..' can't escape (code %d)",
              WEXITSTATUS(st));
        CHECK(access("/etc/passwd", R_OK) == 0, "the parent is unaffected");
        snprintf(p, sizeof p, "%s/allowed.txt", tmpdir);
        unlink(p);
    } else {
        printf("  (Landlock unavailable: %s — checks skipped)\n", strerror(-abi));
    }

    int no = 0, yes = 1;
    st = run_child(nx_child, &no);
    CHECK(WIFSIGNALED(st) && WTERMSIG(st) == SIGSEGV, "NX: jumping into a writable data page faults (status 0x%x)", st);
    st = run_child(nx_child, &yes);
    CHECK(WIFEXITED(st) && WEXITSTATUS(st) == 0, "after mprotect(PROT_EXEC) the same code runs (status 0x%x)", st);

    FILE *f = fopen("/proc/sys/kernel/randomize_va_space", "r");
    int aslr = 0;
    if (f) { if (fscanf(f, "%d", &aslr) != 1) aslr = 0; fclose(f); }
    if (aslr > 0) {
        char a[64], b[64];
        stack_line(a, sizeof a);
        stack_line(b, sizeof b);
        printf("  ASLR %d: two runs put the stack at %s and %s\n", aslr, a, b);
        CHECK(a[0] && strcmp(a, b) != 0, "each exec gets a different stack address");
    }
    rmdir(tmpdir);
    return check_done();
}
