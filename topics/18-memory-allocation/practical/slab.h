/*
 * slab.h — an object cache for one size (the idea behind the kernel's SLUB): carve 4 KiB slabs into equal objects and
 * keep free objects on a LIFO list threaded through the objects themselves. Allocation and free are O(1), there is no
 * per-object header, and a just-freed (cache-hot) object is the next one handed out.
 */
#ifndef SLAB_H
#define SLAB_H

#include <stddef.h>
#include <stdlib.h>

struct slab_cache { size_t obj_size; void *free_list; size_t slabs, in_use; };

static inline void slab_init(struct slab_cache *c, size_t obj_size)
{
    c->obj_size = obj_size < sizeof(void *) ? sizeof(void *) : (obj_size + 7) & ~(size_t)7;
    c->free_list = NULL;
    c->slabs = c->in_use = 0;
}

static inline void *slab_alloc(struct slab_cache *c)
{
    if (!c->free_list) {                                  /* grow by one slab */
        char *s = aligned_alloc(4096, 4096);
        for (size_t off = 0; off + c->obj_size <= 4096; off += c->obj_size) {
            *(void **)(s + off) = c->free_list;
            c->free_list = s + off;
        }
        c->slabs++;
    }
    void *o = c->free_list;
    c->free_list = *(void **)o;
    c->in_use++;
    return o;
}

static inline void slab_free(struct slab_cache *c, void *o)
{
    *(void **)o = c->free_list;
    c->free_list = o;
    c->in_use--;
}

#endif
