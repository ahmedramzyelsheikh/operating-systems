/*
 * test_syscalls — the system-call contract, checked:
 *   - libc wrapper, syscall() and the raw instruction reach the same kernel code;
 *   - the raw kernel ABI returns -errno; libc converts it to -1 and sets errno;
 *   - the vDSO is mapped into every process (its address is in the auxiliary vector).
 */
#define _GNU_SOURCE
#include <errno.h>
#include <fcntl.h>
#include <string.h>
#include <sys/auxv.h>
#include <unistd.h>
#include "check.h"
#include "rawsys.h"

int main(void)
{
    /* the same call, three ways */
    long a = getpid();
    long b = syscall(SYS_getpid);
    long c = raw_syscall3(SYS_getpid, 0, 0, 0);
    CHECK(a == b && b == c, "getpid: libc %ld, syscall() %ld, raw %ld", a, b, c);

    /* writing to /dev/null returns the byte count */
    int fd = open("/dev/null", O_WRONLY);
    CHECK(fd >= 0, "open /dev/null");
    CHECK_EQ_INT(raw_syscall3(SYS_write, fd, (long)"hello", 5), 5);
    close(fd);

    /* errors: the kernel returns -EBADF; libc returns -1 and sets errno */
    long raw = raw_syscall3(SYS_write, 9999, (long)"x", 1);
    CHECK_EQ_INT(raw, -EBADF);
    errno = 0;
    long viaLibc = write(9999, "x", 1);
    CHECK(viaLibc == -1 && errno == EBADF, "libc write: ret %ld errno %d (%s)", viaLibc, errno, strerror(errno));

    /* the kernel maps the vDSO into every process and tells it where via the auxiliary vector */
    unsigned long vdso = getauxval(AT_SYSINFO_EHDR);
    CHECK(vdso != 0, "AT_SYSINFO_EHDR should point at the vDSO's ELF header");
    CHECK(vdso && memcmp((void *)vdso, "\177ELF", 4) == 0, "the vDSO is an ELF image");

    return check_done();
}
