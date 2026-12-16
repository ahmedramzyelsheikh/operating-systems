#ifndef RAID_H
#define RAID_H

#define BLK 64                         /* bytes per block (small, so tests are fast) */
#define MAXD 8

enum level { RAID0, RAID1, RAID5 };

struct array {
    enum level level;
    int ndisks, blocks_per_disk;
    unsigned char *disk[MAXD];         /* NULL when the disk has failed */
    long reads, writes;                /* physical I/O counts */
};

void array_init(struct array *a, enum level l, int ndisks, int blocks_per_disk);
void array_free(struct array *a);
int capacity(const struct array *a);                       /* logical blocks */
int array_write(struct array *a, int lba, const unsigned char *data);   /* 0 ok, -1 data loss */
int array_read(struct array *a, int lba, unsigned char *out);           /* 0 ok, -1 data loss */
int array_write_stripe(struct array *a, int stripe, const unsigned char *data);   /* RAID5 full-stripe write */
void fail_disk(struct array *a, int d);
int rebuild(struct array *a, int d);                       /* replace disk d and reconstruct it */

#endif
