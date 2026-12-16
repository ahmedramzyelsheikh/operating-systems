/*
 * disk.h — two classic storage models:
 *   access time of a hard disk = seek + rotational delay + transfer (OSTEP ch. 37's worked example);
 *   disk-arm scheduling: total head movement for FCFS, SSTF, SCAN and C-SCAN.
 */
#ifndef DISK_H
#define DISK_H

#include <stdlib.h>

struct drive { double rpm, avg_seek_ms, max_mb_s; };

/* milliseconds for one request of `bytes`: average seek + half a rotation + transfer */
static inline double access_ms(const struct drive *d, double bytes)
{
    return d->avg_seek_ms + 0.5 * 60000.0 / d->rpm + bytes / (d->max_mb_s * 1e6) * 1000.0;
}

/* throughput in MB/s when every request pays a seek and rotation */
static inline double random_mb_s(const struct drive *d, double bytes) { return bytes / 1e6 / (access_ms(d, bytes) / 1000.0); }

enum sched { FCFS, SSTF, SCAN, CSCAN };

/* Total cylinders traversed serving `req` (n requests) from `head`. SCAN moves toward 0 first; C-SCAN moves up, jumps
   from the last cylinder (`max`) back to 0 (counted) and continues upward. */
static inline int head_movement(enum sched s, const int *req, int n, int head, int max)
{
    int done[64] = {0}, pos = head, total = 0;
    if (s == FCFS) { for (int i = 0; i < n; i++) { total += abs(req[i] - pos); pos = req[i]; } return total; }
    if (s == SSTF) {
        for (int k = 0; k < n; k++) {
            int best = -1;
            for (int i = 0; i < n; i++) if (!done[i] && (best < 0 || abs(req[i] - pos) < abs(req[best] - pos))) best = i;
            total += abs(req[best] - pos); pos = req[best]; done[best] = 1;
        }
        return total;
    }
    int lo = max, hi = 0, any_below = 0, any_above = 0;
    for (int i = 0; i < n; i++) {
        if (req[i] < lo) lo = req[i];
        if (req[i] > hi) hi = req[i];
        if (req[i] < head) any_below = 1;
        if (req[i] > head) any_above = 1;
    }
    if (s == SCAN) return any_above ? (head - 0) + hi : head - lo;        /* down to cylinder 0, then up to the highest */
    /* C-SCAN: up to the end, jump to 0, up to the highest request below the head */
    int highest_below = -1;
    for (int i = 0; i < n; i++) if (req[i] < head && req[i] > highest_below) highest_below = req[i];
    (void)any_above;
    return (max - head) + (any_below ? max + highest_below : 0);
}

#endif
