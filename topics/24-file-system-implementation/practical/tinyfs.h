#ifndef TINYFS_H
#define TINYFS_H

#include <stdint.h>
#include <sys/types.h>

/*
 * On-disk layout (1 KiB blocks), the "very simple file system" of OSTEP ch. 40:
 *   block 0        superblock
 *   block 1        inode bitmap (1 bit per inode)
 *   block 2        data bitmap  (1 bit per block)
 *   blocks 3..10   inode table: 128 inodes × 64 bytes
 *   blocks 11..    data blocks
 * Inodes have 12 direct block pointers and 1 single-indirect pointer (256 more): files up to 268 KiB.
 * Directories are files of 32-byte entries {inum, name[28]}.
 */
#define BS 1024
#define NINODES 128
#define NDIRECT 12
#define NINDIRECT (BS / 4)
#define MAXFILE ((NDIRECT + NINDIRECT) * BS)
#define NAMELEN 28
#define ROOT 0

enum { T_FREE = 0, T_FILE = 1, T_DIR = 2 };

struct super { uint32_t magic, nblocks, ninodes, inode_bitmap, data_bitmap, inode_start, data_start, pad; };
struct dinode { uint16_t type, nlink; uint32_t size; uint32_t direct[NDIRECT]; uint32_t indirect; uint32_t pad; };
struct dirent_t { uint32_t inum; char name[NAMELEN]; };

struct fs { int fd; struct super sb; long reads, writes; };

int fs_mkfs(const char *image, uint32_t nblocks);
int fs_mount(struct fs *fs, const char *image);
void fs_umount(struct fs *fs);
int fs_lookup(struct fs *fs, const char *path);                       /* inode number, or -1 */
int fs_create(struct fs *fs, const char *path, int type);             /* new inode number, or -1 */
ssize_t fs_write(struct fs *fs, int inum, const void *buf, size_t n, off_t off);
ssize_t fs_read(struct fs *fs, int inum, void *buf, size_t n, off_t off);
int fs_unlink(struct fs *fs, const char *path);                       /* files, or empty directories */
int fs_stat(struct fs *fs, int inum, struct dinode *out);
int fs_readdir(struct fs *fs, int inum, void (*cb)(const char *name, int inum, void *arg), void *arg);
int fs_free_blocks(struct fs *fs);
int fs_free_inodes(struct fs *fs);
int fs_check(struct fs *fs);                                          /* fsck-lite: 1 if bitmaps match reachable blocks */

#endif
