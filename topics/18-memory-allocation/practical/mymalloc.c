/*
 * mymalloc.c — the design inside most malloc implementations, small enough to read in one sitting.
 *
 * The arena is a sequence of blocks. Each block has an 8-byte header and an 8-byte footer ("boundary tags") holding
 * its size and an allocated bit, so we can find the NEXT block (addr + size) and the PREVIOUS one (read the footer just
 * before us) in O(1). Free blocks also hold prev/next pointers forming a doubly linked free list.
 *
 *   malloc: round up to 16, search the free list (first fit), split off the remainder if it's big enough
 *   free:   mark free, merge with free neighbours on either side, put the result on the free list
 */
#include <stdint.h>
#include <stdio.h>
#include <sys/mman.h>
#include "mymalloc.h"

#define ALIGN 16
#define HDR 8
#define MIN_BLOCK 32                       /* header + footer + two free-list pointers, rounded to 16 */

struct freeblk { size_t hdr; struct freeblk *prev, *next; };

static uint8_t *arena, *arena_end;
static struct freeblk *free_list;

static size_t size_of(void *b) { return *(size_t *)b & ~(size_t)1; }
static int is_alloc(void *b) { return (int)(*(size_t *)b & 1); }
static void set_tags(void *b, size_t size, int alloc)
{
    *(size_t *)b = size | (size_t)alloc;
    *(size_t *)((uint8_t *)b + size - HDR) = size | (size_t)alloc;
}
static void *next_blk(void *b) { return (uint8_t *)b + size_of(b); }
static void *prev_blk(void *b) { size_t ps = *(size_t *)((uint8_t *)b - HDR) & ~(size_t)1; return (uint8_t *)b - ps; }

static void list_remove(struct freeblk *f)
{
    if (f->prev) f->prev->next = f->next; else free_list = f->next;
    if (f->next) f->next->prev = f->prev;
}
static void list_push(struct freeblk *f) { f->prev = NULL; f->next = free_list; if (free_list) free_list->prev = f; free_list = f; }

void my_init(size_t arena_bytes)
{
    arena_bytes = (arena_bytes + 4095) & ~(size_t)4095;
    arena = mmap(NULL, arena_bytes, PROT_READ | PROT_WRITE, MAP_PRIVATE | MAP_ANONYMOUS, -1, 0);
    /* an allocated 16-byte sentinel at each end means "no neighbour" without special cases */
    arena += ALIGN - HDR;                                  /* so payloads (block + 8) are 16-byte aligned */
    set_tags(arena, ALIGN, 1);
    size_t body = arena_bytes - (ALIGN - HDR) - 2 * ALIGN;
    body &= ~(size_t)(ALIGN - 1);
    uint8_t *first = arena + ALIGN;
    set_tags(first, body, 0);
    arena_end = first + body;
    set_tags(arena_end, ALIGN, 1);
    free_list = NULL;
    list_push((struct freeblk *)first);
}

void *my_malloc(size_t n)
{
    if (n == 0) return NULL;
    size_t need = (n + 2 * HDR + ALIGN - 1) & ~(size_t)(ALIGN - 1);
    if (need < MIN_BLOCK) need = MIN_BLOCK;
    for (struct freeblk *f = free_list; f; f = f->next) {
        size_t sz = size_of(f);
        if (sz < need) continue;
        list_remove(f);
        if (sz - need >= MIN_BLOCK) {                      /* split: keep the tail as a smaller free block */
            set_tags(f, need, 1);
            struct freeblk *rest = (struct freeblk *)((uint8_t *)f + need);
            set_tags(rest, sz - need, 0);
            list_push(rest);
        } else {
            set_tags(f, sz, 1);                            /* use the whole block (a little internal fragmentation) */
        }
        return (uint8_t *)f + HDR;
    }
    return NULL;                                           /* out of memory: a real malloc would grow with brk/mmap */
}

void my_free(void *p)
{
    if (!p) return;
    uint8_t *b = (uint8_t *)p - HDR;
    size_t size = size_of(b);
    void *nb = next_blk(b);
    if (!is_alloc(nb)) { list_remove(nb); size += size_of(nb); }          /* merge right */
    void *pb = prev_blk(b);
    if (!is_alloc(pb)) { list_remove(pb); size += size_of(pb); b = pb; }  /* merge left */
    set_tags(b, size, 0);
    list_push((struct freeblk *)b);
}

size_t my_free_bytes(void) { size_t t = 0; for (struct freeblk *f = free_list; f; f = f->next) t += size_of(f) - 2 * HDR; return t; }
size_t my_largest_free(void) { size_t m = 0; for (struct freeblk *f = free_list; f; f = f->next) if (size_of(f) - 2 * HDR > m) m = size_of(f) - 2 * HDR; return m; }

int my_check(void)
{
    size_t free_seen = 0, listed = 0;
    int prev_free = 0;
    for (uint8_t *b = arena + ALIGN; b < arena_end; b = next_blk(b)) {
        size_t sz = size_of(b);
        if (sz < MIN_BLOCK || sz % ALIGN) return 0;
        if (*(size_t *)b != *(size_t *)(b + sz - HDR)) return 0;           /* header and footer agree */
        if (!is_alloc(b)) { if (prev_free) return 0; free_seen++; }       /* no two adjacent free blocks: coalesced */
        prev_free = !is_alloc(b);
    }
    for (struct freeblk *f = free_list; f; f = f->next) { if (is_alloc(f)) return 0; listed++; }
    return free_seen == listed;
}

void my_dump(void)
{
    for (uint8_t *b = arena + ALIGN; b < arena_end; b = next_blk(b))
        printf("[%s %zu]", is_alloc(b) ? "A" : "f", size_of(b));
    putchar('\n');
}
