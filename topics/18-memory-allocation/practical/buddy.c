/*
 * buddy.c — blocks are 2^k pages. To allocate order k: take a free block of order k, or split a larger one in halves
 * ("buddies") until one of order k exists. A block's buddy is at index (page XOR 2^k), so freeing can find it in O(1)
 * and, if it's also free, merge the two back into a block of order k+1, repeatedly.
 */
#include <string.h>
#include "buddy.h"

#define PAGES (1L << MAX_ORDER)
static unsigned char free_at[MAX_ORDER + 1][PAGES];   /* free_at[k][i] = 1 if a free order-k block starts at page i */
long buddy_splits, buddy_merges;

void buddy_init(void)
{
    memset(free_at, 0, sizeof free_at);
    free_at[MAX_ORDER][0] = 1;
    buddy_splits = buddy_merges = 0;
}

static long take(int k)
{
    for (long i = 0; i < PAGES; i += 1L << k) if (free_at[k][i]) { free_at[k][i] = 0; return i; }
    return -1;
}

long buddy_alloc(int order)
{
    int k = order;
    long blk;
    while (k <= MAX_ORDER && (blk = take(k)) < 0) k++;   /* smallest order with a free block */
    if (k > MAX_ORDER) return -1;
    while (k > order) {                                  /* split, keeping the low half, freeing the high half */
        k--;
        free_at[k][blk + (1L << k)] = 1;
        buddy_splits++;
    }
    return blk;
}

void buddy_free(long page, int order)
{
    while (order < MAX_ORDER) {
        long buddy = page ^ (1L << order);
        if (!free_at[order][buddy]) break;               /* buddy busy (or split): stop merging */
        free_at[order][buddy] = 0;
        page &= ~(1L << order);                          /* the merged block starts at the lower buddy */
        order++;
        buddy_merges++;
    }
    free_at[order][page] = 1;
}

long buddy_free_blocks(int order)
{
    long n = 0;
    for (long i = 0; i < PAGES; i++) n += free_at[order][i];
    return n;
}

int order_for(size_t bytes)
{
    int k = 0;
    while (((size_t)4096 << k) < bytes) k++;
    return k;
}
