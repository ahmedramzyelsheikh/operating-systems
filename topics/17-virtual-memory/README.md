# 17 · Virtual memory

> Paging (topic 16) makes it possible to keep only **part** of each process in RAM: pages that aren't present cause a
> **page fault**, and the kernel brings them in on demand, from a file, from swap, or as a fresh zero page. This
> topic covers the page-fault path (minor vs major faults), demand paging and zero pages, swapping, **page replacement**
> (OPT, FIFO, LRU, the clock algorithm, and Linux's active/inactive lists and **MGLRU**), the working-set model,
> **thrashing**, and how to observe all of it on Linux.
> Practical: a replacement simulator that reproduces the textbook fault counts exactly (FIFO 15, LRU 12, OPT 9),
> demonstrates Belady's anomaly and LRU's worst case, and a test that counts the real kernel's page faults as a process
> touches, re-touches and discards memory.

---

## 1. Page faults

When the MMU finds a non-present entry (or a permission violation), it raises a **page fault**, and the kernel's handler
(`handle_mm_fault`) decides what to do based on the VMA (topic 15) containing the address:

```mermaid
flowchart TB
  F[page fault at address A] --> V{A inside a VMA<br/>with the right permissions?}
  V -- no --> SEGV[SIGSEGV]
  V -- yes --> K{what kind?}
  K -- anonymous, never touched --> Z[allocate a zeroed frame<br/>minor fault]
  K -- file-backed, in page cache --> PC[map the cached page<br/>minor fault]
  K -- file-backed, not cached --> IO[read from disk<br/>major fault]
  K -- swapped out --> SW[read from swap<br/>major fault]
  K -- write to a copy-on-write page --> COW[copy the page<br/>minor fault, topic 19]
  Z & PC & IO & SW & COW --> R[update the PTE, return; the instruction re-executes]
```

* **Minor fault:** no I/O needed (zero-fill, page already in the page cache, copy-on-write). Costs about 1 µs or less.
* **Major fault:** the data must be read from storage. Costs ~100 µs on NVMe, ~10 ms on a hard disk: 4–5 orders of
  magnitude more.

The practical counts them: touching 2,000 fresh anonymous pages causes exactly 2,000 minor faults; touching them again
causes 0; after `madvise(MADV_DONTNEED)`, the next touch faults again, and the pages come back zero-filled.

## 2. Demand paging

Nothing is loaded until it's used. `exec` maps the program's file but reads no code (topic 32); `malloc(1 GiB)` maps
memory but allocates no frames (topic 15). Reads of never-written anonymous memory map the shared **zero page**
read-only, and the first write gives the process its own frame. Benefits: fast start-up, and only the working set
occupies RAM. Costs: faults spread across execution, and overcommitted memory may not exist when finally touched
(topic 20).

## 3. Swapping

When RAM runs short, the kernel **evicts** pages:

* **Clean file-backed pages** (unmodified code, cached file data) can be dropped: they can be re-read from the file.
* **Dirty file pages** must be written back first (topic 26).
* **Anonymous pages** (heap, stack) have no file, so they go to **swap** (a partition, a swap file, or compressed RAM
  with **zram**/**zswap**). The swap location is stored in the non-present PTE.

## 4. Page replacement

Which page should leave? The goal is to minimise future faults.

| Policy | Rule | Notes |
|---|---|---|
| **OPT** (Belady, 1966) | Evict the page used furthest in the future | Optimal, impossible online: a yardstick for simulations |
| **FIFO** | Evict the oldest loaded page | Simple; ignores use; suffers **Belady's anomaly** |
| **LRU** | Evict the least recently used page | Good approximation of OPT thanks to locality; exact LRU is too expensive in hardware |
| **Clock** (second chance) | A hand sweeps frames; a referenced page gets its bit cleared and a second chance, an unreferenced one is evicted | Uses the hardware accessed bit; the basis of real implementations |
| **Random** | Evict any page | Surprisingly robust: no pathological cases |

The practical's table for the classic *Operating System Concepts* reference string:

```text
frames    1   2   3   4   5   6
FIFO     20  15  15  10   9   6
LRU      20  17  12   8   7   6
CLOCK    20  15  14   9   9   6
OPT      20  13   9   8   7   6
```

**Belady's anomaly:** with FIFO, the string 1 2 3 4 1 2 5 1 2 3 4 5 causes **9 faults with 3 frames and 10 with 4**.
More memory, more faults. LRU and OPT are **stack algorithms** (the set of pages in memory with k frames is always a
subset of the set with k+1), so they never suffer from it.

**LRU's worst case:** a loop over N+1 pages with N frames evicts exactly the page needed next, so every access faults
(1000 out of 1000 in the practical), while random replacement faults only ~12% of the time. Big sequential scans
(backups, `grep -r`) are the real-world version: they flush useful pages out of an LRU cache. Real systems use scan
resistance (two lists, frequency information).

## 5. Linux's reclaim

Linux keeps pages on LRU lists per memory cgroup and NUMA node:

* **Classic design:** an **inactive** list and an **active** list, for file and anonymous pages separately. New pages
  enter inactive; a second access promotes to active; reclaim takes from the tail of inactive, and demotes from active
  to keep the balance. This makes one-time scans age out without evicting the hot set.
* **MGLRU** (multi-gen LRU, Linux 6.1, enabled by default on many distributions and on Android/Chrome OS): pages are
  grouped into **generations** by age; aging walks page tables to harvest accessed bits efficiently, and eviction takes
  the oldest generation. It reduced kswapd CPU and improved latency on memory-constrained devices.
* **Who reclaims:** `kswapd` (a background thread per node, woken when free memory drops below the low watermark), and
  **direct reclaim** in the allocating process when memory is critically low (a source of latency spikes).
* **`vm.swappiness`** biases reclaim between anonymous pages (swap) and file pages.

## 6. Working sets and thrashing

Denning's **working set** W(t, Δ) is the set of pages a process referenced in the last Δ time units. If the sum of all
running processes' working sets exceeds RAM, every process keeps faulting pages that another process just evicted:
**thrashing**. CPU utilisation collapses while the disk is saturated.

**Remedies:** run fewer processes (the OS can suspend some, or the OOM killer kills one, topic 20), add RAM, reduce the
working set, or limit memory per cgroup so one workload can't thrash the others. Linux's **PSI** (pressure stall
information, `/proc/pressure/memory`) measures the time tasks spend stalled on memory, the direct thrashing signal that
tools like systemd-oomd act on.

## 7. Observing it

```bash
/usr/bin/time -v prog            # "Major (requiring I/O) page faults" and "Minor (reclaiming a frame) page faults"
ps -o min_flt,maj_flt -p PID
vmstat 1                         # si/so: swap-in/swap-out per second
sar -B 1                         # pgfault/s, majflt/s, pgscank/s (kswapd), pgsteal/s
cat /proc/pressure/memory        # some/full stall percentages
perf trace -F all prog           # page faults as events
```

## 8. Pitfalls

* **Treating swap usage as the problem**: swapped-out cold pages are fine. Swap **activity** (si/so) under load and
  PSI stalls are the problem.
* **Disabling swap completely** on servers: under pressure, the kernel can only drop file pages (including your code),
  which leads to thrashing on the page cache, then the OOM killer.
* **Latency-sensitive services hit by major faults**: lock critical memory (`mlock`), pre-fault it (`MAP_POPULATE`),
  or keep the working set in RAM.
* **Huge sequential scans** evicting the hot set (use `posix_fadvise(POSIX_FADV_DONTNEED)` or `O_DIRECT` for one-off
  scans, topic 26).

## 9. Check your understanding

1. Walk through a page fault from the MMU to the re-executed instruction. When is it minor, and when major?
2. What does demand paging mean for `exec` and for `malloc`?
3. Compute FIFO, LRU and OPT faults for a short reference string by hand.
4. What is Belady's anomaly, and why can't it happen with LRU?
5. How does the clock algorithm approximate LRU with one bit per page?
6. What is thrashing, and how does PSI help detect it?

## 10. Practical

`practical/` (`make test`):

| File | Shows |
|---|---|
| `repl.c`, `repl.h` | FIFO, LRU, Clock (second chance), OPT and Random over a reference string |
| `replace.c` | a fault table for 1–6 frames on the classic reference string |
| `test_vm.c` | FIFO 15 / LRU 12 / OPT 9; Belady's anomaly (9 → 10 faults) and its absence in LRU; LRU's loop pathology vs random; real minor faults on first touch, none on re-touch, and again after `MADV_DONTNEED` |

```bash
make -C topics/17-virtual-memory/practical test
topics/17-virtual-memory/practical/bin/replace
```

## References

* OSTEP ch. 21 "Beyond Physical Memory: Mechanisms" and ch. 22 "Beyond Physical Memory: Policies" (with `paging-policy.py`).
* L. A. Belady, "A Study of Replacement Algorithms for a Virtual-Storage Computer" (*IBM Systems Journal*, 1966).
* Peter Denning, "The Working Set Model for Program Behavior" (SOSP 1967, *CACM* 1968); "Thrashing: Its Causes and
  Prevention" (1968).
* docs.kernel.org: "Multi-Gen LRU", "PSI — Pressure Stall Information", `admin-guide/sysctl/vm.rst`.
* Mel Gorman, *Understanding the Linux Virtual Memory Manager* (2004; old code, still clear on the ideas);
  Lorenzo Stoakes, *The Linux Memory Manager* (No Starch, early access).
* Song Jiang & Xiaodong Zhang, "LIRS" (SIGMETRICS 2002); Nimrod Megiddo & Dharmendra Modha, "ARC" (FAST 2003).
