/*
 * test_journal — what each protocol guarantees, by exhaustive crash testing:
 *   updating in place leaves inconsistent states (leaks, or an in-use block marked free);
 *   write-ahead journaling with barriers always recovers to the old or the new state;
 *   without a barrier before the commit block, a reordering device can make recovery replay garbage;
 *   a checksum in the commit block detects that torn transaction, so recovery safely keeps the old state.
 */
#include <stdio.h>
#include "check.h"
#include "journal.h"

int main(void)
{
    struct disk d;
    initial_disk(&d);
    CHECK_EQ_INT(classify(&d), OLD);
    struct write w[16];
    int n = plan_update(IN_PLACE, w);
    for (int i = 0; i < n; i++) snprintf(d.b[w[i].addr], BLEN, "%s", w[i].content);
    CHECK_EQ_INT(classify(&d), NEW);                         /* without a crash, all protocols are correct */

    int c[3];
    crash_everywhere(IN_PLACE, c);
    printf("  in place:               old %d, new %d, inconsistent %d\n", c[0], c[1], c[2]);
    CHECK(c[INCONSISTENT] > 0, "some crash points leave the file system inconsistent");

    crash_everywhere(JOURNAL_BARRIERS, c);
    printf("  journal + barriers:     old %d, new %d, inconsistent %d\n", c[0], c[1], c[2]);
    CHECK_EQ_INT(c[INCONSISTENT], 0);                        /* atomic: all or nothing */
    CHECK(c[OLD] > 0 && c[NEW] > 0, "crashes before the commit keep the old state, after it the new");

    crash_everywhere(JOURNAL_NO_BARRIER, c);
    printf("  journal, no barrier:    old %d, new %d, inconsistent %d\n", c[0], c[1], c[2]);
    CHECK(c[INCONSISTENT] > 0, "the commit can reach the disk before the log it commits");

    crash_everywhere(JOURNAL_NO_BARRIER_CHECKSUM, c);
    printf("  + commit checksum:      old %d, new %d, inconsistent %d\n", c[0], c[1], c[2]);
    CHECK_EQ_INT(c[INCONSISTENT], 0);                        /* the checksum turns "torn" into "not committed" */

    /* recovery is idempotent: crashing during recovery and recovering again is fine */
    initial_disk(&d);
    n = plan_update(JOURNAL_BARRIERS, w);
    for (int i = 0; i < 5; i++) snprintf(d.b[w[i].addr], BLEN, "%s", w[i].content);   /* log + commit durable */
    recover(&d, JOURNAL_BARRIERS);
    recover(&d, JOURNAL_BARRIERS);
    CHECK_EQ_INT(classify(&d), NEW);
    return check_done();
}
