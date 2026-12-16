# 18 · Memory allocation

> `malloc` and `free` look trivial, but they hide one of the classic OS problems: managing a region of memory under an
> unpredictable sequence of requests of different sizes and lifetimes, quickly, with little waste. The same problem
> appears three times in a Linux system: in user space (`malloc`: glibc's ptmalloc, jemalloc, tcmalloc, mimalloc), in
> the kernel's **page allocator** (the buddy system), and in the kernel's **object caches** (the slab allocator,
> SLUB). This topic covers fragmentation, free lists with headers, footers, splitting and coalescing, placement policies,
> size classes, the buddy system, slab allocation, and what modern allocators do for multithreaded programs.
> Practical: a complete free-list allocator with boundary tags (200,000 random operations, verified), a buddy allocator
> that splits and merges like the kernel's, and a slab cache, plus a visualiser of splitting and coalescing.

---

## 1. The problem

An allocator receives requests to allocate `n` bytes and to free earlier blocks, in any order. It must:

* return non-overlapping, suitably **aligned** blocks (16 bytes on x86-64);
* be **fast** (tens of nanoseconds; programs call malloc millions of times a second);
* **waste little memory**, which means fighting fragmentation;
* behave well with **many threads**.

It can't move allocated blocks (C has raw pointers), so once memory is fragmented, it stays fragmented until neighbours
are freed. Compacting garbage collectors (Java, Go is non-moving, .NET) avoid this by moving objects.

## 2. Fragmentation

* **External fragmentation:** enough free memory in total, but split into holes too small for the request. In the
  practical, after freeing every other block in a full arena, about half the memory is free, yet a 4,000-byte request
  fails. Freeing the other half lets neighbours merge, and a 40,000-byte request then fits.
* **Internal fragmentation:** space wasted **inside** allocated blocks, from rounding up (alignment, size classes,
  power-of-two blocks). A 33 KiB request served by a 64 KiB buddy block wastes ~48%.

## 3. A free-list allocator

The practical's `mymalloc.c` is the classic design (Knuth's boundary tags), the core of many real allocators:

```text
 ┌────────┬─────────────────────────┬────────┐   ┌────────┬───────────────┬──────┬──────┬────────┐
 │ header │ payload (user's data)   │ footer │   │ header │ prev │ next   │ ...  │      │ footer │
 │ size|A │                         │ size|A │   │ size|f │ free-list ptrs│      │      │ size|f │
 └────────┴─────────────────────────┴────────┘   └────────┴───────────────┴──────┴──────┴────────┘
        allocated block                                   free block
```

* **Header and footer** store the block size and an allocated bit. The header finds the **next** block (address +
  size), and the footer of the previous block finds the **previous** one, both in O(1).
* **Free blocks** reuse their payload for `prev`/`next` pointers: a doubly linked **explicit free list** that skips
  allocated blocks.
* **malloc:** round the request up (header, footer, alignment, minimum size), search the free list, and **split** off
  the remainder if it's big enough to be a block.
* **free:** mark the block free and **coalesce** immediately with free neighbours on both sides, so no two free blocks
  are ever adjacent (the practical's heap checker verifies this invariant).

```text
fresh:                 [f 4048]
a,b,c,d allocated:     [A 128][A 224][A 128][A 320][f 3248]
b,d freed (holes):     [A 128][f 224][A 128][f 3568]
c freed (b+c+d merge): [A 128][f 3920]
a freed (all merged):  [f 4048]
```

### Placement policies

| Policy | Rule | Trade-off |
|---|---|---|
| **First fit** | The first block that's big enough | Fast; small fragments accumulate at the start of the list |
| **Next fit** | First fit, starting where the last search ended | Spreads fragmentation; often worse in practice |
| **Best fit** | The smallest block that's big enough | Less waste per allocation, but slow (without a tree) and leaves tiny slivers |
| **Segregated fits** | Separate free lists per **size class**; search the right class | Fast and close to best fit: what real allocators do |

## 4. Real malloc implementations

* **glibc's ptmalloc2:** chunks with boundary tags (like the practical), bins per size class (fast bins, small bins,
  large bins sorted by size), **per-thread caches** (tcache, since glibc 2.26) for small sizes, **arenas** to reduce lock
  contention between threads, `brk` for the main heap, and `mmap` for large blocks (topic 15).
* **jemalloc** (FreeBSD, used by Redis and many others), **tcmalloc** (Google), and **mimalloc** (Microsoft): per-thread or
  per-CPU caches, size-class "slabs" (runs of pages holding objects of one size), and careful returning of memory to the
  OS. Swapping allocators with `LD_PRELOAD` (topic 32) often changes memory use and latency significantly.
