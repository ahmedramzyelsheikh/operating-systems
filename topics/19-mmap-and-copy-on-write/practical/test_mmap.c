/*
 * test_mmap — what mmap promises, checked on the real kernel:
 *   MAP_SHARED file mappings write through to the file (seen by read()); MAP_PRIVATE ones are copy-on-write;
 *   shared anonymous memory survives fork as SHARED; after fork, private pages are shared until written, then each
 *   write costs one copy-on-write fault; mprotect turns writes into SIGSEGV; touching a mapping past EOF is SIGBUS;
 *   memfd + seals make an anonymous file that can be frozen read-only.
 */
#define _GNU_SOURCE
#include <fcntl.h>
#include <setjmp.h>
#include <signal.h>
#include <string.h>
#include <sys/mman.h>
#include <sys/resource.h>
#include <sys/wait.h>
#include <unistd.h>
#include "check.h"

static long minflt(void) { struct rusage u; getrusage(RUSAGE_SELF, &u); return u.ru_minflt; }
static sigjmp_buf env;
static volatile sig_atomic_t last_sig;
static void on_sig(int s) { last_sig = s; siglongjmp(env, 1); }

static int tmpfile_with(const char *content, char *path)
{
    strcpy(path, "/tmp/mmaplab-XXXXXX");
    int fd = mkstemp(path);
    if (fd >= 0 && write(fd, content, strlen(content)) < 0) return -1;
    return fd;
}

int main(void)
{
    long ps = sysconf(_SC_PAGESIZE);
    char path[64], buf[64];

    /* MAP_SHARED: stores go to the page cache page that IS the file */
    static int fd;                                  /* static: survives the siglongjmp below */
    static char *m, *ro;
    fd = tmpfile_with("hello, file", path);
    m = mmap(NULL, ps, PROT_READ | PROT_WRITE, MAP_SHARED, fd, 0);
    CHECK(memcmp(m, "hello, file", 11) == 0, "the mapping shows the file's bytes");
    memcpy(m, "HELLO", 5);
    CHECK(pread(fd, buf, 11, 0) == 11 && memcmp(buf, "HELLO, file", 11) == 0, "read() sees the store at once (same page)");
    CHECK(msync(m, ps, MS_SYNC) == 0, "msync flushes it to disk");
    munmap(m, ps);

    /* MAP_PRIVATE: the first write copies the page; the file is untouched */
    m = mmap(NULL, ps, PROT_READ | PROT_WRITE, MAP_PRIVATE, fd, 0);
    memcpy(m, "PRIVATE", 7);
    CHECK(pread(fd, buf, 11, 0) == 11 && memcmp(buf, "HELLO, file", 11) == 0, "private writes never reach the file");
    CHECK(memcmp(m, "PRIVATE", 7) == 0, "but this process sees its private copy");
    munmap(m, ps);

    /* SIGBUS: the mapping is 2 pages, the file 1 page; the second page has no file data behind it */
    struct sigaction sa;
    memset(&sa, 0, sizeof sa);
    sa.sa_handler = on_sig;
    sigaction(SIGBUS, &sa, NULL);
    sigaction(SIGSEGV, &sa, NULL);
    m = mmap(NULL, 2 * ps, PROT_READ, MAP_SHARED, fd, 0);
    last_sig = 0;
    if (sigsetjmp(env, 1) == 0) { volatile char c = m[ps + 10]; (void)c; }
    CHECK(last_sig == SIGBUS, "access past end of file: SIGBUS (got %d)", (int)last_sig);
    munmap(m, 2 * ps);
    close(fd);
    unlink(path);

    /* mprotect: write to a read-only page faults with SIGSEGV */
    ro = mmap(NULL, ps, PROT_READ | PROT_WRITE, MAP_PRIVATE | MAP_ANONYMOUS, -1, 0);
    ro[0] = 1;
    mprotect(ro, ps, PROT_READ);
    last_sig = 0;
    if (sigsetjmp(env, 1) == 0) ro[0] = 2;
    CHECK(last_sig == SIGSEGV && ro[0] == 1, "write to PROT_READ page: SIGSEGV");
    munmap(ro, ps);

    /* shared anonymous memory: the same frames in parent and child */
    int *shared = mmap(NULL, ps, PROT_READ | PROT_WRITE, MAP_SHARED | MAP_ANONYMOUS, -1, 0);
    *shared = 0;
    if (fork() == 0) { *shared = 1234; _exit(0); }
    wait(NULL);
    CHECK_EQ_INT(*shared, 1234);

    /* copy-on-write after fork: reads are free, each first write to a page costs one fault (a copy) */
    int pages = 1000;
    char *heap = mmap(NULL, (size_t)pages * ps, PROT_READ | PROT_WRITE, MAP_PRIVATE | MAP_ANONYMOUS, -1, 0);
    madvise(heap, (size_t)pages * ps, MADV_NOHUGEPAGE);
    for (int i = 0; i < pages; i++) heap[(long)i * ps] = 7;     /* populate in the parent */
    int p[2];
    CHECK(pipe(p) == 0, "pipe");
    if (fork() == 0) {
        long f0 = minflt(), sum = 0;
        for (int i = 0; i < pages; i++) sum += heap[(long)i * ps];      /* read: still shared, mapped read-only */
        long reads = minflt() - f0;
        f0 = minflt();
        for (int i = 0; i < pages; i++) heap[(long)i * ps] = 9;         /* write: copy each page */
        long writes = minflt() - f0;
        long r[3] = { reads, writes, sum };
        if (write(p[1], r, sizeof r) < 0) _exit(1);
        _exit(0);
    }
    long r[3] = {0};
    CHECK(read(p[0], r, sizeof r) == sizeof r, "read child report");
    wait(NULL);
    printf("  child after fork: %ld faults reading 1000 shared pages, %ld faults writing them (COW copies)\n", r[0], r[1]);
    CHECK(r[0] < 50, "reading shared pages needs no copies (%ld faults)", r[0]);
    CHECK(r[1] >= pages * 9 / 10, "each first write is a copy-on-write fault (%ld)", r[1]);
    CHECK_EQ_INT(r[2], 7L * pages);
    CHECK(heap[0] == 7, "the parent still sees its own values");

    /* memfd + seals: an anonymous file, shareable by fd, that can be made immutable */
    int mfd = memfd_create("lab", MFD_ALLOW_SEALING);
    CHECK(mfd >= 0, "memfd_create");
    CHECK(ftruncate(mfd, ps) == 0, "ftruncate");
    char *mm = mmap(NULL, ps, PROT_READ | PROT_WRITE, MAP_SHARED, mfd, 0);
    strcpy(mm, "frozen soon");
    munmap(mm, ps);                                             /* writable mappings must be gone before F_SEAL_WRITE */
    CHECK(fcntl(mfd, F_ADD_SEALS, F_SEAL_WRITE | F_SEAL_SHRINK | F_SEAL_GROW) == 0, "seal the memfd");
    CHECK(mmap(NULL, ps, PROT_READ | PROT_WRITE, MAP_SHARED, mfd, 0) == MAP_FAILED, "no writable mapping after sealing");
    CHECK(write(mfd, "x", 1) == -1, "write() refused too");
    CHECK(ftruncate(mfd, 0) == -1, "and it can't be shrunk under a reader (no SIGBUS attacks)");
    char *rd = mmap(NULL, ps, PROT_READ, MAP_SHARED, mfd, 0);
    CHECK(rd != MAP_FAILED && strcmp(rd, "frozen soon") == 0, "read-only mappings still work");
    close(mfd);
    return check_done();
}
