# 16 · Exercises — Paging and TLBs

---

## 🟢 Basic

### B1. Decompose

For the x86-64 virtual address `0x0000000000403abc`, give the PML4, PDPT, PD and PT indices and the offset.

<details>
<summary>Solution</summary>

`0x403abc` = binary ...0100 0000 0011 1010 1011 1100. Offset = `0xabc`. The VPN is `0x403`: PT index = `0x403 & 0x1ff` =
`0x003` (3); PD index = `(0x403abc >> 21) & 0x1ff` = 2; PDPT index = 0; PML4 index = 0. Check with
`bin/walk 0x403abc`.
</details>

### B2. Page-table size

How many page-table pages does it take to map: (a) one 4 KiB page; (b) 1,024 contiguous 4 KiB pages starting at a
2 MiB-aligned address; (c) one 2 MiB huge page?

<details>
<summary>Solution</summary>

(a) **4** (PML4, PDPT, PD, PT). (b) **5**: one PT covers 512 pages (2 MiB), so 1,024 pages need 2 PTs, plus the PD, PDPT
and PML4. (c) **3**: the PD entry maps the 2 MiB page directly, so no PT.
</details>

### B3. TLB reach

A CPU has a 64-entry L1 dTLB and a 1,536-entry L2 TLB (shared by 4 KiB and 2 MiB pages). What's the reach of each with
4 KiB pages, and of the L2 with 2 MiB pages?

<details>
<summary>Solution</summary>

L1: 64 × 4 KiB = **256 KiB**. L2: 1,536 × 4 KiB = **6 MiB**. L2 with 2 MiB pages: 1,536 × 2 MiB = **3 GiB**. That's why huge
pages matter for working sets of hundreds of megabytes or more.
</details>

---

## 🟡 Medium

### M1. Who sets A and D?

Explain who sets the accessed and dirty bits, who clears them, and what the kernel uses them for. What must the kernel
do about the TLB when it clears them?

<details>
<summary>Solution</summary>

The **hardware** (the page walker) sets A on any access and D on a write, when it loads or updates the translation.
The **kernel** clears them:

- **A** is used for page replacement: periodically clearing A and checking later which pages were used again (the clock
  algorithm, MGLRU's page-table scanning, topic 17).
- **D** tells the kernel which file-backed pages must be written back before reuse, and which anonymous pages need
  swapping out.

**TLB:** the hardware only sets A/D when it **walks** the table. If the translation is still in the TLB, accesses won't
set the bit again. So after clearing A or D, the kernel must flush the TLB entry (or accept imprecision: Linux often
skips the flush for A on x86, because a missed "accessed" just makes the page look older).
</details>

### M2. Count the reads

On a TLB miss with a cold page-walk cache, how many memory reads does a load take with 4-level paging? With 5-level?
Inside a VM using nested paging, with 4-level guest and host tables?

<details>
<summary>Solution</summary>

- **4-level:** 4 table reads + 1 data read = **5**.
- **5-level:** 5 + 1 = **6**.
- **Nested (4-level guest, 4-level host):** each of the guest's 4 table pointers is a guest-physical address that must
  itself be translated through the host's 4 levels, plus the final guest-physical data address: (4 + 1) × (4 + 1) − 1 =
  **24** reads. That's why TLB misses are much more expensive in VMs, and why huge pages on both levels matter so much
  for virtualised workloads (topic 35).
</details>

### M3. The munmap that took 50 µs

A 64-threaded server calls `munmap` on a 4 KiB buffer, and the call takes ~50 µs, while the same call in a
single-threaded test takes ~1 µs. Explain.

<details>
<summary>Solution</summary>

The threads share one address space, and the kernel only knows that the mapping **may** be cached in the TLB of every
CPU that has run one of those threads. So it sends a **TLB shootdown** IPI to all those CPUs, and waits for each to
acknowledge after invalidating. With dozens of CPUs (some idle in deep C-states, which take long to wake), that costs
tens of microseconds.

**Mitigations:** avoid frequent `munmap`/`mprotect` (reuse buffers: allocators cache memory for this reason); batch
unmaps; pin related threads to fewer CPUs; newer kernels and CPUs (AMD's INVLPGB, Intel RAR) reduce the IPI cost with
broadcast invalidation.
</details>

---

## 🔴 Advanced

### A1. Add a page-walk cache

Extend `pt.c` with a small cache of upper-level entries (PML4, PDPT and PD entries, keyed by the address bits above
each level), consulted on a TLB miss before walking. Predict the effect on `walk_reads` for the 64 MiB sweep with 4 KiB
pages.

<details>
<summary>Solution</summary>

**Design:** a few-entry cache per level. On a TLB miss, check the PD-entry cache with key `va >> 21`: on a hit, you
already have the PT's address, so the walk reads only the PT entry (1 read instead of 4). On a PD-cache miss, try the
PDPT-entry cache (`va >> 30`), and so on.

**Effect on the sweep:** 64 MiB = 32 PD entries (each covering 2 MiB = 512 pages). For 511 of every 512 pages, the PD
entry is cached, so the walk is **1 read**; once per 2 MiB it's 2 reads (PD from a cached PDPT entry). `walk_reads` drops
from 4 × 32,768 = 131,072 to about 32,768 + 64. Real CPUs have exactly such paging-structure caches, which is why walks
are often cheaper than four DRAM accesses.
</details>

### A2. Huge pages: always?

THP can be set to `always`, `madvise` or `never`. Explain why `always` can hurt some workloads (latency spikes, memory
bloat), and how you'd decide for (a) a JVM with a 64 GB heap, (b) Redis, (c) many small short-lived processes.

<details>
<summary>Solution</summary>

**Costs of `always`:**

- **Bloat:** a process that touches one byte in a 2 MiB region gets 2 MiB of RSS.
- **Latency spikes:** allocating a huge page may trigger **direct compaction** (moving pages to create contiguous
  2 MiB of free memory) in the faulting thread, and `khugepaged` collapsing pages in the background uses CPU.
- **Copy-on-write amplification:** after `fork`, a write to one byte copies 2 MiB instead of 4 KiB (Redis's
  `BGSAVE`), so memory use and latency jump.

**Decisions:**

- **(a) JVM, 64 GB heap:** huge pages help a lot (TLB reach over a big, randomly accessed heap). Use `madvise` mode with
  `-XX:+UseTransparentHugePages`, or explicit hugetlbfs pages (`-XX:+UseLargePages`), pre-allocated to avoid
  compaction stalls.
- **(b) Redis:** its documentation recommends disabling THP (`never`), because of fork-time copy-on-write
  amplification and latency spikes.
- **(c) Many small, short-lived processes:** little benefit (small working sets, short lifetimes) and some bloat: use
  `madvise` (the default on many distributions), so only programs that ask get them.

Measure with `perf stat` TLB counters and `/proc/vmstat` (`thp_fault_alloc`, `compact_stall`) before and after.
</details>
