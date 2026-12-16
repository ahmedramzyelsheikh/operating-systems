/*
 * test_elf — the life of a binary, checked:
 *   our own executable is a PIE (ET_DYN) with an interpreter and NEEDED libc; the static build has neither;
 *   dlopen/dlsym load a library at run time and call into it; dl_iterate_phdr lists every object in our address space;
 *   LD_PRELOAD makes the dynamic linker bind getpid() to a different library.
 */
#define _GNU_SOURCE
#include <dlfcn.h>
#include <link.h>
#include <stdlib.h>
#include "check.h"
#include "elf.h"

static int saw_libc, objects;
static int each_object(struct dl_phdr_info *info, size_t size, void *arg)
{
    (void)size; (void)arg;
    objects++;
    if (strstr(info->dlpi_name, "libc.so")) saw_libc = 1;
    return 0;
}

int main(void)
{
    struct elf_file self, stat_bin, dyn_bin;
    CHECK(elf_open("/proc/self/exe", &self) == 0, "parse our own executable");
    CHECK_EQ_INT(self.eh->e_type, ET_DYN);                       /* position-independent executable */
    const char *interp = elf_interp(&self);
    CHECK(interp && strstr(interp, "ld-linux"), "interpreter: %s", interp ? interp : "none");
    const char *needed[16];
    int n = elf_needed(&self, needed, 16), has_libc = 0;
    for (int i = 0; i < n; i++) if (strstr(needed[i], "libc.so")) has_libc = 1;
    CHECK(has_libc, "NEEDED includes libc");
    CHECK(elf_find_section(&self, ".plt") || elf_find_section(&self, ".plt.sec"), "calls to libc go through the PLT");
    CHECK(elf_find_section(&self, ".text") != NULL, ".text exists");

    CHECK(elf_open("bin/hello_static", &stat_bin) == 0 && elf_open("bin/hello_dynamic", &dyn_bin) == 0, "parse both builds");
    CHECK(elf_interp(&stat_bin) == NULL && elf_needed(&stat_bin, needed, 16) == 0, "static: no interpreter, no NEEDED");
    CHECK(elf_interp(&dyn_bin) != NULL, "dynamic: needs ld.so");
    printf("  hello: static binary %zu KiB, dynamic %zu KiB\n", stat_bin.size / 1024, dyn_bin.size / 1024);
    CHECK(stat_bin.size > 10 * dyn_bin.size, "the static build carries its copy of libc");

    /* run-time loading */
    void *h = dlopen("./bin/libgreet.so", RTLD_NOW);
    CHECK(h != NULL, "dlopen: %s", h ? "" : dlerror());
    if (h) {
        int (*greet)(const char *, char *, int) = (int (*)(const char *, char *, int))dlsym(h, "greet");
        int *calls = (int *)dlsym(h, "greet_calls");
        char out[64];
        CHECK(greet && greet("student", out, sizeof out) > 0 && strcmp(out, "hello, student, from a shared library") == 0, "call via dlsym");
        CHECK(calls && *calls == 1, "the library's data lives in our address space");
        dl_iterate_phdr(each_object, NULL);
        printf("  %d objects mapped (executable, vDSO, libc, ld.so, libgreet ...)\n", objects);
        CHECK(saw_libc && objects >= 4, "dl_iterate_phdr sees libc among %d objects", objects);
        dlclose(h);
    }
    CHECK(dlopen("./bin/no-such-lib.so", RTLD_NOW) == NULL, "missing libraries fail cleanly: %s", dlerror());

    /* interposition: same binary, different binding */
    FILE *p = popen("LD_PRELOAD=./bin/libfakepid.so ./bin/whoami", "r");
    char line[32] = {0};
    CHECK(p && fgets(line, sizeof line, p) && atoi(line) == 4242, "LD_PRELOAD rebinds getpid: '%s'", line);
    if (p) pclose(p);
    p = popen("./bin/whoami", "r");
    memset(line, 0, sizeof line);
    CHECK(p && fgets(line, sizeof line, p) && atoi(line) != 4242, "without it, the real pid");
    if (p) pclose(p);
    return check_done();
}
