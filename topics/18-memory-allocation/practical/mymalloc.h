#ifndef MYMALLOC_H
#define MYMALLOC_H

#include <stddef.h>

/* An explicit free-list allocator over one fixed arena: first fit, splitting, immediate coalescing. */
void my_init(size_t arena_bytes);
void *my_malloc(size_t n);
void my_free(void *p);
size_t my_free_bytes(void);       /* total free payload */
size_t my_largest_free(void);     /* largest single free block: a measure of external fragmentation */
int my_check(void);               /* walk the heap, verify headers, footers and the free list: 1 if consistent */
void my_dump(void);               /* print the block layout */

#endif
