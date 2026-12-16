/* tinyfs.c — every operation is reads and writes of whole blocks of the image file (counted, like disk I/O) */
#define _GNU_SOURCE
#include <fcntl.h>
#include <stdlib.h>
#include <string.h>
#include <unistd.h>
#include "tinyfs.h"

#define MAGIC 0x54494e59u                 /* "TINY" */

static void bread(struct fs *fs, uint32_t b, void *buf) { if (pread(fs->fd, buf, BS, (off_t)b * BS) != BS) memset(buf, 0, BS); fs->reads++; }
static void bwrite(struct fs *fs, uint32_t b, const void *buf) { if (pwrite(fs->fd, buf, BS, (off_t)b * BS) != BS) abort(); fs->writes++; }

/* ---- bitmaps ---- */
static int bitmap_alloc(struct fs *fs, uint32_t bmblock, uint32_t limit)
{
    uint8_t bm[BS];
    bread(fs, bmblock, bm);
    for (uint32_t i = 0; i < limit; i++)
        if (!(bm[i / 8] & (1u << (i % 8)))) { bm[i / 8] |= (uint8_t)(1u << (i % 8)); bwrite(fs, bmblock, bm); return (int)i; }
    return -1;
}
static void bitmap_free(struct fs *fs, uint32_t bmblock, uint32_t i)
{
    uint8_t bm[BS];
    bread(fs, bmblock, bm);
    bm[i / 8] &= (uint8_t)~(1u << (i % 8));
    bwrite(fs, bmblock, bm);
}
static int bitmap_count_free(struct fs *fs, uint32_t bmblock, uint32_t from, uint32_t limit)
{
    uint8_t bm[BS];
    bread(fs, bmblock, bm);
    int n = 0;
    for (uint32_t i = from; i < limit; i++) n += !(bm[i / 8] & (1u << (i % 8)));
    return n;
}

static int alloc_block(struct fs *fs)
{
    int b = bitmap_alloc(fs, fs->sb.data_bitmap, fs->sb.nblocks);
    if (b < 0) return -1;
    uint8_t zero[BS] = {0};
    bwrite(fs, (uint32_t)b, zero);        /* never hand out a block with someone else's old data */
    return b;
}

/* ---- inodes ---- */
static void iget(struct fs *fs, int inum, struct dinode *ip)
{
    uint8_t buf[BS];
    bread(fs, fs->sb.inode_start + (uint32_t)inum * sizeof *ip / BS, buf);
    memcpy(ip, buf + ((size_t)inum * sizeof *ip) % BS, sizeof *ip);
}
static void iput(struct fs *fs, int inum, const struct dinode *ip)
{
    uint8_t buf[BS];
    uint32_t b = fs->sb.inode_start + (uint32_t)inum * sizeof *ip / BS;
    bread(fs, b, buf);
    memcpy(buf + ((size_t)inum * sizeof *ip) % BS, ip, sizeof *ip);
    bwrite(fs, b, buf);
}

/* the disk block holding byte range block `fb` of the file, allocating it (and the indirect block) if asked */
static int bmap(struct fs *fs, struct dinode *ip, uint32_t fb, int alloc)
{
    if (fb < NDIRECT) {
        if (!ip->direct[fb] && alloc) { int b = alloc_block(fs); if (b < 0) return -1; ip->direct[fb] = (uint32_t)b; }
        return ip->direct[fb] ? (int)ip->direct[fb] : -1;
    }
    fb -= NDIRECT;
    if (fb >= NINDIRECT) return -1;
    if (!ip->indirect) { if (!alloc) return -1; int b = alloc_block(fs); if (b < 0) return -1; ip->indirect = (uint32_t)b; }
    uint32_t ind[NINDIRECT];
    bread(fs, ip->indirect, ind);
    if (!ind[fb] && alloc) { int b = alloc_block(fs); if (b < 0) return -1; ind[fb] = (uint32_t)b; bwrite(fs, ip->indirect, ind); }
    return ind[fb] ? (int)ind[fb] : -1;
}

/* ---- data ---- */
ssize_t fs_read(struct fs *fs, int inum, void *buf, size_t n, off_t off)
{
    struct dinode ip;
    iget(fs, inum, &ip);
    if (off >= ip.size) return 0;
    if (off + (off_t)n > ip.size) n = (size_t)(ip.size - off);
    size_t done = 0;
    uint8_t blk[BS];
    while (done < n) {
        uint32_t fb = (uint32_t)((off + (off_t)done) / BS), boff = (uint32_t)((off + (off_t)done) % BS);
        size_t chunk = BS - boff < n - done ? BS - boff : n - done;
        int b = bmap(fs, &ip, fb, 0);
        if (b < 0) memset(blk, 0, BS); else bread(fs, (uint32_t)b, blk);   /* an unallocated block is a hole: zeros */
        memcpy((uint8_t *)buf + done, blk + boff, chunk);
        done += chunk;
    }
    return (ssize_t)done;
}

