# 16 · Paging and TLBs

> Topic 15 described the address space; this topic shows how the hardware makes it real. Memory is split into
> fixed-size **pages** (4 KiB, plus 2 MiB and 1 GiB huge pages), and a per-process **page table** maps each virtual
> page to a physical frame, with permission bits. Because a 64-bit address space would need a gigantic flat table,
> tables are **multi-level** (4 or 5 levels on x86-64), walked by the MMU on every access, which would be far too
> slow without the **TLB**, a small cache of recent translations. This topic covers the x86-64 format, page-table
> entries and their bits, the walk, the TLB and its reach, huge pages, TLB shootdowns, PCIDs, and the memory cost of
> page tables.
> Practical: a software MMU with x86-64-style 4-level tables, permission faults, 2 MiB huge pages and an LRU TLB,
> tested against exact miss counts, plus a check on the real kernel through `/proc/self/pagemap`.

---

## 1. Pages and frames

Virtual memory is divided into **pages**, physical memory into **frames** of the same size. A virtual address splits
into a **virtual page number** (VPN) and an **offset** within the page; translation replaces the VPN with a **physical
frame number** (PFN) and keeps the offset.

Fixed-size pages avoid the external fragmentation of segmentation: any free frame can hold any page. The cost is
internal fragmentation (on average half a page wasted per region) and the size of the tables.

## 2. Why multi-level

A 48-bit address space with 4 KiB pages has 2³⁶ pages. A flat table of 8-byte entries would need **512 GiB per
process**. But address spaces are sparse: a process uses a few regions scattered across the range. Multi-level tables
only allocate the parts that are used.

x86-64 (4-level) splits a 48-bit virtual address into four 9-bit indices and a 12-bit offset:

```mermaid
flowchart LR
  VA["virtual address<br/>47..39 | 38..30 | 29..21 | 20..12 | 11..0"]
  CR3[CR3] --> PML4["PML4<br/>512 entries"]
  PML4 -- "bits 47..39" --> PDPT["PDPT<br/>512 entries"]
  PDPT -- "bits 38..30" --> PD["PD<br/>512 entries"]
  PD -- "bits 29..21" --> PT["PT<br/>512 entries"]
  PT -- "bits 20..12" --> F["4 KiB frame"]
  F -- "+ offset bits 11..0" --> PA[physical address]
  PD -. "PS bit set: 2 MiB page" .-> H["2 MiB frame"]
```

Each table is one 4 KiB page holding 512 entries (9 bits of index). The practical's `walk` decomposes
`0x00007f123456789a` into indices 254, 72, 418, 359 and offset `0x89a`.

* With **5-level paging** (`la57`), a PML5 level adds 9 more bits (57-bit addresses).
* **Arm64** uses the same idea (4 KiB, 16 KiB or 64 KiB granules; 3 or 4 levels). **RISC-V** has Sv39, Sv48 and Sv57.
* The top-level table's physical address is in **CR3** (x86), `TTBR0_EL1`/`TTBR1_EL1` (Arm, separate for user and
  kernel halves), or `satp` (RISC-V). Switching processes means loading a new root.

## 3. Page-table entries

| Bit | Name | Meaning |
|---|---|---|
| 0 | P (present) | The translation is valid; if 0, an access raises a **page fault** |
| 1 | R/W | Writable |
| 2 | U/S | User-accessible (otherwise supervisor only) |
| 5 | A (accessed) | Set by hardware on access, used by page replacement (topic 17) |
| 6 | D (dirty) | Set by hardware on write, so the kernel knows which pages to write back |
| 7 | PS | In a PD (or PDPT) entry: this maps a 2 MiB (1 GiB) page directly |
| 8 | G (global) | Kept in the TLB across CR3 switches (kernel mappings) |
| 12–51 | PFN | Physical frame address |
| 63 | NX | No-execute |

A non-present entry's other bits are free for the kernel: Linux stores **swap locations** there (topic 17), and uses
"not present" tricks for NUMA balancing and userfaultfd.

## 4. The walk and its cost

On a TLB miss, the hardware page walker reads one entry per level: **four dependent memory reads** (five with la57)
before the actual access. Page-walk caches (PWCs, caching upper-level entries) and the data caches help, but a miss
that goes to DRAM at every level costs hundreds of nanoseconds. With virtualization, nested paging multiplies this:
up to 24 reads per miss (topic 35).

## 5. The TLB

The **translation lookaside buffer** caches recent VPN → PFN translations with their permissions. Typical modern cores:
a 64-entry L1 dTLB, a few dozen-entry L1 iTLB, and a 1,500–3,000-entry unified L2 TLB (STLB), with separate or shared
entries for huge pages. Hit rates are usually above 99%, thanks to locality.

**TLB reach** = entries × page size. With 4 KiB pages, 64 entries cover only 256 KiB, and 2,048 L2 entries cover 8 MiB.
The practical sweeps 64 MiB twice: with 4 KiB pages, **every** page misses (32,768 misses), while with 2 MiB pages, 32
entries cover the whole range (**32 misses**, and each walk is one level shorter). Topic 02's latency table shows the
same effect on real hardware: the step around 8 MiB is TLB reach.

## 6. Huge pages

| Size (x86-64) | Level | Covers |
|---|---|---|
| 4 KiB | PT | Default |
| 2 MiB | PD (PS bit) | 512 × 4 KiB |
| 1 GiB | PDPT (PS bit) | 512 × 2 MiB |

