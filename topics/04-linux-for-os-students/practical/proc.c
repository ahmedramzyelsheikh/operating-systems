/*
 * proc.c — reading process information the way ps(1) and top(1) do: from text files under /proc.
 *
 * /proc/<pid>/stat is one line: "pid (comm) state ppid ...". The name is in parentheses and may itself contain
 * spaces and parentheses (a process can call prctl(PR_SET_NAME, "a) b")), so the only safe parse is: comm runs from
 * the first '(' to the LAST ')'.
 */
#define _GNU_SOURCE
#include <ctype.h>
#include <dirent.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include "proc.h"

int proc_parse_stat(const char *line, struct procinfo *out)
{
    const char *open = strchr(line, '(');
    const char *close = strrchr(line, ')');
    if (!open || !close || close < open) return -1;

    memset(out, 0, sizeof *out);
    out->pid = (pid_t)strtol(line, NULL, 10);
    size_t n = (size_t)(close - open - 1);
    if (n >= sizeof out->comm) n = sizeof out->comm - 1;
    memcpy(out->comm, open + 1, n);
    out->comm[n] = '\0';

    /* fields after the name: 3 state, 4 ppid, ... 14 utime, 15 stime, ... 20 num_threads */
    int ppid;
    unsigned long long utime, stime;
    long threads;
    int got = sscanf(close + 2, "%c %d %*d %*d %*d %*d %*u %*u %*u %*u %*u %llu %llu %*d %*d %*d %*d %ld",
                     &out->state, &ppid, &utime, &stime, &threads);
    if (got != 5) return -1;
    out->ppid = ppid;
    out->utime_ticks = utime;
    out->stime_ticks = stime;
    out->threads = threads;
    return 0;
}

int proc_read(pid_t pid, struct procinfo *out)
{
    char path[64], line[1024];
    snprintf(path, sizeof path, "/proc/%d/stat", (int)pid);
    FILE *f = fopen(path, "r");
    if (!f) return -1;
    char *ok = fgets(line, sizeof line, f);
    fclose(f);
    if (!ok || proc_parse_stat(line, out) != 0) return -1;

    /* VmRSS is in /proc/<pid>/status (kernel threads and zombies have none) */
    snprintf(path, sizeof path, "/proc/%d/status", (int)pid);
    if ((f = fopen(path, "r"))) {
        while (fgets(line, sizeof line, f))
            if (strncmp(line, "VmRSS:", 6) == 0) out->rss_kb = strtol(line + 6, NULL, 10);
        fclose(f);
    }
    return 0;
}

int proc_foreach(void (*fn)(const struct procinfo *, void *), void *arg)
{
    DIR *d = opendir("/proc");
    if (!d) return -1;
    int count = 0;
    struct dirent *e;
    while ((e = readdir(d))) {
        if (!isdigit((unsigned char)e->d_name[0])) continue;
        struct procinfo p;
        if (proc_read((pid_t)atoi(e->d_name), &p) == 0) {   /* a process can exit between readdir and open */
            fn(&p, arg);
            count++;
        }
    }
    closedir(d);
    return count;
}
