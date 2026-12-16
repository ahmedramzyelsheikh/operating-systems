/*
 * test_memstat — Linux memory accounting, observed:
 *   virtual size grows on mmap, resident size only when pages are touched (and overcommit lets us promise more than
 *   exists with MAP_NORESERVE); RSS counts shared pages fully while PSS splits them between sharers;
 *   raising oom_score_adj makes us the OOM killer's preferred victim; THP backs a madvised region with huge pages
 *   when enabled; PSI exposes memory stall time.
 */
#define _GNU_SOURCE
#include <stdlib.h>
#include <string.h>
#include <sys/mman.h>
#include <sys/wait.h>
#include <unistd.h>
#include "check.h"
#include "kv.h"

#define MIB (1024L * 1024)

int main(void)
{
    long vsz0 = kv_get("/proc/self/status", "VmSize"), rss0 = kv_get("/proc/self/status", "VmRSS");
    size_t len = 64 * MIB;
    char *mem = mmap(NULL, len, PROT_READ | PROT_WRITE, MAP_PRIVATE | MAP_ANONYMOUS, -1, 0);
    madvise(mem, len, MADV_NOHUGEPAGE);
    long vsz1 = kv_get("/proc/self/status", "VmSize"), rss1 = kv_get("/proc/self/status", "VmRSS");
    CHECK(vsz1 - vsz0 >= 64 * 1024, "VSZ grows by 64 MiB at mmap time (+%ld kB)", vsz1 - vsz0);
    CHECK(rss1 - rss0 < 4 * 1024, "RSS doesn't, nothing is touched yet (+%ld kB)", rss1 - rss0);
    memset(mem, 1, len);
    long rss2 = kv_get("/proc/self/status", "VmRSS");
    CHECK(rss2 - rss1 >= 60 * 1024, "touching every page makes them resident (+%ld kB)", rss2 - rss1);

    /* overcommit: with MAP_NORESERVE we can map far more than RAM + swap; only touching it would fail */
    long total_kb = kv_get("/proc/meminfo", "MemTotal") + kv_get("/proc/meminfo", "SwapTotal");
    size_t huge = (size_t)total_kb * 1024 * 4;
    long mode = read_long("/proc/sys/vm/overcommit_memory");
    void *promise = mmap(NULL, huge, PROT_READ | PROT_WRITE, MAP_PRIVATE | MAP_ANONYMOUS | MAP_NORESERVE, -1, 0);
    if (mode != 2) CHECK(promise != MAP_FAILED, "mode %ld: mapping 4x (RAM+swap) succeeds — it's only a promise", mode);
    if (promise != MAP_FAILED) munmap(promise, huge);

    /* RSS vs PSS: after fork, the 64 MiB is shared copy-on-write by two processes */
    int p[2];
    CHECK(pipe(p) == 0, "pipe");
    if (fork() == 0) {
        long r[2] = { kv_get("/proc/self/smaps_rollup", "Rss"), kv_get("/proc/self/smaps_rollup", "Pss") };
        if (write(p[1], r, sizeof r) < 0) _exit(1);
        _exit(0);
    }
    long r[2] = {0};
    CHECK(read(p[0], r, sizeof r) == sizeof r, "child report");
    wait(NULL);
    printf("  child after fork: Rss %ld kB, Pss %ld kB (shared pages count half)\n", r[0], r[1]);
    CHECK(r[0] >= 64 * 1024, "RSS counts the shared 64 MiB fully");
    CHECK(r[1] < r[0] * 3 / 4, "PSS splits shared pages between the two sharers");
    munmap(mem, len);

    /* OOM: an unprivileged process may volunteer as a victim by raising oom_score_adj (never lower it) */
    long before = read_long("/proc/self/oom_score"), old_adj = read_long("/proc/self/oom_score_adj");
    long new_adj = old_adj + 300 > 1000 ? 1000 : old_adj + 300;
    FILE *f = fopen("/proc/self/oom_score_adj", "w");
    CHECK(f != NULL, "open oom_score_adj");
    if (f) { fprintf(f, "%ld\n", new_adj); fclose(f); }
    long after = read_long("/proc/self/oom_score");
    printf("  oom_score_adj %ld → %ld, oom_score %ld → %ld\n", old_adj, new_adj, before, after);
    CHECK_EQ_INT(read_long("/proc/self/oom_score_adj"), new_adj);
    if (new_adj > old_adj && before < 1000) CHECK(after > before, "a higher adj makes us a more likely OOM victim");
    else CHECK(after >= before, "the score never goes down when adj rises");

    /* THP: a 2 MiB-aligned region with MADV_HUGEPAGE gets huge pages if THP is enabled (always or madvise) */
    FILE *t = fopen("/sys/kernel/mm/transparent_hugepage/enabled", "r");
    char thp[128] = "";
    if (t) { if (!fgets(thp, sizeof thp, t)) thp[0] = 0; fclose(t); thp[strcspn(thp, "\n")] = 0; }
    if (strstr(thp, "[never]") || !thp[0]) {
        printf("  (THP disabled here: %s)\n", thp[0] ? "never" : "unknown");
    } else {
        size_t hl = 8 * MIB;
        char *raw = mmap(NULL, hl + 2 * MIB, PROT_READ | PROT_WRITE, MAP_PRIVATE | MAP_ANONYMOUS, -1, 0);
        char *al = (char *)(((unsigned long)raw + 2 * MIB - 1) & ~(2 * MIB - 1));
        madvise(al, hl, MADV_HUGEPAGE);
        long a0 = kv_get("/proc/self/smaps_rollup", "AnonHugePages");
        memset(al, 1, hl);
        long a1 = kv_get("/proc/self/smaps_rollup", "AnonHugePages");
        printf("  THP (%s): AnonHugePages %ld → %ld kB\n", strchr(thp, '[') ? strchr(thp, '[') : thp, a0, a1);
        CHECK(a1 > a0, "touching a madvised, aligned region allocated huge pages");
        munmap(raw, hl + 2 * MIB);
    }

    /* PSI */
    if (access("/proc/pressure/memory", R_OK) == 0) {
        FILE *ps = fopen("/proc/pressure/memory", "r");
        char line[256] = "";
        CHECK(ps && fgets(line, sizeof line, ps) && strncmp(line, "some avg10=", 11) == 0, "PSI line: %s", line);
        if (ps) fclose(ps);
    } else {
        printf("  (PSI not enabled in this kernel)\n");
    }
    return check_done();
}
