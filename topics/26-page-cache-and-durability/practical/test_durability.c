/*
 * test_durability — the page cache and the path to stable storage:
 *   written data sits in the page cache; after fsync, POSIX_FADV_DONTNEED can drop it, and a read brings it back;
 *   O_DIRECT bypasses the cache and demands aligned buffers, offsets and sizes;
 *   replacing a file by write-temp + fsync + rename is atomic for readers; rewriting it in place is not.
 */
#define _GNU_SOURCE
#include <errno.h>
#include <limits.h>
#include <pthread.h>
#include <stdatomic.h>
#include <stdio.h>
#include <string.h>
#include "cache.h"
#include "check.h"

static char dir[PATH_MAX];

/* the safe way to replace a file: readers see the old or the new version, and after return it's durable */
static int atomic_replace(const char *path, const char *data, size_t n)
{
    char tmp[PATH_MAX + 32];
    snprintf(tmp, sizeof tmp, "%s.tmp", path);
    int fd = open(tmp, O_WRONLY | O_CREAT | O_TRUNC, 0644);
    if (fd < 0 || write(fd, data, n) != (ssize_t)n || fsync(fd) != 0) return -1;
    close(fd);
    if (rename(tmp, path) != 0) return -1;
    int dfd = open(dir, O_RDONLY | O_DIRECTORY);
    int rc = fsync(dfd);                                  /* make the rename itself durable */
    close(dfd);
    return rc;
}

static int inplace_replace(const char *path, const char *data, size_t n)
{
    int fd = open(path, O_WRONLY | O_CREAT | O_TRUNC, 0644);
    if (fd < 0) return -1;
    for (size_t off = 0; off < n; off += 512)             /* written in pieces, as a program writing records would */
        if (write(fd, data + off, n - off < 512 ? n - off : 512) < 0) return -1;
    close(fd);
    return 0;
}

#define VSZ 8192
static char target[PATH_MAX + 16];
static atomic_int stop, torn;
static int use_atomic;

static void version(char *buf, int v) { for (int i = 0; i < VSZ; i++) buf[i] = (char)('A' + v % 26); }

static void *writer(void *arg)
{
    (void)arg;
    static char buf[VSZ];
    for (int v = 1; v <= 300; v++) {
        version(buf, v);
        if (use_atomic) atomic_replace(target, buf, VSZ); else inplace_replace(target, buf, VSZ);
    }
    atomic_store(&stop, 1);
    return NULL;
}

static void *reader(void *arg)
{
    (void)arg;
    static char buf[VSZ];
    while (!atomic_load(&stop)) {
        int fd = open(target, O_RDONLY);
        if (fd < 0) { atomic_fetch_add(&torn, 1); continue; }           /* a moment with no file at all */
        ssize_t n = read(fd, buf, VSZ);
        close(fd);
        int bad = n != VSZ;
        for (ssize_t i = 1; !bad && i < n; i++) if (buf[i] != buf[0]) bad = 1;
        if (bad) atomic_fetch_add(&torn, 1);                             /* empty, short, or a mix of versions */
    }
    return NULL;
}

static int race(int atomic)
{
    static char buf[VSZ];
    version(buf, 0);
    atomic_replace(target, buf, VSZ);
    atomic_store(&stop, 0);
    atomic_store(&torn, 0);
    use_atomic = atomic;
    pthread_t w, r;
    pthread_create(&r, NULL, reader, NULL);
    pthread_create(&w, NULL, writer, NULL);
    pthread_join(w, NULL);
    pthread_join(r, NULL);
    return atomic_load(&torn);
}

int main(void)
{
    /* use a real disk file system ($HOME), not tmpfs, so O_DIRECT and writeback behave as on a server */
    const char *home = getenv("HOME");
    snprintf(dir, sizeof dir, "%s/.durability-lab-XXXXXX", home && *home ? home : "/tmp");
    CHECK(mkdtemp(dir) != NULL, "mkdtemp in %s", dir);

    /* the page cache */
    char path[PATH_MAX + 16];
    snprintf(path, sizeof path, "%s/data.bin", dir);
    int fd = open(path, O_RDWR | O_CREAT | O_TRUNC, 0644);
    static char block[1 << 20];
    memset(block, 'x', sizeof block);
    for (int i = 0; i < 8; i++) CHECK(write(fd, block, sizeof block) == sizeof block, "write 1 MiB");
    long total = 0, res = resident_pages(fd, &total);
    printf("  just written: %ld/%ld pages in the page cache\n", res, total);
    CHECK(res == total, "freshly written data is cached (and dirty)");
    CHECK(fsync(fd) == 0, "fsync: dirty pages written to the device");
    posix_fadvise(fd, 0, 0, POSIX_FADV_DONTNEED);                       /* clean pages can now be dropped */
    res = resident_pages(fd, &total);
    printf("  after fsync + POSIX_FADV_DONTNEED: %ld/%ld cached\n", res, total);
    CHECK(res < total / 4, "the kernel dropped the clean pages");
    CHECK(pread(fd, block, 4096, 4 << 20) == 4096, "read one page back");
    res = resident_pages(fd, &total);
    CHECK(res >= 1, "reading brings pages back in (with readahead, usually more than one: %ld)", res);
    close(fd);

    /* O_DIRECT: no page cache, so the device's alignment rules apply to the buffer, offset and length */
    fd = open(path, O_RDONLY | O_DIRECT);
    if (fd < 0) {
        printf("  (O_DIRECT not supported on this file system: %s)\n", strerror(errno));
    } else {
        char *aligned = aligned_alloc(4096, 8192);
        errno = 0;
        ssize_t bad = pread(fd, aligned + 1, 4096, 0);                  /* misaligned buffer */
        CHECK(bad == -1 && errno == EINVAL, "misaligned O_DIRECT buffer → EINVAL (got %zd, %s)", bad, strerror(errno));
        CHECK(pread(fd, aligned, 4096, 0) == 4096, "aligned buffer, offset and size work");
        free(aligned);
        close(fd);
    }

    /* atomic replace vs rewriting in place, with a concurrent reader */
    snprintf(target, sizeof target, "%s/config", dir);
    int torn_inplace = race(0), torn_atomic = race(1);
    printf("  concurrent reader saw %d torn/empty versions with in-place rewrites, %d with rename\n", torn_inplace, torn_atomic);
    CHECK_EQ_INT(torn_atomic, 0);

    char cmd[PATH_MAX + 16];
    snprintf(cmd, sizeof cmd, "rm -rf %s", dir);
    if (system(cmd) != 0) {}
    return check_done();
}