ssize_t fs_write(struct fs *fs, int inum, const void *buf, size_t n, off_t off)
{
    struct dinode ip;
    iget(fs, inum, &ip);
    if (off + (off_t)n > MAXFILE) return -1;
    size_t done = 0;
    uint8_t blk[BS];
    while (done < n) {
        uint32_t fb = (uint32_t)((off + (off_t)done) / BS), boff = (uint32_t)((off + (off_t)done) % BS);
        size_t chunk = BS - boff < n - done ? BS - boff : n - done;
        int b = bmap(fs, &ip, fb, 1);
        if (b < 0) break;                                          /* disk full */
        if (chunk < BS) bread(fs, (uint32_t)b, blk);               /* partial block: read-modify-write */
        memcpy(blk + boff, (const uint8_t *)buf + done, chunk);
        bwrite(fs, (uint32_t)b, blk);
        done += chunk;
    }
    if (off + (off_t)done > ip.size) ip.size = (uint32_t)(off + (off_t)done);
    iput(fs, inum, &ip);
    return (ssize_t)done;
}

/* ---- directories ---- */
static int dir_lookup(struct fs *fs, int dir, const char *name)
{
    struct dinode ip;
    iget(fs, dir, &ip);
    struct dirent_t e;
    for (uint32_t off = 0; off < ip.size; off += sizeof e) {
        fs_read(fs, dir, &e, sizeof e, off);
        if (e.inum != UINT32_MAX && strncmp(e.name, name, NAMELEN) == 0) return (int)e.inum;
    }
    return -1;
}

static int dir_add(struct fs *fs, int dir, const char *name, int inum)
{
    struct dinode ip;
    iget(fs, dir, &ip);
    struct dirent_t e;
    uint32_t off;
    for (off = 0; off < ip.size; off += sizeof e) {               /* reuse a free slot if there is one */
        fs_read(fs, dir, &e, sizeof e, off);
        if (e.inum == UINT32_MAX) break;
    }
    memset(&e, 0, sizeof e);
    e.inum = (uint32_t)inum;
    strncpy(e.name, name, NAMELEN - 1);
    return fs_write(fs, dir, &e, sizeof e, off) == sizeof e ? 0 : -1;
}

/* split "/a/b/c" into the parent's inode and the last component */
static int parent_of(struct fs *fs, const char *path, char *last)
{
    char copy[256];
    strncpy(copy, path, sizeof copy - 1);
    copy[sizeof copy - 1] = '\0';
    char *slash = strrchr(copy, '/');
    if (!slash) return -1;
    strncpy(last, slash + 1, NAMELEN - 1);
    last[NAMELEN - 1] = '\0';
    if (slash == copy) return ROOT;
    *slash = '\0';
    return fs_lookup(fs, copy);
}

int fs_lookup(struct fs *fs, const char *path)
{
    if (path[0] != '/') return -1;
    int cur = ROOT;
    char copy[256], *save = NULL;
    strncpy(copy, path, sizeof copy - 1);
    copy[sizeof copy - 1] = '\0';
    for (char *part = strtok_r(copy, "/", &save); part; part = strtok_r(NULL, "/", &save)) {
        struct dinode ip;
        iget(fs, cur, &ip);
        if (ip.type != T_DIR) return -1;
        if ((cur = dir_lookup(fs, cur, part)) < 0) return -1;
    }
    return cur;
}

int fs_create(struct fs *fs, const char *path, int type)
{
    char name[NAMELEN];
    int parent = parent_of(fs, path, name);
    if (parent < 0 || !name[0] || dir_lookup(fs, parent, name) >= 0) return -1;
    int inum = bitmap_alloc(fs, fs->sb.inode_bitmap, fs->sb.ninodes);
    if (inum < 0) return -1;
    struct dinode ip = { .type = (uint16_t)type, .nlink = 1 };
    iput(fs, inum, &ip);
    if (type == T_DIR) { dir_add(fs, inum, ".", inum); dir_add(fs, inum, "..", parent); }
    dir_add(fs, parent, name, inum);
    return inum;
}

static void free_inode(struct fs *fs, int inum)
{
    struct dinode ip;
    iget(fs, inum, &ip);
    for (int i = 0; i < NDIRECT; i++) if (ip.direct[i]) bitmap_free(fs, fs->sb.data_bitmap, ip.direct[i]);
    if (ip.indirect) {
        uint32_t ind[NINDIRECT];
        bread(fs, ip.indirect, ind);
        for (int i = 0; i < NINDIRECT; i++) if (ind[i]) bitmap_free(fs, fs->sb.data_bitmap, ind[i]);
        bitmap_free(fs, fs->sb.data_bitmap, ip.indirect);
    }
    memset(&ip, 0, sizeof ip);
    iput(fs, inum, &ip);
    bitmap_free(fs, fs->sb.inode_bitmap, (uint32_t)inum);
}

