/* walk — decompose an address and translate it through freshly built page tables */
#include <inttypes.h>
#include <stdio.h>
#include <stdlib.h>
#include "pt.h"

int main(int argc, char **argv)
{
    uint64_t va = argc > 1 ? strtoull(argv[1], NULL, 0) : 0x00007f123456789aull;
    printf("virtual address 0x%016" PRIx64 "\n", va);
    printf("  PML4 index %3u | PDPT index %3u | PD index %3u | PT index %3u | offset 0x%03" PRIx64 "\n",
           idx(va, 3), idx(va, 2), idx(va, 1), idx(va, 0), va & 0xfff);
    struct machine m;
    machine_init(&m, 64, 16);
    uint64_t frame = alloc_frame(&m);
    map_page(&m, va, frame, PTE_W | PTE_U);
    uint64_t pa;
    translate(&m, va, READ, 1, &pa);
    printf("mapped to frame 0x%" PRIx64 " → physical 0x%" PRIx64 "; %" PRIu64 " page-table pages for one mapping\n", frame, pa, m.tables);
    machine_free(&m);
    return 0;
}
