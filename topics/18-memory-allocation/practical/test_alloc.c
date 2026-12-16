/*
 * test_alloc — three allocators under test:
 *   malloc: 200,000 random operations with data integrity checks and heap-consistency walks; alignment; splitting;
 *           coalescing curing fragmentation;
 *   buddy:  splits on the way down, merges back to one 4 MiB block, internal fragmentation of power-of-two sizes;
 *   slab:   O(1) reuse of a just-freed object, objects per slab.
 */
#include <stdint.h>
#include <string.h>
#include "buddy.h"
#include "check.h"
#include "mymalloc.h"
#include "slab.h"

#define LIVE 512

int main(void)
{
    /* random workload: every live block holds a pattern derived from its slot; nothing may overlap or be corrupted */
    my_init(4 << 20);
    void *ptr[LIVE] = {0};
    size_t len[LIVE] = {0};
    uint64_t seed = 1;
    int corrupt = 0, misaligned = 0, inconsistent = 0, ooms = 0;
    for (int op = 0; op < 200000; op++) {
        seed ^= seed << 13; seed ^= seed >> 7; seed ^= seed << 17;
        int i = (int)(seed % LIVE);
        if (ptr[i]) {
            for (size_t k = 0; k < len[i]; k++) if (((unsigned char *)ptr[i])[k] != (unsigned char)(i + k)) { corrupt++; break; }
            my_free(ptr[i]);
            ptr[i] = NULL;
        } else {
            len[i] = 1 + (seed >> 20) % 2000;
            ptr[i] = my_malloc(len[i]);
            if (!ptr[i]) { ooms++; continue; }
            if ((uintptr_t)ptr[i] % 16) misaligned++;
            for (size_t k = 0; k < len[i]; k++) ((unsigned char *)ptr[i])[k] = (unsigned char)(i + k);
        }
        if (op % 10000 == 0 && !my_check()) inconsistent++;
    }
    CHECK_EQ_INT(corrupt, 0);
    CHECK_EQ_INT(misaligned, 0);
    CHECK_EQ_INT(inconsistent, 0);
    CHECK_EQ_INT(ooms, 0);
    for (int i = 0; i < LIVE; i++) my_free(ptr[i]);
    CHECK(my_check(), "heap consistent after freeing everything");
    size_t all = my_largest_free();
    CHECK(my_free_bytes() == all, "everything coalesced back into one free block (%zu vs %zu)", my_free_bytes(), all);

    /* fragmentation: free every other block; lots of free memory, but no hole big enough for a large request */
    my_init(64 * 1024);
    void *blk[128];
    int nb = 0;
    while (nb < 128 && (blk[nb] = my_malloc(900)) != NULL) nb++;     /* fill the arena completely */
    CHECK(nb > 60 && nb < 128, "arena filled with %d blocks", nb);
    for (int i = 0; i < nb; i += 2) my_free(blk[i]);
    CHECK(my_free_bytes() > 20000, "about half the arena is free (%zu)", my_free_bytes());
    CHECK(my_malloc(4000) == NULL, "...but a 4000-byte request doesn't fit any hole");
    CHECK(my_largest_free() < 4000, "largest hole %zu: external fragmentation", my_largest_free());
    for (int i = 1; i < nb; i += 2) my_free(blk[i]);              /* now neighbours merge */
    CHECK(my_malloc(40000) != NULL, "after coalescing a 40 KB request fits");

    /* buddy allocator */
    buddy_init();
    long p = buddy_alloc(0);                                      /* one page from a 1024-page block: 10 splits */
    CHECK(p == 0 && buddy_splits == 10, "order-0 from order-10: page %ld, %ld splits", p, buddy_splits);
    for (int k = 0; k < MAX_ORDER; k++) CHECK_EQ_INT(buddy_free_blocks(k), 1);   /* one free buddy left at each level */
    long q = buddy_alloc(0);
    CHECK_EQ_INT(q, 1);                                           /* the buddy of page 0 */
    buddy_free(p, 0);
    buddy_free(q, 0);                                             /* merges all the way up */
    CHECK_EQ_INT(buddy_free_blocks(MAX_ORDER), 1);
    CHECK_EQ_INT(buddy_merges, 10);
    CHECK_EQ_INT(order_for(33 * 1024), 4);                        /* 33 KiB needs a 64 KiB block: ~48% wasted */
    long big[4];
    for (int i = 0; i < 4; i++) big[i] = buddy_alloc(8);          /* four 1 MiB blocks fill 4 MiB */
    CHECK(buddy_alloc(0) == -1, "memory exhausted");
    buddy_free(big[1], 8); buddy_free(big[2], 8);                 /* middle two: buddies of different parents */
    CHECK(buddy_alloc(9) == -1, "2 MiB free, but not as an aligned buddy pair: can't serve order 9");
    buddy_free(big[0], 8);
    CHECK(buddy_alloc(9) == 0, "freeing big[0] lets 0+1 merge into an order-9 block at page 0");

    /* slab cache */
    struct slab_cache cache;
    slab_init(&cache, 64);
    void *objs[100];
    for (int i = 0; i < 100; i++) objs[i] = slab_alloc(&cache);
    CHECK_EQ_INT(cache.slabs, 2);                                 /* 64 objects of 64 B per 4 KiB slab */
    void *freed = objs[37];
    slab_free(&cache, freed);
    CHECK(slab_alloc(&cache) == freed, "the most recently freed object is reused first (cache-hot)");
    CHECK_EQ_INT(cache.in_use, 100);
    return check_done();
}
