#ifndef PROC_H
#define PROC_H

#include <sys/types.h>

struct procinfo {
    pid_t pid, ppid;
    char state;              /* R running, S sleeping, D disk sleep, Z zombie, T stopped, I idle kernel thread */
    char comm[64];           /* the name (at most 15 characters for real tasks), may contain spaces and ')' */
    long threads;
    long rss_kb;             /* resident set size */
    unsigned long long utime_ticks, stime_ticks;
};

/* Fills `out` from /proc/<pid>/stat and /proc/<pid>/status. Returns 0, or -1 if the process is gone. */
int proc_read(pid_t pid, struct procinfo *out);

/* Parses one /proc/<pid>/stat line. Exposed for testing tricky names. Returns 0 on success. */
int proc_parse_stat(const char *line, struct procinfo *out);

/* Calls fn for every numeric directory in /proc. Returns the number of processes visited. */
int proc_foreach(void (*fn)(const struct procinfo *, void *), void *arg);

#endif
