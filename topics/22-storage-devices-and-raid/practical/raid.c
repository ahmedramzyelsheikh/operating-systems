/*
 * raid.c — block layout and redundancy for RAID 0 (striping), RAID 1 (mirroring) and RAID 5 (rotating parity).
 *
 * RAID 5 with N disks: each stripe has N-1 data blocks and 1 parity block = XOR of the data blocks; the parity disk
 * rotates per stripe so no single disk takes every parity write. Any ONE lost block of a stripe is the XOR of the rest.
 */
#include <stdlib.h>
#include <string.h>
#include "raid.h"

void array_init(struct array *a, enum level l, int n, int bpd)
{
    memset(a, 0, sizeof *a);
    a->level = l; a->ndisks = n; a->blocks_per_disk = bpd;
    for (int d = 0; d < n; d++) a->disk[d] = calloc((size_t)bpd, BLK);
}

void array_free(struct array *a) { for (int d = 0; d < a->ndisks; d++) free(a->disk[d]); }

int capacity(const struct array *a)
{
    switch (a->level) {
    case RAID0: return a->ndisks * a->blocks_per_disk;
    case RAID1: return a->blocks_per_disk;                          /* all disks hold the same data */
    default: return (a->ndisks - 1) * a->blocks_per_disk;           /* one disk's worth of parity */
    }
}

static unsigned char *blk(struct array *a, int d, int b) { return a->disk[d] ? a->disk[d] + (size_t)b * BLK : NULL; }
static void pread_(struct array *a, int d, int b, unsigned char *out) { memcpy(out, blk(a, d, b), BLK); a->reads++; }
static void pwrite_(struct array *a, int d, int b, const unsigned char *in) { if (a->disk[d]) { memcpy(blk(a, d, b), in, BLK); a->writes++; } }
static void xor_into(unsigned char *dst, const unsigned char *src) { for (int i = 0; i < BLK; i++) dst[i] ^= src[i]; }

/* RAID5 mapping: stripe s, data index k (0..N-2) → disk; parity disk rotates (left-symmetric) */
static int parity_disk(const struct array *a, int s) { return a->ndisks - 1 - (s % a->ndisks); }
static int data_disk(const struct array *a, int s, int k) { int p = parity_disk(a, s); return (p + 1 + k) % a->ndisks; }

int array_read(struct array *a, int lba, unsigned char *out)
{
    if (a->level == RAID0) {
        int d = lba % a->ndisks, b = lba / a->ndisks;
        if (!a->disk[d]) return -1;                                 /* no redundancy: the data is gone */
        pread_(a, d, b, out);
        return 0;
    }
    if (a->level == RAID1) {
        for (int d = 0; d < a->ndisks; d++) if (a->disk[d]) { pread_(a, d, lba, out); return 0; }
        return -1;
    }
    int s = lba / (a->ndisks - 1), d = data_disk(a, s, lba % (a->ndisks - 1));
    if (a->disk[d]) { pread_(a, d, s, out); return 0; }
    /* degraded read: XOR every surviving block of the stripe (data and parity) */
    memset(out, 0, BLK);
    unsigned char tmp[BLK];
    for (int o = 0; o < a->ndisks; o++) {
        if (o == d) continue;
        if (!a->disk[o]) return -1;                                 /* a second failure: unrecoverable */
        pread_(a, o, s, tmp);
        xor_into(out, tmp);
    }
    return 0;
}

int array_write(struct array *a, int lba, const unsigned char *data)
{
    if (a->level == RAID0) {
        int d = lba % a->ndisks;
        if (!a->disk[d]) return -1;
        pwrite_(a, d, lba / a->ndisks, data);
        return 0;
    }
    if (a->level == RAID1) {
        int ok = 0;
        for (int d = 0; d < a->ndisks; d++) if (a->disk[d]) { pwrite_(a, d, lba, data); ok = 1; }
        return ok ? 0 : -1;
    }
    /* RAID5 small write: read old data + old parity, new parity = old parity ^ old data ^ new data (2 reads, 2 writes) */
    int s = lba / (a->ndisks - 1), d = data_disk(a, s, lba % (a->ndisks - 1)), p = parity_disk(a, s);
    unsigned char old[BLK], par[BLK];
    if (array_read(a, lba, old) != 0) return -1;
    if (a->disk[p]) pread_(a, p, s, par); else memset(par, 0, BLK);
    xor_into(par, old);
    xor_into(par, data);
    pwrite_(a, d, s, data);
    pwrite_(a, p, s, par);
    return 0;
}

int array_write_stripe(struct array *a, int s, const unsigned char *data)
{
    /* full-stripe write: parity comes from the new data alone, no reads needed (N writes) */
    unsigned char par[BLK] = {0};
    for (int k = 0; k < a->ndisks - 1; k++) {
        pwrite_(a, data_disk(a, s, k), s, data + (size_t)k * BLK);
        xor_into(par, data + (size_t)k * BLK);
    }
    pwrite_(a, parity_disk(a, s), s, par);
    return 0;
}

void fail_disk(struct array *a, int d) { free(a->disk[d]); a->disk[d] = NULL; }

int rebuild(struct array *a, int d)
{
    a->disk[d] = calloc((size_t)a->blocks_per_disk, BLK);
    unsigned char buf[BLK], tmp[BLK];
    for (int b = 0; b < a->blocks_per_disk; b++) {
        if (a->level == RAID1) {
            int src = -1;
            for (int o = 0; o < a->ndisks; o++) if (o != d && a->disk[o]) { src = o; break; }
            if (src < 0) return -1;
            pread_(a, src, b, buf);
        } else if (a->level == RAID5) {
            memset(buf, 0, BLK);
            for (int o = 0; o < a->ndisks; o++) {
                if (o == d) continue;
                if (!a->disk[o]) return -1;
                pread_(a, o, b, tmp);
                xor_into(buf, tmp);
            }
        } else {
            return -1;                                              /* RAID0: nothing to rebuild from */
        }
        pwrite_(a, d, b, buf);
    }
    return 0;
}
