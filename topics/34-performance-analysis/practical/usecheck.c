/*
 * usecheck — the USE method in one command: sample /proc twice, `interval` seconds apart, and report utilization,
 * saturation and errors for every resource, with a verdict. Brendan Gregg's checklist, automated.
 *
 *   usecheck [seconds]     (default 1)
 */
#define _GNU_SOURCE
#include <time.h>
#include <unistd.h>
#include "use.h"

#define MAXD 64

struct snap {
    struct cpu_times cpu;
    struct psi psi_cpu, psi_mem, psi_io;
    int have_psi;
    long long swapio, oom_kill, majflt;
    struct disk disks[MAXD];
    int ndisks;
    struct netdev nets[MAXD];
    int nnets;
};

static int real_disk(const struct disk *d)
{
    /* skip partitions-free pseudo devices nobody wants in a USE table */
    return strncmp(d->name, "ram", 3) && strncmp(d->name, "loop", 4) && strncmp(d->name, "zram", 4) &&
           (d->reads || d->writes);
}

static void take(struct snap *s)
{
    char line[512];
    read_cpu(&s->cpu);
    s->have_psi = read_psi("cpu", "some", &s->psi_cpu) == 0 && read_psi("memory", "some", &s->psi_mem) == 0 &&
                  read_psi("io", "some", &s->psi_io) == 0;
    s->swapio = proc_key("/proc/vmstat", "pswpin") + proc_key("/proc/vmstat", "pswpout");
    s->oom_kill = proc_key("/proc/vmstat", "oom_kill");
    s->majflt = proc_key("/proc/vmstat", "pgmajfault");
    s->ndisks = s->nnets = 0;
    FILE *f = fopen("/proc/diskstats", "r");
    while (f && s->ndisks < MAXD && fgets(line, sizeof line, f))
        if (parse_disk_line(line, &s->disks[s->ndisks]) == 0 && real_disk(&s->disks[s->ndisks])) s->ndisks++;
    if (f) fclose(f);
    f = fopen("/proc/net/dev", "r");
    while (f && s->nnets < MAXD && fgets(line, sizeof line, f))
        if (parse_netdev_line(line, &s->nets[s->nnets]) == 0 && strcmp(s->nets[s->nnets].name, "lo")) s->nnets++;
    if (f) fclose(f);
}

static double now_ms(void)
{
    struct timespec ts;
    clock_gettime(CLOCK_MONOTONIC, &ts);
    return ts.tv_sec * 1e3 + ts.tv_nsec / 1e6;
}

int main(int argc, char **argv)
{
    double secs = argc > 1 ? atof(argv[1]) : 1.0;
    if (secs <= 0) secs = 1.0;
    static struct snap a, b;
    long ncpu = sysconf(_SC_NPROCESSORS_ONLN);
    double t0 = now_ms();
    take(&a);
    long long runq_max = 0;
    for (int i = 0; i < 10; i++) { /* sample the run queue during the interval: it's an instantaneous value */
        usleep((useconds_t)(secs * 1e5));
        long long r = proc_key("/proc/stat", "procs_running") - 1; /* minus ourselves */
        if (r > runq_max) runq_max = r;
    }
    take(&b);
    double ms = now_ms() - t0, us = ms * 1e3;

    printf("USE check over %.1f s on %ld CPUs\n\n", ms / 1e3, ncpu);
    printf("%-14s %12s  %-40s %-14s %s\n", "resource", "utilization", "saturation", "errors", "verdict");

    double cu = cpu_util(&a.cpu, &b.cpu);
    double runq = runq_max > ncpu ? (double)(runq_max - ncpu) / ncpu : 0.0;
    double cpsi = a.have_psi ? (b.psi_cpu.total_us - a.psi_cpu.total_us) / us : 0.0;
    char sat[64];
    snprintf(sat, sizeof sat, "run queue max %lld, PSI some %.1f%%", runq_max, 100 * cpsi);
    printf("%-14s %11.1f%%  %-40s %-14s %s\n", "CPU", 100 * cu, sat, "-",
           verdict_name(use_verdict(cu, runq > cpsi ? runq : cpsi, 0)));

    long long total = meminfo_kb("MemTotal"), avail = meminfo_kb("MemAvailable");
    double mu = total > 0 ? 1.0 - (double)avail / total : 0.0;
    double mpsi = a.have_psi ? (b.psi_mem.total_us - a.psi_mem.total_us) / us : 0.0;
    long long swap = b.swapio - a.swapio, oom = b.oom_kill - a.oom_kill;
    snprintf(sat, sizeof sat, "PSI %.1f%%, swap %lld pg, majflt %lld", 100 * mpsi, swap, b.majflt - a.majflt);
    char err[32];
    snprintf(err, sizeof err, "oom_kill %lld", oom < 0 ? 0 : oom);
    printf("%-14s %11.1f%%  %-40s %-14s %s\n", "memory", 100 * mu, sat, err,
           verdict_name(use_verdict(mu, mpsi, oom > 0 ? (unsigned long long)oom : 0)));

    if (a.have_psi) printf("%-14s %12s  PSI io some %.1f%%\n", "I/O (all)", "", 100 * (b.psi_io.total_us - a.psi_io.total_us) / us);
    for (int i = 0; i < b.ndisks; i++)
        for (int j = 0; j < a.ndisks; j++) {
            if (strcmp(a.disks[j].name, b.disks[i].name)) continue;
            double du = disk_util(&a.disks[j], &b.disks[i], ms), q = disk_queue(&a.disks[j], &b.disks[i], ms);
            char name[48];
            snprintf(name, sizeof name, "disk %s", b.disks[i].name);
            snprintf(sat, sizeof sat, "aqu-sz %.2f", q);
            printf("%-14.14s %11.1f%%  %-40s %-14s %s\n", name, 100 * du, sat, "-",
                   verdict_name(use_verdict(du, q > 1 ? (q - 1) / q : 0, 0)));
        }
    for (int i = 0; i < b.nnets; i++)
        for (int j = 0; j < a.nnets; j++) {
            if (strcmp(a.nets[j].name, b.nets[i].name)) continue;
            unsigned long long drops = (b.nets[i].rx_drop - a.nets[j].rx_drop) + (b.nets[i].tx_drop - a.nets[j].tx_drop);
            unsigned long long errs = (b.nets[i].rx_errs - a.nets[j].rx_errs) + (b.nets[i].tx_errs - a.nets[j].tx_errs);
            double mbps = ((b.nets[i].rx_bytes - a.nets[j].rx_bytes) + (b.nets[i].tx_bytes - a.nets[j].tx_bytes)) * 8 / (ms * 1e3);
            char name[48];
            snprintf(name, sizeof name, "net %s", b.nets[i].name);
            snprintf(sat, sizeof sat, "%.2f Mbit/s, drops %llu", mbps, drops);
            snprintf(err, sizeof err, "%llu", errs);
            printf("%-14.14s %12s  %-40s %-14s %s\n", name, "-", sat, err,
                   verdict_name(use_verdict(0, 0, errs + drops)));
        }
    printf("\nNext: CPU high → perf top / profile; run queue or PSI high → too many runnable threads; memory PSI or\n"
           "swap → working set exceeds RAM; disk %%util near 100 with aqu-sz > 1 → saturated device; errors → dmesg.\n");
    return 0;
}
