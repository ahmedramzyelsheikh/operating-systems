/*
 * test_fs — the semantics of names, inodes and descriptors:
 *   a hard link is another name for the same inode (link count); a symlink is a file holding a path (it can dangle);
 *   unlink removes a name, and the data lives on while a descriptor is open; rename atomically replaces a name;
 *   holes in sparse files take no disk blocks; umask shapes permissions; dup() shares an offset, open() doesn't;
 *   O_APPEND makes every write go to the end.
 */
#define _GNU_SOURCE
#include <errno.h>
#include <fcntl.h>
#include <limits.h>
#include <stdlib.h>
#include <string.h>
#include <sys/stat.h>
#include <unistd.h>
#include "check.h"
#include "mode.h"

static char dir[] = "/tmp/fslab-XXXXXX";
static char path_buf[PATH_MAX];
static const char *P(const char *name) { snprintf(path_buf, sizeof path_buf, "%s/%s", dir, name); return path_buf; }

static void put(const char *name, const char *text)
{
    int fd = open(P(name), O_WRONLY | O_CREAT | O_TRUNC, 0644);
    if (fd < 0 || write(fd, text, strlen(text)) < 0) perror("put");
    close(fd);
}

int main(void)
{
    CHECK(mkdtemp(dir) != NULL, "mkdtemp");
    char a[PATH_MAX], b[PATH_MAX];
    struct stat s1, s2;

    /* hard links: two names, one inode */
    put("orig", "data");
    snprintf(a, sizeof a, "%s/orig", dir);
    snprintf(b, sizeof b, "%s/hard", dir);
    CHECK(link(a, b) == 0, "link");
    stat(a, &s1); stat(b, &s2);
    CHECK(s1.st_ino == s2.st_ino, "same inode number");
    CHECK_EQ_INT(s1.st_nlink, 2);
    unlink(a);
    stat(b, &s2);
    CHECK_EQ_INT(s2.st_nlink, 1);                             /* the data survives under the other name */

    /* symlinks: a small file containing a path */
    snprintf(a, sizeof a, "%s/sym", dir);
    CHECK(symlink("hard", a) == 0, "symlink");
    char target[64] = {0};
    CHECK(readlink(a, target, sizeof target - 1) == 4 && strcmp(target, "hard") == 0, "readlink → '%s'", target);
    lstat(a, &s1);
    CHECK(S_ISLNK(s1.st_mode), "lstat sees the link itself");
    stat(a, &s1);
    CHECK(S_ISREG(s1.st_mode) && s1.st_ino == s2.st_ino, "stat follows it to the target");
    unlink(b);
    CHECK(stat(a, &s1) == -1 && errno == ENOENT, "removing the target leaves a dangling symlink");
    CHECK(lstat(a, &s1) == 0, "...which still exists as a link");

    /* unlink while open: the name goes, the inode stays until the last descriptor closes */
    put("tmpdata", "still here");
    int fd = open(P("tmpdata"), O_RDONLY);
    unlink(P("tmpdata"));
    CHECK(access(P("tmpdata"), F_OK) == -1, "the name is gone");
    char buf[32] = {0};
    CHECK(read(fd, buf, sizeof buf - 1) == 10 && strcmp(buf, "still here") == 0, "but the data is readable: '%s'", buf);
    fstat(fd, &s1);
    CHECK_EQ_INT(s1.st_nlink, 0);                             /* an inode with no names */
    close(fd);

    /* rename: atomically replace a file (readers see the old or the new content, never a mix) */
    put("config", "old");
    put("config.tmp", "new");
    snprintf(a, sizeof a, "%s/config.tmp", dir);
    snprintf(b, sizeof b, "%s/config", dir);
    int old_reader = open(b, O_RDONLY);
    CHECK(rename(a, b) == 0, "rename over an existing file");
    memset(buf, 0, sizeof buf);
    fd = open(b, O_RDONLY);
    CHECK(read(fd, buf, 3) == 3 && strcmp(buf, "new") == 0, "new opens see the new file");
    close(fd);
    memset(buf, 0, sizeof buf);
    CHECK(read(old_reader, buf, 3) == 3 && strcmp(buf, "old") == 0, "an already-open descriptor keeps the old inode");
    close(old_reader);

    /* sparse files: a 100 MiB file with 1 byte written at the end */
    fd = open(P("sparse"), O_RDWR | O_CREAT | O_TRUNC, 0644);
    CHECK(pwrite(fd, "x", 1, 100L << 20) == 1, "pwrite far past EOF");
    fstat(fd, &s1);
    printf("  sparse file: size %lld bytes, %lld bytes allocated on disk\n", (long long)s1.st_size, (long long)s1.st_blocks * 512);
    CHECK(s1.st_size == (100L << 20) + 1, "logical size includes the hole");
    CHECK(s1.st_blocks * 512 < (1L << 20), "the hole occupies no blocks");
    CHECK(pread(fd, buf, 4, 4096) == 4 && memcmp(buf, "\0\0\0\0", 4) == 0, "holes read as zeros");
    off_t data = lseek(fd, 0, SEEK_DATA);
    CHECK(data >= (100L << 20) - 4096 || data == 0, "SEEK_DATA skips the hole (to %lld)", (long long)data);
    close(fd);

    /* permissions: umask removes bits from the mode passed to open */
    mode_t old = umask(027);
    fd = open(P("private"), O_WRONLY | O_CREAT, 0666);
    fstat(fd, &s1);
    char ms[11];
    mode_string(s1.st_mode, ms);
    CHECK(strcmp(ms, "-rw-r-----") == 0, "0666 & ~027 = 0640: %s", ms);
    close(fd);
    umask(old);
    mode_string(S_IFDIR | S_ISVTX | 0777, ms);
    CHECK(strcmp(ms, "drwxrwxrwt") == 0, "sticky directory like /tmp: %s", ms);
    mode_string(S_IFREG | S_ISUID | 0755, ms);
    CHECK(strcmp(ms, "-rwsr-xr-x") == 0, "setuid program like passwd: %s", ms);

    /* descriptors: dup shares the open file description (and its offset); a second open() doesn't */
    put("offsets", "abcdef");
    int f1 = open(P("offsets"), O_RDONLY), f2 = dup(f1), f3 = open(P("offsets"), O_RDONLY);
    char c;
    CHECK(read(f1, &c, 1) == 1 && c == 'a', "f1 reads a");
    CHECK(read(f2, &c, 1) == 1 && c == 'b', "the dup continues at the shared offset: b");
    CHECK(read(f3, &c, 1) == 1 && c == 'a', "a separate open has its own offset: a");
    close(f1); close(f2); close(f3);

    /* O_APPEND: writes always land at the end, even after seeking */
    fd = open(P("log"), O_WRONLY | O_CREAT | O_APPEND, 0644);
    CHECK(write(fd, "one\n", 4) == 4, "write");
    lseek(fd, 0, SEEK_SET);
    CHECK(write(fd, "two\n", 4) == 4, "write");
    close(fd);
    fd = open(P("log"), O_RDONLY);
    memset(buf, 0, sizeof buf);
    CHECK(read(fd, buf, sizeof buf - 1) == 8 && strcmp(buf, "one\ntwo\n") == 0, "O_APPEND ignored the seek: '%s'", buf);
    close(fd);

    char cmd[PATH_MAX + 16];
    snprintf(cmd, sizeof cmd, "rm -rf %s", dir);
    if (system(cmd) != 0) {}
    return check_done();
}
