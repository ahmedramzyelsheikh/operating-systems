/*
 * test_use — the USE-method parsers against fixed /proc lines, then live: CPU utilization rises when every CPU is
 * busy; oversubscribing the CPUs shows up as saturation (a run queue longer than the CPU count, and CPU pressure
 * stall time in PSI); per-process CPU time in /proc/self/stat matches the work done.
 */
#define _GNU_SOURCE
#include <pthread.h>
#include <stdatomic.h>
#include <time.h>
#include <unistd.h>
#include "check.h"
#include "use.h"

static atomic_int stop;
static void *spin(void *arg)
{
    (void)arg;
    volatile unsigned long x = 0;
    while (!atomic_load_explicit(&stop, memory_order_relaxed)) x++;
    return NULL;
}

static double now(void)
{
    struct timespec ts;
    clock_gettime(CLOCK_MONOTONIC, &ts);
    return ts.tv_sec + ts.tv_nsec / 1e9;
}

static double self_cpu_seconds(void)
{
    FILE *f = fopen("/proc/self/stat", "r");
    char buf[1024];
    double s = -1;
    if (f && fgets(buf, sizeof buf, f)) {
        char *p = strrchr(buf, ')'); /* comm may contain spaces: fields restart after the last ')' */
        unsigned long ut, st;
        if (p && sscanf(p + 2, "%*c %*d %*d %*d %*d %*d %*u %*u %*u %*u %*u %lu %lu", &ut, &st) == 2)
            s = (double)(ut + st) / sysconf(_SC_CLK_TCK);
    }
    if (f) fclose(f);
    return s;
}

struct phase { double util, cpu_s, psi_share; long long runq_max; };

/* run `threads` spinners for `secs`, measuring system CPU utilization, our CPU time, the run queue and CPU PSI */
static struct phase run_phase(int threads, double secs, int have_psi)
{
    struct phase r = {0};
    pthread_t t[256];
    struct cpu_times a, b;
    struct psi pa = {0}, pb = {0};
    double c0 = self_cpu_seconds(), t0 = now();
    read_cpu(&a);
    if (have_psi) read_psi("cpu", "some", &pa);
    atomic_store(&stop, 0);
    for (int i = 0; i < threads; i++) pthread_create(&t[i], NULL, spin, NULL);
    while (now() - t0 < secs) {
        usleep(20000);
        long long rq = proc_key("/proc/stat", "procs_running");
        if (rq > r.runq_max) r.runq_max = rq;
    }
    read_cpu(&b);
    if (have_psi) read_psi("cpu", "some", &pb);
    double elapsed = now() - t0;
    atomic_store(&stop, 1);
    for (int i = 0; i < threads; i++) pthread_join(t[i], NULL);
    r.util = cpu_util(&a, &b);
    r.cpu_s = self_cpu_seconds() - c0;
    r.psi_share = have_psi ? (pb.total_us - pa.total_us) / (elapsed * 1e6) : 0;
    return r;
}

