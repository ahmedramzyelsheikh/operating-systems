#ifndef BUDDY_H
#define BUDDY_H

#include <stddef.h>

/* A binary buddy allocator over 2^MAX_ORDER pages of 4 KiB, like the Linux page allocator. */
#define MAX_ORDER 10                       /* the largest block is 2^10 pages = 4 MiB */
void buddy_init(void);
long buddy_alloc(int order);               /* returns a page index, or -1 */
void buddy_free(long page, int order);
long buddy_free_blocks(int order);         /* how many free blocks of exactly this order */
int order_for(size_t bytes);               /* smallest order whose block holds `bytes` */
extern long buddy_splits, buddy_merges;

#endif
