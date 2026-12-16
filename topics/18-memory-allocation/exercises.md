# 18 · Exercises — Memory allocation

---

## 🟢 Basic

### B1. Block sizes

With the practical's allocator (8-byte header and footer, 16-byte alignment, 32-byte minimum block), what block size
does each request get: (a) 1 byte; (b) 16 bytes; (c) 17 bytes; (d) 100 bytes? What fraction is internal fragmentation
for (a)?

<details>
<summary>Solution</summary>

Block = round_up(n + 16, 16), at least 32.

(a) 1 + 16 = 17 → 32 bytes. (b) 16 + 16 = 32 → 32. (c) 17 + 16 = 33 → 48. (d) 100 + 16 = 116 → 128.

For (a), 1 useful byte in 32: about **97%** overhead. That's why allocators use size-class slabs with no per-object
header for tiny objects.
</details>

### B2. Buddy arithmetic

A buddy allocator with 4 KiB pages receives requests of 5 KiB, 12 KiB and 65 KiB. What order does each get, how much is
wasted, and what's the buddy of an order-2 block starting at page 12?

<details>
<summary>Solution</summary>

- 5 KiB → order 1 (8 KiB): 3 KiB wasted.
- 12 KiB → order 2 (16 KiB): 4 KiB wasted.
- 65 KiB → order 5 (128 KiB): 63 KiB wasted (~49%).

The buddy of an order-2 block at page 12: 12 XOR 4 = **page 8**. They merge into an order-3 block starting at page 8.
</details>

### B3. Spot the bug

```c
char *p = malloc(10);
strcpy(p, "0123456789");
free(p);
```

What goes wrong, and which tool finds it?

<details>
<summary>Solution</summary>

`strcpy` writes 11 bytes (10 characters plus the terminating NUL) into a 10-byte allocation: a heap buffer overflow by
one byte. It may silently overwrite the next block's header (or padding), corrupting the allocator's metadata, and
causing a crash much later in an unrelated `malloc`/`free`.

**AddressSanitizer** (`-fsanitize=address`) reports it immediately ("heap-buffer-overflow"), with the stack trace.
Valgrind's memcheck finds it too.
</details>

---

## 🟡 Medium

### M1. Best fit vs first fit

Free blocks (in list order): 600, 200, 300, 150. Requests arrive: 140, 290, 580. Show where each goes under first fit and
best fit (with splitting), and whether any request fails.

<details>
<summary>Solution</summary>

**First fit:**

- 140 → the 600 block (leaving 460): list 460, 200, 300, 150.
- 290 → 460 (leaving 170): list 170, 200, 300, 150.
- 580 → no block is big enough: **fails** (although 820 bytes are free in total).

**Best fit:**

- 140 → 150 (leaving 10, likely too small to split; used whole): list 600, 200, 300.
- 290 → 300 (leaving 10): list 600, 200.
- 580 → 600 (leaving 20): **succeeds**.

Best fit kept the big block intact here, but in general it leaves many tiny unusable slivers. Neither always wins,
which is why real allocators use segregated size classes.
</details>

### M2. Why tcache?

glibc added per-thread caches (tcache) in 2.26. What problem did it solve, and what security problem did it initially
reintroduce?

<details>
<summary>Solution</summary>

**Problem:** every `malloc`/`free` took an arena lock (and touched shared bins), which caused contention and cache-line
bouncing in multithreaded programs. **tcache** keeps a small per-thread, lock-free singly linked list for each small
size class (up to 7 entries per class by default), so most small allocations and frees never touch shared state.

**Security:** the early tcache had almost no integrity checks: a corrupted `next` pointer (a use-after-free write) let
an attacker make `malloc` return an arbitrary address ("tcache poisoning"), and double frees went undetected. glibc
later added double-free detection (a key field), and in 2.32 **safe-linking**: the `next` pointers are mangled with the
storage address (`(pos >> 12) ^ ptr`), so forging them requires an address leak.
</details>

### M3. RSS doesn't drop

A server allocates 2 GB of small objects during a traffic peak, then frees 90% of them. RSS stays at ~1.9 GB. Explain
why, and give three options.

<details>
<summary>Solution</summary>

The remaining 10% of live objects are **scattered** across most of the pages. A page can only be returned to the OS if
every object on it is free, and the brk heap can only shrink from the top. So almost every page still holds at least
one live object: the memory is free inside the allocator but not returnable (fragmentation at page granularity).

**Options:**

1. Call `malloc_trim(0)` (glibc), which returns fully free pages inside the heap with `madvise(MADV_DONTNEED)`, but it
   only helps if whole pages are free.
2. Switch to an allocator that returns memory more aggressively, and groups objects by size and lifetime (jemalloc with
   decay settings, mimalloc, tcmalloc).
3. Change the program: arena or region allocation for request-scoped data (freed all at once), or object pools, so
   short-lived and long-lived objects don't share pages.
4. Accept it and size the container for the peak: the freed memory will be reused for the next peak.
</details>

---

## 🔴 Advanced

### A1. Segregated free lists

Change `mymalloc.c` to keep separate free lists for size classes (32, 48, 64, ..., 512, then power-of-two classes up to
the arena size). Describe how `malloc`, `free` and coalescing change, and the expected speedup on the random workload.

<details>
<summary>Solution</summary>

**Classes:** an array `lists[NCLASSES]`, with `class_of(size)` mapping a block size to its list (exact classes for small
sizes, power-of-two ranges above).

- **malloc:** start at `class_of(need)`, and take the first block in that list that fits (exact for small classes). If
  the list is empty, move to the next larger class. When splitting, put the remainder in the list for **its** size.
- **free:** coalesce with neighbours as before (boundary tags don't change), removing each merged neighbour from **its**
  list, then insert the result into the list for its new size.

**Speedup:** first fit on one list scans past many small blocks for large requests (O(free blocks)). Segregated lists
make the search nearly O(1) for small sizes, and at most a few lists for large ones. On the 200,000-operation workload,
expect several times fewer list nodes visited. Fragmentation also improves, because blocks are chosen close to the
requested size (approximating best fit).
</details>

### A2. Compaction and anti-fragmentation in the kernel

After weeks of uptime, a server can't allocate 2 MiB huge pages, though `/proc/meminfo` shows 20 GB free. Explain using
the buddy system, and describe the kernel mechanisms that fight this.

<details>
<summary>Solution</summary>

The free memory consists of many order-0 to order-8 blocks, interleaved with allocated pages. The buddy allocator can
only serve an order-9 (2 MiB) request from a **contiguous, aligned** free 512-page block, and one allocated page in the
middle of every 2 MiB region prevents it, even with 20 GB free in total. `/proc/buddyinfo` shows few or no free blocks at
orders 9 and 10.

**Kernel mechanisms:**

- **Grouping pages by mobility:** pageblocks are marked movable (user pages, page cache), reclaimable (some caches), or
  unmovable (most kernel allocations), so unmovable pages don't get scattered everywhere.
- **Memory compaction:** move movable pages (updating page tables) to create contiguous free blocks; done by `kcompactd`
  in the background, on demand during allocation, or manually (`echo 1 > /proc/sys/vm/compact_memory`).
- **Proactive compaction** (`vm.compaction_proactiveness`, Linux 5.9).
- **Reserving huge pages at boot** (`hugepages=` on the kernel command line, or early sysctl), before memory fragments.
- **CMA** (contiguous memory allocator) for devices needing big contiguous buffers.
</details>
