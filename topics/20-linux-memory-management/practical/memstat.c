/* memstat — the numbers to look at first when someone says "the machine is out of memory" */
#include <stdio.h>
#include "kv.h"

static void row(const char *label, const char *key)
{
    long kb = kv_get("/proc/meminfo", key);
    printf("  %-44s %10.1f MiB\n", label, kb / 1024.0);
}

int main(void)
{
    puts("/proc/meminfo:");
    row("MemTotal (RAM)", "MemTotal");
    row("MemAvailable (can be had without swapping)", "MemAvailable");
    row("MemFree (truly unused)", "MemFree");
    row("Cached (page cache, mostly reclaimable)", "Cached");
    row("Dirty (waiting for writeback)", "Dirty");
    row("AnonPages (heaps and stacks)", "AnonPages");
    row("AnonHugePages (THP)", "AnonHugePages");
    row("PageTables", "PageTables");
    row("Slab (kernel objects)", "Slab");
    row("SwapTotal", "SwapTotal");
    row("SwapFree", "SwapFree");
    row("Committed_AS (promised to processes)", "Committed_AS");
    printf("  overcommit_memory = %ld (0 heuristic, 1 always, 2 strict)\n", read_long("/proc/sys/vm/overcommit_memory"));
    printf("  swappiness = %ld\n", read_long("/proc/sys/vm/swappiness"));
    FILE *f = fopen("/proc/pressure/memory", "r");
    if (f) {
        char line[256];
        puts("/proc/pressure/memory (share of time tasks were stalled on memory):");
        while (fgets(line, sizeof line, f)) printf("  %s", line);
        fclose(f);
    }
    return 0;
}
