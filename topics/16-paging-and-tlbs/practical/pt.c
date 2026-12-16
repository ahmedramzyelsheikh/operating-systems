/*
 * pt.c — what the MMU and the kernel do with page tables, in software.
 *
 * A 48-bit virtual address splits into 9 + 9 + 9 + 9 bits of table indices (PML4, PDPT, PD, PT) and a 12-bit offset.
 * Each table is one 4 KiB page holding 512 eight-byte entries. Translation walks four levels (three for a 2 MiB huge
 * page, which stops at the PD); the TLB caches finished translations so most accesses skip the walk entirely.
 */
#include <stdlib.h>
#include <string.h>
#include "pt.h"

void machine_init(struct machine *m, uint64_t frames, int tlb_size)
{
    memset(m, 0, sizeof *m);
    m->phys = calloc(frames, 4096);
    m->frames = frames;
    m->tlb_size = tlb_size;
    m->cr3 = alloc_frame(m);
    m->tables = 1;
}

void machine_free(struct machine *m) { free(m->phys); }

uint64_t alloc_frame(struct machine *m)
{
    if (m->next_free == m->frames) abort();
    uint64_t pa = m->next_free++ * 4096;
    memset(m->phys + pa, 0, 4096);
    return pa;
}

static uint64_t *entry(struct machine *m, uint64_t table_pa, unsigned i) { return (uint64_t *)(m->phys + table_pa) + i; }

/* Walk down to the table at `stop_level` (1 = PD, 0 = PT), creating intermediate tables as the kernel would */
static uint64_t *walk_create(struct machine *m, uint64_t va, int stop_level)
{
    uint64_t table = m->cr3;
    for (int level = 3; level > stop_level; level--) {
        uint64_t *e = entry(m, table, idx(va, level));
        if (!(*e & PTE_P)) {
            *e = alloc_frame(m) | PTE_P | PTE_W | PTE_U;   /* intermediate entries are permissive; leaves decide */
            m->tables++;
        }
        table = *e & ADDR_MASK;
    }
    return entry(m, table, idx(va, stop_level));
}

void map_page(struct machine *m, uint64_t va, uint64_t pa, uint64_t flags) { *walk_create(m, va, 0) = (pa & ADDR_MASK) | flags | PTE_P; }
void map_huge(struct machine *m, uint64_t va, uint64_t pa, uint64_t flags) { *walk_create(m, va, 1) = (pa & ~0x1fffffull & ADDR_MASK) | flags | PTE_P | PTE_PS; }

void tlb_flush(struct machine *m) { for (int i = 0; i < m->tlb_size; i++) m->tlb[i].valid = 0; }

void unmap_page(struct machine *m, uint64_t va)
{
    *walk_create(m, va, 0) = 0;
    for (int i = 0; i < m->tlb_size; i++)                  /* invlpg: drop the stale translation */
        if (m->tlb[i].valid && !m->tlb[i].huge && m->tlb[i].vpn == va >> 12) m->tlb[i].valid = 0;
}

static enum fault check(uint64_t flags, enum access a, int user)
{
    if (user && !(flags & PTE_U)) return PROTECTION;       /* supervisor-only page */
    if (a == WRITE && !(flags & PTE_W)) return PROTECTION;
    if (a == EXEC && (flags & PTE_NX)) return PROTECTION;
    return OK;
}

enum fault translate(struct machine *m, uint64_t va, enum access a, int user, uint64_t *pa)
{
    /* canonical: bits 63..47 must all equal bit 47 */
    uint64_t top = va >> 47;
    if (top != 0 && top != 0x1ffff) return NON_CANONICAL;
    m->tick++;

    for (int i = 0; i < m->tlb_size; i++) {                 /* TLB lookup */
        if (!m->tlb[i].valid) continue;
        uint64_t vpn = m->tlb[i].huge ? va >> 21 : va >> 12;
        if (m->tlb[i].vpn != vpn) continue;
        enum fault f = check(m->tlb[i].flags, a, user);
        if (f) return f;
        m->hits++;
        m->tlb[i].last_use = m->tick;
        *pa = m->tlb[i].huge ? m->tlb[i].pfn + (va & 0x1fffff) : m->tlb[i].pfn + (va & 0xfff);
        return OK;
    }
    m->misses++;

    uint64_t table = m->cr3, e = 0;                          /* the page walk: one memory read per level */
    int level, huge = 0;
    for (level = 3; level >= 0; level--) {
        uint64_t *pe = entry(m, table, idx(va, level));
        m->walk_reads++;
        e = *pe;
        if (!(e & PTE_P)) return NOT_PRESENT;                /* page fault: the kernel decides what to do */
        *pe |= PTE_A;
        if (level == 1 && (e & PTE_PS)) { huge = 1; break; }
        table = e & ADDR_MASK;
    }
    enum fault f = check(e, a, user);
    if (f) return f;
    if (a == WRITE) *entry(m, table, idx(va, huge ? 1 : 0)) |= PTE_D;

    int victim = 0;                                          /* fill the TLB, evicting the least recently used */
    for (int i = 0; i < m->tlb_size; i++) {
        if (!m->tlb[i].valid) { victim = i; break; }
        if (m->tlb[i].last_use < m->tlb[victim].last_use) victim = i;
    }
    uint64_t base = huge ? (e & ADDR_MASK & ~0x1fffffull) : (e & ADDR_MASK);
    m->tlb[victim].valid = 1;
    m->tlb[victim].huge = huge;
    m->tlb[victim].vpn = huge ? va >> 21 : va >> 12;
    m->tlb[victim].pfn = base;
    m->tlb[victim].flags = e;
    m->tlb[victim].last_use = m->tick;
    *pa = base + (va & (huge ? 0x1fffff : 0xfff));
    return OK;
}
