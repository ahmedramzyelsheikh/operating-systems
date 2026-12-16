/* minips — `ps -eo pid,ppid,stat,nlwp,rss,time,comm`, from scratch on /proc */
#include <stdio.h>
#include <unistd.h>
#include "proc.h"

static void print(const struct procinfo *p, void *arg)
{
    long hz = *(long *)arg;
    unsigned long long secs = (p->utime_ticks + p->stime_ticks) / (unsigned long long)hz;
    printf("%7d %7d %c %5ld %9ld %02llu:%02llu %s\n", (int)p->pid, (int)p->ppid, p->state, p->threads, p->rss_kb,
           secs / 60, secs % 60, p->comm);
}

int main(void)
{
    long hz = sysconf(_SC_CLK_TCK);   /* /proc reports CPU time in clock ticks, usually 100 per second */
    printf("%7s %7s %c %5s %9s %5s %s\n", "PID", "PPID", 'S', "NLWP", "RSS(KiB)", "TIME", "COMMAND");
    int n = proc_foreach(print, &hz);
    fprintf(stderr, "%d processes\n", n);
    return 0;
}
