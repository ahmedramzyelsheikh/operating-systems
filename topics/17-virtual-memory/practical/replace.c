/* replace — fault counts for each policy on a reference string, as frames grow */
#include <stdio.h>
#include "repl.h"

int main(void)
{
    const int s[] = { 7, 0, 1, 2, 0, 3, 0, 4, 2, 3, 0, 3, 2, 1, 2, 0, 1, 7, 0, 1 };
    const int n = sizeof s / sizeof *s;
    const char *names[] = { "FIFO", "LRU", "CLOCK", "OPT", "RANDOM" };
    printf("reference string: 7 0 1 2 0 3 0 4 2 3 0 3 2 1 2 0 1 7 0 1\n%-7s", "frames");
    for (int f = 1; f <= 6; f++) printf("%4d", f);
    putchar('\n');
    for (int a = 0; a < 5; a++) {
        printf("%-7s", names[a]);
        for (int f = 1; f <= 6; f++) printf("%4d", simulate((enum algo)a, s, n, f));
        putchar('\n');
    }
    return 0;
}
