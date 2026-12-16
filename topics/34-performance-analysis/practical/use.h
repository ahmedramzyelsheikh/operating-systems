/* use.h — parse the /proc files behind the USE method (Utilization, Saturation, Errors) for CPU, memory, disk and
 * network. Each parser takes one line, so the tests can feed it fixed strings as well as live data. */
#ifndef USE_H
#define USE_H

#include <stdio.h>
#include <stdlib.h>
#include <string.h>

/* ---- CPU: the "cpu" lines of /proc/stat, in USER_HZ ticks ---- */
struct cpu_times { unsigned long long user, nice, system, idle, iowait, irq, softirq, steal; };

static inline unsigned long long cpu_total(const struct cpu_times *t)
{
    return t->user + t->nice + t->system + t->idle + t->iowait + t->irq + t->softirq + t->steal;
}
static inline unsigned long long cpu_idle(const struct cpu_times *t) { return t->idle + t->iowait; }

static inline int parse_cpu_line(const char *line, struct cpu_times *t)
{
    char name[16];
    memset(t, 0, sizeof *t);
    int n = sscanf(line, "%15s %llu %llu %llu %llu %llu %llu %llu %llu", name, &t->user, &t->nice, &t->system,
                   &t->idle, &t->iowait, &t->irq, &t->softirq, &t->steal);
    return n >= 5 && strncmp(name, "cpu", 3) == 0 ? 0 : -1;
}

/* utilization between two samples: the share of ticks that were not idle */
static inline double cpu_util(const struct cpu_times *a, const struct cpu_times *b)
{
    unsigned long long dt = cpu_total(b) - cpu_total(a), di = cpu_idle(b) - cpu_idle(a);
    return dt ? 1.0 - (double)di / (double)dt : 0.0;
}

static inline int read_cpu(struct cpu_times *t)
{
    FILE *f = fopen("/proc/stat", "r");
    char line[512];
    int rc = -1;
    if (f && fgets(line, sizeof line, f)) rc = parse_cpu_line(line, t);
    if (f) fclose(f);
    return rc;
}

/* a "key value" line of /proc/stat (procs_running, procs_blocked, ctxt) or /proc/vmstat (pswpin, oom_kill...) */
static inline long long proc_key(const char *path, const char *key)
{
    FILE *f = fopen(path, "r");
    char line[256];
    size_t k = strlen(key);
    long long v = -1;
    while (f && fgets(line, sizeof line, f))
        if (strncmp(line, key, k) == 0 && line[k] == ' ') { v = atoll(line + k + 1); break; }
    if (f) fclose(f);
    return v;
}

/* "Key:   value kB" lines of /proc/meminfo */
static inline long long meminfo_kb(const char *key)
{
    FILE *f = fopen("/proc/meminfo", "r");
    char line[256];
    size_t k = strlen(key);
    long long v = -1;
    while (f && fgets(line, sizeof line, f))
        if (strncmp(line, key, k) == 0 && line[k] == ':') { v = atoll(line + k + 1); break; }
    if (f) fclose(f);
    return v;
}

/* ---- PSI: /proc/pressure/{cpu,memory,io}: "some avg10=1.28 avg60=0.25 avg300=0.05 total=167207" ---- */
struct psi { double avg10, avg60, avg300; unsigned long long total_us; };

static inline int parse_psi_line(const char *line, const char *kind, struct psi *p)
{
    char k[8];
    if (sscanf(line, "%7s avg10=%lf avg60=%lf avg300=%lf total=%llu", k, &p->avg10, &p->avg60, &p->avg300,
               &p->total_us) != 5)
        return -1;
    return strcmp(k, kind) == 0 ? 0 : -1;
}

static inline int read_psi(const char *resource, const char *kind, struct psi *p)
{
    char path[64], line[256];
    snprintf(path, sizeof path, "/proc/pressure/%s", resource);
    FILE *f = fopen(path, "r");
    int rc = -1;
    while (f && rc != 0 && fgets(line, sizeof line, f)) rc = parse_psi_line(line, kind, p);
    if (f) fclose(f);
    return rc;
}

/* ---- disks: /proc/diskstats, "major minor name reads rmerged rsectors rms writes wmerged wsectors wms
 *      in_flight io_ticks_ms weighted_ms ..." ---- */
struct disk {
    char name[32];
    unsigned long long reads, rsect, writes, wsect, in_flight, io_ticks_ms, weighted_ms;
};

static inline int parse_disk_line(const char *line, struct disk *d)
{
    unsigned maj, min;
    unsigned long long rmerged, rms, wmerged, wms;
    int n = sscanf(line, "%u %u %31s %llu %llu %llu %llu %llu %llu %llu %llu %llu %llu %llu", &maj, &min, d->name,
                   &d->reads, &rmerged, &d->rsect, &rms, &d->writes, &wmerged, &d->wsect, &wms, &d->in_flight,
                   &d->io_ticks_ms, &d->weighted_ms);
    return n == 14 ? 0 : -1;
}

/* %util (iostat): the share of the interval the device had at least one request in flight */
static inline double disk_util(const struct disk *a, const struct disk *b, double interval_ms)
{
    return interval_ms > 0 ? (double)(b->io_ticks_ms - a->io_ticks_ms) / interval_ms : 0.0;
}
/* aqu-sz (iostat): the average number of requests in flight or queued: a saturation measure */
static inline double disk_queue(const struct disk *a, const struct disk *b, double interval_ms)
{
    return interval_ms > 0 ? (double)(b->weighted_ms - a->weighted_ms) / interval_ms : 0.0;
}

/* ---- network: /proc/net/dev, "  eth0: rx_bytes packets errs drop fifo frame compressed multicast
 *      tx_bytes packets errs drop fifo colls carrier compressed" ---- */
struct netdev { char name[32]; unsigned long long rx_bytes, rx_errs, rx_drop, tx_bytes, tx_errs, tx_drop; };

static inline int parse_netdev_line(const char *line, struct netdev *n)
{
    const char *colon = strchr(line, ':');
    if (!colon) return -1;
    while (*line == ' ') line++;
    size_t len = (size_t)(colon - line);
    if (len == 0 || len >= sizeof n->name) return -1;
    memcpy(n->name, line, len);
    n->name[len] = '\0';
    unsigned long long rxp, fifo, frame, comp, mcast, txp;
    int c = sscanf(colon + 1, "%llu %llu %llu %llu %llu %llu %llu %llu %llu %llu %llu %llu", &n->rx_bytes, &rxp,
                   &n->rx_errs, &n->rx_drop, &fifo, &frame, &comp, &mcast, &n->tx_bytes, &txp, &n->tx_errs,
                   &n->tx_drop);
    return c == 12 ? 0 : -1;
}

/* ---- the verdict for one resource. util and sat are fractions (sat: e.g. the share of time something waited) ---- */
enum verdict { USE_OK, USE_WARN, USE_BAD };

static inline enum verdict use_verdict(double util, double sat, unsigned long long errors)
{
    if (errors > 0 || util >= 0.95 || sat >= 0.50) return USE_BAD;
    if (util >= 0.70 || sat >= 0.10) return USE_WARN;
    return USE_OK;
}

static inline const char *verdict_name(enum verdict v)
{
    return v == USE_BAD ? "BAD" : v == USE_WARN ? "WARN" : "ok";
}

#endif
