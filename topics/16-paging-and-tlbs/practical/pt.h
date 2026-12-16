#ifndef PT_H
#define PT_H

#include <stdint.h>

/* Page-table entry bits, as on x86-64 */
#define PTE_P   (1ull << 0)    /* present */
#define PTE_W   (1ull << 1)    /* writable */
#define PTE_U   (1ull << 2)    /* user-accessible */
#define PTE_A   (1ull << 5)    /* accessed (set by the "MMU") */
#define PTE_D   (1ull << 6)    /* dirty */
#define PTE_PS  (1ull << 7)    /* huge page (in a PD entry: 2 MiB) */
#define PTE_NX  (1ull << 63)   /* no-execute */
#define ADDR_MASK 0x000ffffffffff000ull

enum access { READ, WRITE, EXEC };
enum fault { OK = 0, NOT_PRESENT, PROTECTION, NON_CANONICAL };

struct machine {
    uint8_t *phys;             /* simulated physical memory */
    uint64_t frames, next_free;
    uint64_t cr3;              /* physical address of the top-level table (PML4) */
    uint64_t tables;           /* page-table pages allocated so far */
    /* a small fully-associative TLB with LRU replacement */
    struct { uint64_t vpn, pfn, flags, last_use; int valid, huge; } tlb[64];
    int tlb_size;
    uint64_t tick, hits, misses, walk_reads;
};

void machine_init(struct machine *m, uint64_t frames, int tlb_size);
void machine_free(struct machine *m);
uint64_t alloc_frame(struct machine *m);                       /* zeroed 4 KiB frame, returns its physical address */
void map_page(struct machine *m, uint64_t va, uint64_t pa, uint64_t flags);        /* 4 KiB */
void map_huge(struct machine *m, uint64_t va, uint64_t pa, uint64_t flags);        /* 2 MiB */
void unmap_page(struct machine *m, uint64_t va);                                   /* and invalidate the TLB entry */
enum fault translate(struct machine *m, uint64_t va, enum access a, int user, uint64_t *pa);
void tlb_flush(struct machine *m);

/* indices of the four levels and the offset, for teaching */
static inline unsigned idx(uint64_t va, int level) { return (unsigned)((va >> (12 + 9 * level)) & 0x1ff); }

#endif