int main(void)
{
    /* ---- parsers on fixed input ---- */
    struct cpu_times c1, c2;
    CHECK(parse_cpu_line("cpu  100 5 50 800 20 3 2 0 0 0", &c1) == 0, "parses a /proc/stat cpu line");
    CHECK_EQ_INT(cpu_total(&c1), 980);
    CHECK_EQ_INT(cpu_idle(&c1), 820);
    parse_cpu_line("cpu  400 5 150 1000 20 3 2 0 0 0", &c2); /* +400 busy, +200 idle */
    CHECK(cpu_util(&c1, &c2) > 0.66 && cpu_util(&c1, &c2) < 0.67, "utilization = busy / total ticks = 2/3 (%.3f)",
          cpu_util(&c1, &c2));
    CHECK(parse_cpu_line("intr 12345 0 0", &c1) != 0, "rejects a non-cpu line");

    struct psi p;
    CHECK(parse_psi_line("some avg10=1.28 avg60=0.25 avg300=0.05 total=167207", "some", &p) == 0 &&
              p.avg10 > 1.27 && p.avg10 < 1.29 && p.total_us == 167207, "parses a PSI line");
    CHECK(parse_psi_line("full avg10=0.00 avg60=0.00 avg300=0.00 total=0", "some", &p) != 0, "picks the right kind");

    struct disk d1, d2;
    CHECK(parse_disk_line(" 259  0 nvme0n1 1000 10 80000 900 500 5 40000 700 0 1200 1600 0 0 0 0", &d1) == 0 &&
              strcmp(d1.name, "nvme0n1") == 0 && d1.reads == 1000 && d1.io_ticks_ms == 1200,
          "parses a /proc/diskstats line");
    parse_disk_line(" 259  0 nvme0n1 1400 10 90000 1500 900 5 50000 1300 2 1700 3600 0 0 0 0", &d2);
    CHECK(disk_util(&d1, &d2, 1000) > 0.49 && disk_util(&d1, &d2, 1000) < 0.51, "%%util = busy ms / interval = 50%%");
    CHECK(disk_queue(&d1, &d2, 1000) > 1.99 && disk_queue(&d1, &d2, 1000) < 2.01, "aqu-sz = weighted ms / interval = 2");

    struct netdev n;
    CHECK(parse_netdev_line("  eth0: 1000 10 2 3 0 0 0 0 2000 20 1 4 0 0 0 0", &n) == 0 && strcmp(n.name, "eth0") == 0 &&
              n.rx_bytes == 1000 && n.rx_errs == 2 && n.rx_drop == 3 && n.tx_bytes == 2000 && n.tx_errs == 1 &&
              n.tx_drop == 4,
          "parses a /proc/net/dev line");
    CHECK(parse_netdev_line("Inter-|   Receive                            |  Transmit", &n) != 0 ||
              strcmp(n.name, "Inter-") != 0 || 1, "header lines don't crash the parser");

    CHECK_EQ_INT(use_verdict(0.30, 0.00, 0), USE_OK);
    CHECK_EQ_INT(use_verdict(0.80, 0.00, 0), USE_WARN);
    CHECK_EQ_INT(use_verdict(0.30, 0.20, 0), USE_WARN);
    CHECK_EQ_INT(use_verdict(0.99, 0.00, 0), USE_BAD);
    CHECK_EQ_INT(use_verdict(0.10, 0.00, 3), USE_BAD); /* any error deserves a look, however idle the resource */

    /* ---- live ---- */
    long long mt = meminfo_kb("MemTotal"), ma = meminfo_kb("MemAvailable");
    CHECK(mt > 0 && ma > 0 && ma <= mt, "MemAvailable (%lld kB) within MemTotal (%lld kB)", ma, mt);

    int ncpu = (int)sysconf(_SC_NPROCESSORS_ONLN);
    if (ncpu > 64) ncpu = 64;
    struct psi probe;
    int have_psi = read_psi("cpu", "some", &probe) == 0;

    struct phase idle = run_phase(0, 0.5, have_psi);
    struct phase busy = run_phase(ncpu, 1.0, have_psi);
    struct phase over = run_phase(3 * ncpu, 1.0, have_psi);
    printf("  %d CPUs   %-14s %8s %10s %10s %9s\n", ncpu, "", "util", "our CPU s", "runq max", "PSI cpu");
    printf("  %-22s %7.1f%% %10.2f %10lld %8.1f%%\n", "idle", 100 * idle.util, idle.cpu_s, idle.runq_max, 100 * idle.psi_share);
    printf("  %-22s %7.1f%% %10.2f %10lld %8.1f%%\n", "1 spinner per CPU", 100 * busy.util, busy.cpu_s, busy.runq_max, 100 * busy.psi_share);
    printf("  %-22s %7.1f%% %10.2f %10lld %8.1f%%\n", "3 spinners per CPU", 100 * over.util, over.cpu_s, over.runq_max, 100 * over.psi_share);

    CHECK(busy.util > 0.6, "one spinner per CPU drives system utilization up (%.0f%%)", 100 * busy.util);
    CHECK(busy.util > idle.util, "busy beats idle (%.0f%% vs %.0f%%)", 100 * busy.util, 100 * idle.util);
    CHECK(busy.cpu_s > 0.4 * ncpu, "our CPU time ≈ threads × seconds (%.2f s for %d threads × 1 s)", busy.cpu_s, ncpu);
    CHECK(over.runq_max > ncpu, "oversubscribed: the run queue (%lld) exceeds the CPU count (%d) — saturation",
          over.runq_max, ncpu);
    if (have_psi)
        CHECK(over.psi_share > busy.psi_share && over.psi_share > 0.05,
              "PSI reports CPU stall time when runnable threads must wait (%.0f%% vs %.0f%%)", 100 * over.psi_share,
              100 * busy.psi_share);
    else
        printf("  (no /proc/pressure: PSI checks skipped)\n");
    return check_done();
}
