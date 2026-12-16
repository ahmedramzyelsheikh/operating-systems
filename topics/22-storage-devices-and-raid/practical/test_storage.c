/*
 * test_storage — RAID trade-offs and disk mechanics, quantified:
 *   capacity; data survives exactly the failures each level promises; RAID 5's small-write penalty (4 I/Os) vs a
 *   full-stripe write (no reads); degraded reads; rebuild; hard-disk random vs sequential throughput (OSTEP's drives);
 *   and the head movement of FCFS, SSTF, SCAN and C-SCAN on the textbook queue.
 */
#include <math.h>
#include <string.h>
#include "check.h"
#include "disk.h"
#include "raid.h"

static void pattern(unsigned char *b, int lba) { for (int i = 0; i < BLK; i++) b[i] = (unsigned char)(lba * 7 + i); }

static int verify_all(struct array *a)
{
    unsigned char want[BLK], got[BLK];
    for (int lba = 0; lba < capacity(a); lba++) {
        pattern(want, lba);
        if (array_read(a, lba, got) != 0 || memcmp(want, got, BLK) != 0) return 0;
    }
    return 1;
}

static void fill(struct array *a) { unsigned char b[BLK]; for (int lba = 0; lba < capacity(a); lba++) { pattern(b, lba); array_write(a, lba, b); } }

int main(void)
{
    struct array r0, r1, r5;
    array_init(&r0, RAID0, 4, 100);
    array_init(&r1, RAID1, 2, 100);
    array_init(&r5, RAID5, 4, 100);
    CHECK_EQ_INT(capacity(&r0), 400);              /* all space, no redundancy */
    CHECK_EQ_INT(capacity(&r1), 100);              /* half the space for 2-way mirroring */
    CHECK_EQ_INT(capacity(&r5), 300);              /* (N-1)/N */
    fill(&r0); fill(&r1); fill(&r5);
    CHECK(verify_all(&r0) && verify_all(&r1) && verify_all(&r5), "all arrays store and return data");

    /* RAID 5 write costs */
    unsigned char b[BLK];
    pattern(b, 5);
    r5.reads = r5.writes = 0;
    array_write(&r5, 5, b);
    CHECK(r5.reads == 2 && r5.writes == 2, "small write = read data + read parity + write both (%ld R, %ld W)", r5.reads, r5.writes);
    unsigned char stripe[3 * BLK];
    for (int k = 0; k < 3; k++) pattern(stripe + k * BLK, 3 * 7 + k);  /* stripe 7 holds LBAs 21..23 */
    r5.reads = r5.writes = 0;
    array_write_stripe(&r5, 7, stripe);
    CHECK(r5.reads == 0 && r5.writes == 4, "full-stripe write needs no reads (%ld R, %ld W)", r5.reads, r5.writes);
    CHECK(verify_all(&r5), "data intact after both kinds of write");

    /* failures */
    fail_disk(&r0, 2);
    unsigned char got[BLK];
    CHECK(array_read(&r0, 2, got) == -1, "RAID 0: one failed disk loses data");
    fail_disk(&r1, 0);
    CHECK(verify_all(&r1), "RAID 1: survives losing a mirror");
    fail_disk(&r5, 1);
    r5.reads = 0;
    CHECK(verify_all(&r5), "RAID 5: every block readable with one disk down (degraded mode)");
    printf("  RAID 5 degraded: %ld physical reads to read 300 logical blocks\n", r5.reads);
    CHECK(r5.reads > 300, "degraded reads cost extra I/O (reconstruction)");
    pattern(b, 42);
    CHECK(array_write(&r5, 42, b) == 0, "writes still work degraded");
    CHECK(rebuild(&r5, 1) == 0 && verify_all(&r5), "rebuild onto a replacement disk restores full redundancy");
    fail_disk(&r5, 0);
    fail_disk(&r5, 3);
    CHECK(!verify_all(&r5), "RAID 5: a second failure before rebuild loses data");
    CHECK(rebuild(&r1, 0) == 0 && verify_all(&r1), "RAID 1 rebuild");

    /* hard-disk mechanics: OSTEP's Cheetah 15K.5 and Barracuda */
    struct drive cheetah = { 15000, 4.0, 125 }, barracuda = { 7200, 9.0, 105 };
    double rc = random_mb_s(&cheetah, 4096), rb = random_mb_s(&barracuda, 4096);
    printf("  random 4 KiB: Cheetah %.2f MB/s, Barracuda %.2f MB/s (sequential: 125 and 105 MB/s)\n", rc, rb);
    CHECK(fabs(rc - 0.66) < 0.02 && fabs(rb - 0.31) < 0.02, "OSTEP's numbers: 0.66 and 0.31 MB/s");
    double seq = random_mb_s(&cheetah, 100e6);     /* one seek, then 100 MB */
    CHECK(seq > 120, "sequential 100 MB amortises the seek: %.1f MB/s", seq);

    /* disk-arm scheduling on the classic queue (head at 53, cylinders 0..199) */
    int q[] = { 98, 183, 37, 122, 14, 124, 65, 67 };
    CHECK_EQ_INT(head_movement(FCFS, q, 8, 53, 199), 640);
    CHECK_EQ_INT(head_movement(SSTF, q, 8, 53, 199), 236);
    CHECK_EQ_INT(head_movement(SCAN, q, 8, 53, 199), 236);
    CHECK_EQ_INT(head_movement(CSCAN, q, 8, 53, 199), (199 - 53) + 199 + 37);

    array_free(&r0); array_free(&r1); array_free(&r5);
    return check_done();
}
