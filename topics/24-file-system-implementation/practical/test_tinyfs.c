/*
 * test_tinyfs — the file system end to end:
 *   mkfs creates a root with . and ..; nested directories and path lookup; small and large files (indirect blocks);
 *   holes read as zeros; data survives unmount/mount; unlink returns every inode and block; directories must be empty
 *   to remove; the fsck-lite check agrees with the bitmaps; and we count the block I/Os of a lookup.
 */
#include <stdlib.h>
#include <string.h>
#include "check.h"
#include "tinyfs.h"

static void count(const char *n, int i, void *a) { (void)n; (void)i; (*(int *)a)++; }

int main(void)
{
    const char *img = "/tmp/tinyfs-test.img";
    CHECK(fs_mkfs(img, 4096) == 0, "mkfs");
    struct fs fs;
    CHECK(fs_mount(&fs, img) == 0, "mount");
    int free_blocks0 = fs_free_blocks(&fs), free_inodes0 = fs_free_inodes(&fs);
    CHECK_EQ_INT(free_inodes0, NINODES - 1);                         /* the root */
    CHECK_EQ_INT(fs_lookup(&fs, "/"), ROOT);
    CHECK_EQ_INT(fs_lookup(&fs, "/."), ROOT);
    int entries = 0;
    fs_readdir(&fs, ROOT, count, &entries);
    CHECK_EQ_INT(entries, 2);                                        /* . and .. */

    /* directories and files */
    int docs = fs_create(&fs, "/docs", T_DIR);
    int notes = fs_create(&fs, "/docs/notes", T_DIR);
    int f = fs_create(&fs, "/docs/notes/todo.txt", T_FILE);
    CHECK(docs > 0 && notes > 0 && f > 0, "create nested entries");
    CHECK_EQ_INT(fs_lookup(&fs, "/docs/notes/todo.txt"), f);
    CHECK_EQ_INT(fs_lookup(&fs, "/docs/notes/.."), docs);
    CHECK(fs_create(&fs, "/docs/notes/todo.txt", T_FILE) == -1, "names are unique within a directory");
    CHECK(fs_lookup(&fs, "/docs/missing/x") == -1 && fs_lookup(&fs, "/docs/notes/todo.txt/x") == -1, "bad paths fail");

    const char *msg = "buy milk\nwrite file system\n";
    CHECK(fs_write(&fs, f, msg, strlen(msg), 0) == (ssize_t)strlen(msg), "write");
    char buf[64] = {0};
    CHECK(fs_read(&fs, f, buf, sizeof buf, 0) == (ssize_t)strlen(msg) && strcmp(buf, msg) == 0, "read back");

    /* a large file crosses from direct to indirect blocks */
    int big = fs_create(&fs, "/big.bin", T_FILE);
    size_t size = 200 * 1024;                                        /* 200 blocks: 12 direct + 188 via the indirect block */
    unsigned char *data = malloc(size), *back = malloc(size);
    for (size_t i = 0; i < size; i++) data[i] = (unsigned char)(i * 31 + 7);
    CHECK(fs_write(&fs, big, data, size, 0) == (ssize_t)size, "write 200 KiB");
    struct dinode ip;
    fs_stat(&fs, big, &ip);
    CHECK(ip.indirect != 0 && ip.size == size, "uses the indirect block");
    CHECK_EQ_INT(free_blocks0 - fs_free_blocks(&fs), 200 + 1 + 3);  /* data + indirect + dir blocks of /, /docs, /docs/notes... */
    CHECK(fs_write(&fs, big, data, 1, MAXFILE) == -1, "files are limited to 12+256 blocks");

    /* a hole: write at 100 KiB into a fresh file; the gap reads as zeros and has no blocks */
    int sparse = fs_create(&fs, "/sparse", T_FILE);
    fs_write(&fs, sparse, "end", 3, 100 * 1024);
    char hole[8];
    fs_read(&fs, sparse, hole, 8, 5000);
    CHECK(memcmp(hole, "\0\0\0\0\0\0\0\0", 8) == 0, "holes read as zeros");
    fs_stat(&fs, sparse, &ip);
    int used = 0;
    for (int i = 0; i < NDIRECT; i++) used += ip.direct[i] != 0;
    CHECK(used == 0 && ip.indirect, "only the indirect block and one data block exist");

    /* persistence: unmount, mount again, read everything back */
    fs_umount(&fs);
    CHECK(fs_mount(&fs, img) == 0, "remount");
    big = fs_lookup(&fs, "/big.bin");
    CHECK(fs_read(&fs, big, back, size, 0) == (ssize_t)size && memcmp(data, back, size) == 0, "200 KiB intact after remount");
    CHECK(fs_check(&fs), "fsck-lite: bitmaps match the blocks inodes reference");

    /* cost of a path lookup in block reads (no cache!) */
    fs.reads = 0;
    fs_lookup(&fs, "/docs/notes/todo.txt");
    printf("  looking up /docs/notes/todo.txt took %ld block reads (no cache)\n", fs.reads);
    CHECK(fs.reads >= 6, "each component needs an inode read and directory block reads");

    /* deletion returns everything */
    CHECK(fs_unlink(&fs, "/docs/notes") == -1, "non-empty directory can't be removed");
    CHECK(fs_unlink(&fs, "/docs/notes/todo.txt") == 0 && fs_unlink(&fs, "/docs/notes") == 0 && fs_unlink(&fs, "/docs") == 0, "remove tree");
    CHECK(fs_unlink(&fs, "/big.bin") == 0 && fs_unlink(&fs, "/sparse") == 0, "remove files");
    CHECK_EQ_INT(fs_free_inodes(&fs), free_inodes0);
    int leftover = free_blocks0 - fs_free_blocks(&fs);
    CHECK(leftover <= 1, "all data blocks freed (root directory may keep one grown block: %d)", leftover);
    CHECK(fs_check(&fs), "still consistent");
    CHECK(fs_unlink(&fs, "/") == -1, "the root can't be removed");

    fs_umount(&fs);
    free(data); free(back);
    remove(img);
    return check_done();
}