int fs_unlink(struct fs *fs, const char *path)
{
    char name[NAMELEN];
    int parent = parent_of(fs, path, name);
    if (parent < 0) return -1;
    int inum = dir_lookup(fs, parent, name);
    if (inum < 0 || inum == ROOT) return -1;
    struct dinode ip;
    iget(fs, inum, &ip);
    if (ip.type == T_DIR) {                                           /* only "." and ".." may remain */
        struct dirent_t e;
        for (uint32_t off = 0; off < ip.size; off += sizeof e) {
            fs_read(fs, inum, &e, sizeof e, off);
            if (e.inum != UINT32_MAX && strcmp(e.name, ".") && strcmp(e.name, "..")) return -1;
        }
    }
    struct dinode pd;                                                 /* mark the directory entry free */
    iget(fs, parent, &pd);
    struct dirent_t e;
    for (uint32_t off = 0; off < pd.size; off += sizeof e) {
        fs_read(fs, parent, &e, sizeof e, off);
        if (e.inum == (uint32_t)inum && strncmp(e.name, name, NAMELEN) == 0) {
            e.inum = UINT32_MAX;
            fs_write(fs, parent, &e, sizeof e, off);
            break;
        }
    }
    free_inode(fs, inum);
    return 0;
}

int fs_stat(struct fs *fs, int inum, struct dinode *out) { iget(fs, inum, out); return out->type ? 0 : -1; }

int fs_readdir(struct fs *fs, int inum, void (*cb)(const char *, int, void *), void *arg)
{
    struct dinode ip;
    iget(fs, inum, &ip);
    if (ip.type != T_DIR) return -1;
    struct dirent_t e;
    int n = 0;
    for (uint32_t off = 0; off < ip.size; off += sizeof e) {
        fs_read(fs, inum, &e, sizeof e, off);
        if (e.inum != UINT32_MAX) { cb(e.name, (int)e.inum, arg); n++; }
    }
    return n;
}

int fs_free_blocks(struct fs *fs) { return bitmap_count_free(fs, fs->sb.data_bitmap, fs->sb.data_start, fs->sb.nblocks); }
int fs_free_inodes(struct fs *fs) { return bitmap_count_free(fs, fs->sb.inode_bitmap, 0, fs->sb.ninodes); }

/* fsck-lite: walk every allocated inode, collect the blocks it references, compare with the data bitmap */
int fs_check(struct fs *fs)
{
    uint8_t *ref = calloc(fs->sb.nblocks, 1), bm[BS];
    bread(fs, fs->sb.data_bitmap, bm);
    int ok = 1;
    for (int i = 0; i < (int)fs->sb.ninodes; i++) {
        struct dinode ip;
        iget(fs, i, &ip);
        if (!ip.type) continue;
        for (int k = 0; k < NDIRECT; k++) if (ip.direct[k]) { if (ref[ip.direct[k]]++) ok = 0; }      /* doubly used? */
        if (ip.indirect) {
            if (ref[ip.indirect]++) ok = 0;
            uint32_t ind[NINDIRECT];
            bread(fs, ip.indirect, ind);
            for (int k = 0; k < NINDIRECT; k++) if (ind[k]) { if (ref[ind[k]]++) ok = 0; }
        }
    }
    for (uint32_t b = fs->sb.data_start; b < fs->sb.nblocks; b++)
        if (!!(bm[b / 8] & (1u << (b % 8))) != !!ref[b]) ok = 0;                                         /* bitmap vs reality */
    free(ref);
    return ok;
}

int fs_mkfs(const char *image, uint32_t nblocks)
{
    if (nblocks > BS * 8) return -1;
    int fd = open(image, O_RDWR | O_CREAT | O_TRUNC, 0644);
    if (fd < 0 || ftruncate(fd, (off_t)nblocks * BS) != 0) return -1;
    struct fs fs = { .fd = fd };
    fs.sb = (struct super){ MAGIC, nblocks, NINODES, 1, 2, 3, 3 + NINODES * sizeof(struct dinode) / BS, 0 };
    uint8_t buf[BS] = {0};
    memcpy(buf, &fs.sb, sizeof fs.sb);
    bwrite(&fs, 0, buf);
    memset(buf, 0, BS);
    for (uint32_t b = 0; b < fs.sb.data_start; b++) buf[b / 8] |= (uint8_t)(1u << (b % 8));   /* metadata blocks: in use */
    bwrite(&fs, fs.sb.data_bitmap, buf);
    int root = bitmap_alloc(&fs, fs.sb.inode_bitmap, NINODES);                               /* inode 0 */
    struct dinode ip = { .type = T_DIR, .nlink = 2 };
    iput(&fs, root, &ip);
    dir_add(&fs, root, ".", root);
    dir_add(&fs, root, "..", root);
    close(fd);
    return 0;
}

int fs_mount(struct fs *fs, const char *image)
{
    memset(fs, 0, sizeof *fs);
    fs->fd = open(image, O_RDWR);
    if (fs->fd < 0) return -1;
    uint8_t buf[BS];
    bread(fs, 0, buf);
    memcpy(&fs->sb, buf, sizeof fs->sb);
    return fs->sb.magic == MAGIC ? 0 : -1;
}

void fs_umount(struct fs *fs) { close(fs->fd); }
