/*
 * test_paging — the MMU's rules on a simulated x86-64, then the real kernel through /proc/self/pagemap:
 *   address decomposition; translations and offsets; not-present, protection, user/supervisor and NX faults;
 *   2 MiB huge pages; the cost of page tables for sparse vs dense mappings; TLB hits, misses and huge-page reach;
 *   stale TLB entries after unmapping; and on Linux: a page is present only after it's touched.
 */
#define _GNU_SOURCE
#include <fcntl.h>
#include <stdint.h>
#include <sys/mman.h>
#include <unistd.h>
#include "check.h"
#include "pt.h"

int main(void)
{
    uint64_t va = 0x00007f123456789aull;
    CHECK(idx(va, 3) == 0xfe && idx(va, 2) == 0x48 && idx(va, 1) == 0x1a2 && idx(va, 0) == 0x167, "indices %x %x %x %x",
          idx(va, 3), idx(va, 2), idx(va, 1), idx(va, 0));

    struct machine m;
    machine_init(&m, 4096, 64);
    uint64_t f = alloc_frame(&m), pa = 0;
    map_page(&m, 0x400000, f, PTE_U);                                   /* user, read-only, executable */
    CHECK(translate(&m, 0x400abc, READ, 1, &pa) == OK && pa == f + 0xabc, "offset kept: pa 0x%lx", (unsigned long)pa);
    CHECK_EQ_INT(m.tables, 4);                                          /* PML4 + PDPT + PD + PT for one page */
    CHECK_EQ_INT(translate(&m, 0x401000, READ, 1, &pa), NOT_PRESENT);   /* next page: never mapped */
    CHECK_EQ_INT(translate(&m, 0x400000, WRITE, 1, &pa), PROTECTION);   /* read-only */
    CHECK_EQ_INT(translate(&m, 0x0000900000000000ull, READ, 1, &pa), NON_CANONICAL);

    uint64_t k = alloc_frame(&m);
    map_page(&m, 0xffff888000000000ull, k, PTE_W | PTE_NX);             /* kernel data: supervisor, no-exec */
    CHECK_EQ_INT(translate(&m, 0xffff888000000010ull, READ, 1, &pa), PROTECTION);   /* user mode: denied */
    CHECK_EQ_INT(translate(&m, 0xffff888000000010ull, READ, 0, &pa), OK);           /* kernel mode: fine */
    CHECK_EQ_INT(translate(&m, 0xffff888000000010ull, EXEC, 0, &pa), PROTECTION);   /* NX */

    /* page-table overhead: 512 contiguous pages share one PT; scattered pages each need their own tables */
    struct machine dense, sparse;
    machine_init(&dense, 4096, 64);
    machine_init(&sparse, 4096, 64);
    for (uint64_t i = 0; i < 512; i++) map_page(&dense, 0x10000000 + i * 4096, alloc_frame(&dense), PTE_U | PTE_W);
    for (uint64_t i = 0; i < 64; i++) map_page(&sparse, i << 30, alloc_frame(&sparse), PTE_U | PTE_W);   /* 1 GiB apart */
    printf("  page-table pages: 512 contiguous pages → %lu, 64 pages 1 GiB apart → %lu\n",
           (unsigned long)dense.tables, (unsigned long)sparse.tables);
    CHECK_EQ_INT(dense.tables, 4);
    CHECK_EQ_INT(sparse.tables, 1 + 1 + 64 + 64);                       /* PML4, one PDPT, a PD and a PT per GiB */

    /* TLB: touching each page once misses; re-touching hits; huge pages multiply the reach */
    for (uint64_t i = 0; i < 512; i++) translate(&dense, 0x10000000 + i * 4096, READ, 1, &pa);
    CHECK_EQ_INT(dense.misses, 512);
    dense.hits = dense.misses = 0;
    for (int pass = 0; pass < 10; pass++)
        for (uint64_t i = 0; i < 32; i++) translate(&dense, 0x10000000 + i * 4096 + 64 * pass, READ, 1, &pa);
    CHECK(dense.misses <= 32 && dense.hits >= 288, "a 32-page working set fits a 64-entry TLB (%lu misses)", (unsigned long)dense.misses);

    struct machine small, huge;
    machine_init(&small, 20000, 64);
    machine_init(&huge, 20000, 64);
    uint64_t span = 64ull << 20;                                        /* sweep 64 MiB twice */
    for (uint64_t off = 0; off < span; off += 4096) map_page(&small, 0x40000000 + off, alloc_frame(&small), PTE_U);
    for (uint64_t off = 0; off < span; off += 2 << 20) { uint64_t base = huge.next_free * 4096; huge.next_free += 512; map_huge(&huge, 0x40000000 + off, base, PTE_U); }
    for (int pass = 0; pass < 2; pass++)
        for (uint64_t off = 0; off < span; off += 4096) {
            translate(&small, 0x40000000 + off, READ, 1, &pa);
            translate(&huge, 0x40000000 + off, READ, 1, &pa);
        }
    printf("  sweeping 64 MiB twice: %lu TLB misses with 4 KiB pages, %lu with 2 MiB pages\n",
           (unsigned long)small.misses, (unsigned long)huge.misses);
    CHECK_EQ_INT(small.misses, 2 * 16384);                              /* 16384 pages ≫ 64 entries: every page misses */
    CHECK_EQ_INT(huge.misses, 32);                                      /* 32 huge pages fit in the TLB */
    CHECK(huge.walk_reads < small.walk_reads / 100, "and each huge miss walks only 3 levels");

    /* after unmapping, the TLB entry must be invalidated or the old translation keeps working */
    map_page(&m, 0x500000, alloc_frame(&m), PTE_U | PTE_W);
    CHECK_EQ_INT(translate(&m, 0x500000, READ, 1, &pa), OK);
    unmap_page(&m, 0x500000);
    CHECK_EQ_INT(translate(&m, 0x500000, READ, 1, &pa), NOT_PRESENT);

    /* the real kernel: pages are present only after first touch (bit 63 of each /proc/self/pagemap entry) */
    long ps = sysconf(_SC_PAGESIZE);
    char *mem = mmap(NULL, 2 * ps, PROT_READ | PROT_WRITE, MAP_PRIVATE | MAP_ANONYMOUS, -1, 0);
    mem[0] = 1;                                                         /* touch the first page only */
    int fd = open("/proc/self/pagemap", O_RDONLY);
    uint64_t e0 = 0, e1 = 0;
    CHECK(pread(fd, &e0, 8, ((uintptr_t)mem / ps) * 8) == 8, "read pagemap");
    CHECK(pread(fd, &e1, 8, ((uintptr_t)(mem + ps) / ps) * 8) == 8, "read pagemap");
    close(fd);
    CHECK((e0 >> 63) == 1, "touched page is present");
    CHECK((e1 >> 63) == 0, "untouched page isn't backed by any frame yet (demand paging)");

    machine_free(&m); machine_free(&dense); machine_free(&sparse); machine_free(&small); machine_free(&huge);
    return check_done();
}