**Benefits:** fewer TLB misses, shorter walks, smaller page tables. **Costs:** internal fragmentation, slower
allocation and zeroing, and finding 2 MiB of physically contiguous free memory can require compaction. Linux offers
**hugetlbfs** (reserved pools, explicit `MAP_HUGETLB`) and **transparent huge pages** (THP), where the kernel uses 2 MiB
pages automatically when it can (topic 20). Databases, JVMs and VMs benefit most.

## 7. Keeping the TLB coherent

The TLB is a cache that the hardware does **not** keep coherent with the page tables. When the kernel changes or
removes a mapping, it must invalidate stale entries:

* On the local CPU: `invlpg addr` (one page), or reloading CR3 (everything non-global).
* On other CPUs running the same address space: a **TLB shootdown**: send an inter-processor interrupt to each, and
  wait for them to invalidate. That's expensive (microseconds), which is why `munmap` and `mprotect` on big
  multithreaded processes can be slow, and why the kernel batches shootdowns.

The practical shows why: after unmapping a page, the TLB entry must be invalidated, or the old translation would keep
working.

**PCIDs** (x86, 12-bit process-context IDs; ASIDs on Arm and RISC-V) tag TLB entries with an address-space ID, so a
context switch doesn't have to flush the TLB. They became essential with KPTI (topic 37), which switches page tables
on every system call.

## 8. The memory cost of page tables

Mapping one 4 KiB page from scratch needs **four** table pages (16 KiB). Mapping 512 contiguous pages still needs only
four, because they share one PT. But 64 pages spread 1 GiB apart need **130** table pages in the practical: a PD and a
PT for every gigabyte. Sparse layouts and many processes add up: 1,000 processes each mapping a 1 GiB shared region
with 4 KiB pages spend about 2 MiB of page tables each (2 GiB in total). Huge pages, or sharing page tables (hugetlbfs
on some architectures), reduce it.

## 9. Seeing it on Linux

* `/proc/<pid>/pagemap`: one 64-bit entry per virtual page. Bit 63 = present, bit 62 = swapped, bits 0–54 = PFN (zeroed
  for unprivileged readers since Linux 4.0, to mitigate Rowhammer). The practical checks that a page becomes present
  only after it's touched.
* `/proc/meminfo`: `PageTables:` (memory used by page tables).
* `perf stat -e dTLB-load-misses,iTLB-load-misses,dtlb_load_misses.walk_completed`: TLB behaviour of a program.
* `/proc/<pid>/smaps`: `AnonHugePages:` per mapping.

## 10. Pitfalls

* **Random access over huge data with 4 KiB pages**: TLB misses dominate (hash tables, graphs). Use huge pages, or
  improve locality.
* **Frequent `mprotect`/`munmap` in multithreaded programs**: TLB shootdowns to every CPU.
* **Forgetting that 2 MiB pages need 2 MiB alignment.**
* **Assuming page size is 4 KiB everywhere**: Apple silicon uses 16 KiB, some Arm servers 64 KiB. Use
  `sysconf(_SC_PAGESIZE)`.

## 11. Check your understanding

1. Why are page tables multi-level? How much memory would a flat table need on x86-64?
2. Decompose a virtual address into its four indices and offset.
3. List the important PTE bits, and who sets the accessed and dirty bits.
4. What is TLB reach? Why do huge pages help, and what do they cost?
5. What is a TLB shootdown, and when does the kernel need one?
6. How do PCIDs/ASIDs make context switches cheaper?

## 12. Practical

`practical/` (`make test`):

| File | Shows |
|---|---|
| `pt.c`, `pt.h` | 4-level page tables in simulated physical memory; map/unmap 4 KiB and 2 MiB pages; translation with U/W/NX checks, accessed/dirty bits, canonical-address checks; a 64-entry LRU TLB |
| `walk.c` | the index decomposition of an address, and its translation |
| `test_paging.c` | exact indices; offsets; not-present, protection, non-canonical, user/supervisor and NX faults; page-table pages for dense vs sparse mappings (4 vs 130); TLB misses for 4 KiB vs 2 MiB pages (32,768 vs 32); invalidation after unmap; present bits in the real `/proc/self/pagemap` |

```bash
make -C topics/16-paging-and-tlbs/practical test
topics/16-paging-and-tlbs/practical/bin/walk 0x7ffd12345678
```

## References

* OSTEP ch. 18 "Paging: Introduction", ch. 19 "Translation Lookaside Buffers", ch. 20 "Paging: Smaller Tables".
* Intel SDM Vol. 3A, ch. 4 "Paging"; AMD APM Vol. 2, ch. 5; *The RISC-V Privileged Architecture*, "Supervisor-Level ISA"
  (Sv39/48/57).
* xv6 book, ch. 3 "Page tables" (RISC-V Sv39 in a teaching kernel).
* docs.kernel.org: "Page Tables" (mm), "x86_64 Memory Management", and "Examining Process Page Tables" (pagemap).
* Abhishek Bhattacharjee & Daniel Lustig, *Architectural and Operating System Support for Virtual Memory* (Synthesis
  Lectures, 2017).
* Juan Navarro et al., "Practical, Transparent Operating System Support for Superpages" (OSDI 2002).
