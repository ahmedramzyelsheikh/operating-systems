/*
 * tfs — use a TinyFs image from the shell:
 *   tfs disk.img mkfs                 tfs disk.img mkdir /docs
 *   tfs disk.img put notes.txt /docs/notes.txt
 *   tfs disk.img ls /docs             tfs disk.img cat /docs/notes.txt     tfs disk.img df
 */
#include <stdio.h>
#include <string.h>
#include "tinyfs.h"

static void show(const char *name, int inum, void *arg)
{
    struct fs *fs = arg;
    struct dinode ip;
    fs_stat(fs, inum, &ip);
    printf("%4d %s %7u %s\n", inum, ip.type == T_DIR ? "d" : "-", ip.size, name);
}

int main(int argc, char **argv)
{
    if (argc < 3) { fprintf(stderr, "usage: tfs IMAGE mkfs|mkdir|put|ls|cat|rm|df ...\n"); return 2; }
    const char *img = argv[1], *cmd = argv[2];
    if (!strcmp(cmd, "mkfs")) return fs_mkfs(img, 4096) ? 1 : 0;
    struct fs fs;
    if (fs_mount(&fs, img)) { fprintf(stderr, "not a TinyFs image\n"); return 1; }
    int rc = 0;
    if (!strcmp(cmd, "mkdir") && argc > 3) rc = fs_create(&fs, argv[3], T_DIR) < 0;
    else if (!strcmp(cmd, "ls")) rc = fs_readdir(&fs, fs_lookup(&fs, argc > 3 ? argv[3] : "/"), show, &fs) < 0;
    else if (!strcmp(cmd, "rm") && argc > 3) rc = fs_unlink(&fs, argv[3]);
    else if (!strcmp(cmd, "df")) printf("free blocks %d, free inodes %d, consistent: %s\n", fs_free_blocks(&fs), fs_free_inodes(&fs), fs_check(&fs) ? "yes" : "NO");
    else if (!strcmp(cmd, "cat") && argc > 3) {
        int inum = fs_lookup(&fs, argv[3]);
        char buf[BS];
        ssize_t n;
        for (off_t off = 0; inum >= 0 && (n = fs_read(&fs, inum, buf, sizeof buf, off)) > 0; off += n) fwrite(buf, 1, (size_t)n, stdout);
        rc = inum < 0;
    } else if (!strcmp(cmd, "put") && argc > 4) {
        FILE *in = fopen(argv[3], "rb");
        int inum = in ? fs_create(&fs, argv[4], T_FILE) : -1;
        char buf[BS];
        size_t n;
        off_t off = 0;
        while (inum >= 0 && (n = fread(buf, 1, sizeof buf, in)) > 0) { fs_write(&fs, inum, buf, n, off); off += (off_t)n; }
        if (in) fclose(in);
        rc = inum < 0;
    } else { fprintf(stderr, "bad command\n"); rc = 2; }
    fs_umount(&fs);
    return rc;
}
