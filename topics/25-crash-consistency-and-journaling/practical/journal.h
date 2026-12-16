#ifndef JOURNAL_H
#define JOURNAL_H

/*
 * A tiny disk with one file. The update "replace the file's content" must change THREE blocks:
 *   the new data block, the bitmap (free the old block, mark the new one), and the inode (point to the new block).
 * A crash can stop the device after any subset of the writes it was given (writes between barriers may also be
 * reordered by the device's cache). After the crash, recovery runs, then we classify the disk:
 *   OLD or NEW (consistent), or INCONSISTENT (bitmap disagrees with the inode, or the inode points at garbage).
 */
#define NBLK 20
#define BLEN 48
enum { INODE = 0, BITMAP = 1, DATA0 = 2, JRNL = 12 };    /* data blocks 2..11, journal blocks 12..16 */

struct disk { char b[NBLK][BLEN]; };
struct write { int addr; char content[BLEN]; int barrier_after; };

enum outcome { OLD, NEW, INCONSISTENT };
enum mode { IN_PLACE, JOURNAL_BARRIERS, JOURNAL_NO_BARRIER, JOURNAL_NO_BARRIER_CHECKSUM };

void initial_disk(struct disk *d);                           /* file "hello" in block 2 */
int plan_update(enum mode m, struct write *w);              /* the writes that change it to "world" in block 3 */
void recover(struct disk *d, enum mode m);                  /* journal replay (no-op for IN_PLACE) */
enum outcome classify(const struct disk *d);

/* Try every crash: every prefix of barrier groups, combined with every subset of the next group (reordering).
   Counts outcomes after recovery. */
void crash_everywhere(enum mode m, int counts[3]);

#endif
