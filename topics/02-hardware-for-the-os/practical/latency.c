/* latency — print load-to-use latency for working sets from 4 KiB to 256 MiB. Run it and look for the steps. */
#include <stdio.h>
#include "chase.h"

int main(void)
{
    printf("%12s  %10s\n", "working set", "ns / load");
    for (size_t kb = 4; kb <= 256 * 1024; kb *= 2) {
        double ns = chase_ns(kb * 1024, 20 * 1000 * 1000);
        if (kb < 1024) printf("%9zu KiB  %10.2f\n", kb, ns);
        else printf("%9zu MiB  %10.2f\n", kb / 1024, ns);
    }
    return 0;
}
