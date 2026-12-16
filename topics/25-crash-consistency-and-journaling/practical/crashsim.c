/* crashsim — crash a 3-block update at every possible point, under four protocols */
#include <stdio.h>
#include "journal.h"

int main(void)
{
    const char *names[] = { "update in place", "journal + barriers", "journal, no barrier before commit", "journal, no barrier, checksummed commit" };
    printf("%-42s %6s %6s %13s\n", "protocol", "OLD", "NEW", "INCONSISTENT");
    for (int m = 0; m < 4; m++) {
        int c[3];
        crash_everywhere((enum mode)m, c);
        printf("%-42s %6d %6d %13d\n", names[m], c[0], c[1], c[2]);
    }
    return 0;
}