* **Security hardening:** header corruption was a classic exploit primitive, so modern allocators add safe unlinking,
  pointer mangling, guard pages, and randomisation (e.g. Chrome's PartitionAlloc, hardened_malloc).

## 5. The buddy system: the kernel's page allocator

Linux manages physical memory in pages, and allocates **2ᵏ contiguous pages** ("order k", up to order 10 = 4 MiB by
default) with the **binary buddy** algorithm (Knowlton, 1965):

```mermaid
flowchart TB
  B10["order 10: 1024 pages"] --> L9["order 9 (allocated half)"] & R9["order 9 (free buddy)"]
  L9 --> L8["order 8"] & R8["order 8 (free)"]
  L8 --> D["... split down to order 0"]
  D --> P0["page 0: allocated"] & P1["page 1: its buddy (free)"]
```

* **Allocate order k:** take a free block of order k, or split the smallest larger free block in halves (**buddies**)
  repeatedly. Allocating one page from a fresh 1,024-page block takes 10 splits, leaving one free buddy at each order.
* **Free:** a block's buddy is at `page XOR 2ᵏ`. If the buddy is also free, merge, and repeat one level up. The practical
  frees pages 0 and 1, and merges all the way back to a single 4 MiB block (10 merges).
* **Pros:** fast O(log n) operations, and merging is trivial. **Cons:** internal fragmentation (power-of-two sizes), and
  external fragmentation of a special kind: two free 1 MiB blocks that aren't buddies can't merge (the practical shows
  this too). That's why higher-order allocations (huge pages) can fail after long uptimes, and why Linux has **memory
  compaction** (moving pages) and groups pages by mobility.

`cat /proc/buddyinfo` shows the free blocks per order for each zone.

## 6. Slab allocation: the kernel's object caches

The kernel allocates many objects of a few fixed sizes (inodes, dentries, `task_struct`, `sk_buff`), much smaller than a
page. Bonwick's **slab allocator** (Solaris, 1994):

* A **cache** per object type (or size class: `kmalloc-64`, `kmalloc-128`, ...).
* Each cache takes pages from the buddy allocator (slabs), and carves them into equal objects.
* Free objects are kept on a list, often threaded through the free objects themselves (no per-object header), so
  allocation and free are O(1), and a just-freed, cache-hot object is reused first.
* Optional constructors keep objects partially initialised between uses.

Linux has used **SLUB** as the only slab allocator since 6.8 (SLAB was removed), with per-CPU slabs for lock-free fast
paths. `cat /proc/slabinfo` (as root) or `slabtop` shows the caches. The practical's `slab.h` is the core idea in 40
lines: 64-byte objects, 64 per 4 KiB slab, LIFO reuse.

## 7. Pitfalls

* **Use-after-free, double free, buffer overflows**: corrupt the allocator's metadata. Use AddressSanitizer
  (`-fsanitize=address`) and Valgrind in testing.
* **Memory "leaks" that are fragmentation**: RSS stays high after freeing, because freed blocks are scattered across
  pages that also hold live data. Long-running servers often switch to jemalloc or mimalloc, or call `malloc_trim`.
* **Allocating in hot loops**: reuse buffers, use arenas (allocate many objects and free them together) or object pools.
* **Many threads on a single arena**: contention. Modern allocators handle this; old or custom ones might not.
* **Assuming `free` returns memory to the OS** (topic 15).

## 8. Check your understanding

1. What's the difference between internal and external fragmentation? Give an example of each.
2. Why do boundary tags need both a header and a footer?
3. Explain splitting and coalescing. Why coalesce immediately?
4. Compare first fit, best fit and segregated fits.
5. How does the buddy allocator find a block's buddy? Why can two adjacent free blocks sometimes not merge?
6. Why does the kernel use slab caches on top of the buddy allocator?

## 9. Practical

`practical/` (`make test`):

| File | Shows |
|---|---|
| `mymalloc.c`, `mymalloc.h` | an explicit free-list allocator with boundary tags, first fit, splitting, immediate coalescing, a heap checker |
| `buddy.c`, `buddy.h` | a binary buddy allocator over 1,024 pages: split on allocation, XOR-buddy merge on free |
| `slab.h` | a fixed-size object cache with an intrusive LIFO free list |
| `heapviz.c` | prints the block layout through allocations, holes and merges |
| `test_alloc.c` | 200,000 random operations with no corruption, 16-byte alignment and a consistent heap; fragmentation then coalescing; 10 splits and 10 merges in the buddy allocator; non-buddy blocks that can't merge; slab reuse |

```bash
make -C topics/18-memory-allocation/practical test
topics/18-memory-allocation/practical/bin/heapviz
```

## References

* OSTEP ch. 17 "Free-Space Management".
* Randal Bryant & David O'Hallaron, *Computer Systems: A Programmer's Perspective*, 3rd ed., §9.9 "Dynamic Memory
  Allocation" (and its malloc lab).
* Paul Wilson, Mark Johnstone, Michael Neely & David Boles, "Dynamic Storage Allocation: A Survey and Critical Review"
  (1995).
* Jeff Bonwick, "The Slab Allocator: An Object-Caching Kernel Memory Allocator" (USENIX Summer 1994); Bonwick & Adams,
  "Magazines and Vmem" (USENIX 2001).
* Kenneth Knowlton, "A Fast Storage Allocator" (*CACM*, 1965).
* Jason Evans, "A Scalable Concurrent malloc(3) Implementation for FreeBSD" (BSDCan 2006, jemalloc); Daan Leijen et
  al., "Mimalloc: Free List Sharding in Action" (2019).
* The glibc wiki, "MallocInternals"; docs.kernel.org, "Memory Management" (page allocator, slab).
