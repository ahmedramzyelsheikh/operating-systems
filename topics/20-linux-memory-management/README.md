# 20 · Linux memory management in practice

> Topics 15–19 built the mechanisms. This topic closes Part 4 with what you see and tune on real Linux systems: how
> to read `/proc/meminfo` (why "free" memory is low and that's fine), RSS vs PSS vs USS, **overcommit** and its three
> modes, the **OOM killer** and how it picks a victim, **memory cgroups** (`memory.max`, `memory.high`, `memory.low`),
> swap and zswap, **transparent huge pages**, **NUMA**, and **PSI** pressure metrics that tell you when memory is
> really a problem.
> Practical: `memstat`, a summary of the numbers that matter, and tests showing VSZ growing without RSS, overcommit
> accepting a 4× promise, PSS halving shared pages after fork, `oom_score_adj` making a process the preferred victim,
> and THP backing a madvised region with huge pages.

---

## 1. Reading /proc/meminfo

| Field | Meaning |
|---|---|
| `MemTotal` | Usable RAM |
| `MemFree` | Completely unused. **Low is normal**: Linux uses idle RAM as page cache |
| `MemAvailable` | **The number to watch**: an estimate of memory available for new work without swapping (free + reclaimable cache and slab) |
| `Cached`, `Buffers` | Page cache (file contents), mostly reclaimable (topic 26) |
| `Dirty`, `Writeback` | Cache pages modified and not yet written / being written |
| `AnonPages` | Anonymous memory: heaps, stacks, private copies |
| `Shmem` | tmpfs and shared memory (counted as cache, but not reclaimable without swap) |
| `Slab` (`SReclaimable`, `SUnreclaim`) | Kernel object caches (topic 18) |
| `PageTables` | Memory used by page tables (topic 16) |
| `AnonHugePages` | Anonymous memory backed by THP |
| `Committed_AS`, `CommitLimit` | Memory promised to processes vs the limit in strict mode |
| `SwapTotal`, `SwapFree` | Swap space |

`free -h` summarises these. The famous "Linux ate my RAM" confusion comes from reading `free` instead of `available`.

## 2. Per-process memory

| Metric | Counts | Where |
|---|---|---|
| **VSZ** | All virtual address space | `ps`, `VmSize` in `/proc/pid/status` |
| **RSS** | Resident pages mapped by the process, shared ones counted fully | `VmRSS`, `ps -o rss` |
| **PSS** | Resident pages, each divided by the number of processes sharing it | `/proc/pid/smaps_rollup` |
| **USS** | Pages mapped only by this process | `Private_Clean` + `Private_Dirty` in smaps |

The practical: mapping 64 MiB grows VSZ at once, but RSS only when pages are touched; after `fork`, the child's RSS
counts the 64 MiB shared copy-on-write pages fully, while its PSS counts half (66,352 kB vs 32,854 kB). Summing PSS over
processes gives a true total; summing RSS overcounts shared memory.

## 3. Overcommit

Linux lets processes allocate more memory than exists, betting that much of it will never be touched:

| `vm.overcommit_memory` | Policy |
|---|---|
| **0** (default) | Heuristic: refuse only allocations that are obviously impossible |
| **1** | Always allow (some scientific codes and Redis recommend this, to make `fork` reliable) |
| **2** | Strict: total commitments ≤ `CommitLimit` = swap + RAM × `overcommit_ratio` (or `overcommit_kbytes`) |

`MAP_NORESERVE` mappings aren't counted in modes 0 and 1: the practical maps 4 × (RAM + swap) successfully. The
**consequence**: allocation can succeed, and the failure comes later, at **first touch**, when there's no page to give.
That's what the OOM killer handles. In strict mode, `malloc` returns NULL instead, but programs then fail when they
would have been fine, and `fork` of a big process may fail.

## 4. The OOM killer

When reclaim can't free enough memory for an allocation, the kernel picks a process and kills it with SIGKILL:

* **Score:** roughly the process's memory footprint (RSS + swap + page tables) as a proportion of available memory,
  scaled to 0–1000, plus `oom_score_adj` (−1000 to +1000). Read it in `/proc/pid/oom_score`.
* `oom_score_adj = -1000` exempts a process (critical daemons, `sshd`). Unprivileged processes can only **raise** it
  (volunteer); the practical raises it to +500 and sees its score jump from 666 to 1000.
* The kernel logs `Out of memory: Killed process 1234 (java)` with a memory report in `dmesg`.
* In a **cgroup** that hits `memory.max`, the OOM killer only considers processes in that cgroup
  (`memory.oom.group = 1` kills the whole group together, which suits containers).
* **User-space OOM killers** (systemd-oomd, Facebook's oomd, Android's lmkd) act earlier, using PSI, before the system
  thrashes for minutes.

## 5. Memory cgroups (v2)

| File | Effect |
|---|---|
| `memory.current` | Current usage of the cgroup (anonymous + page cache + kernel memory charged to it) |
| `memory.max` | Hard limit: over it → reclaim, then OOM kill in the cgroup |
| `memory.high` | Throttling limit: over it → the cgroup's tasks are slowed and pushed into reclaim, no OOM |
| `memory.low`, `memory.min` | Protection: memory below these isn't reclaimed (best effort / guaranteed) when others need memory |
| `memory.swap.max` | Swap limit |
| `memory.stat` | Detailed breakdown (anon, file, slab, faults, reclaim) |
| `memory.pressure` | PSI for this cgroup |
| `memory.events` | Counts of `high`, `max` and `oom_kill` events |

Kubernetes memory limits map to `memory.max` (and requests to protection and scheduling): a container exceeding its
limit is OOM-killed (`OOMKilled` status), which is why page cache that's charged to a container matters, and why
`memory.high` is a gentler alternative.

## 6. Swap, zswap and zram

* **Swap** lets the kernel evict cold anonymous pages and keep more useful data in RAM. A little swap usage is healthy.
  Swap *activity* under load is the problem (topic 17).
* **zswap:** a compressed in-RAM cache in front of a swap device: pages are compressed first, and only written to disk
  if the pool fills.
* **zram:** a compressed block device in RAM used as swap: common on phones, Chromebooks and some distributions (Fedora
  enables it by default).
* `vm.swappiness` (0–200) biases reclaim towards anonymous (swap) or file pages.

## 7. Transparent huge pages

THP (topic 16) automatically uses 2 MiB pages for anonymous memory: `always`, `madvise` (only regions marked with
`MADV_HUGEPAGE`, the default on many distributions) or `never`, in `/sys/kernel/mm/transparent_hugepage/enabled`. The
practical madvises a 2 MiB-aligned 8 MiB region and sees `AnonHugePages` go from 0 to 8,192 kB. `khugepaged` collapses
small pages into huge ones in the background. Watch `/proc/vmstat` (`thp_fault_alloc`, `thp_collapse_alloc`,
`compact_stall`) when diagnosing latency. Linux 6.8+ also supports **multi-size THP** (mTHP: 16 KiB–1 MiB folios).

## 8. NUMA

On multi-socket servers, each socket has local memory, and remote memory costs ~1.5–2× more. Linux allocates on the
local node by default ("first touch"), and **automatic NUMA balancing** migrates pages towards the threads that use
them. Tools: `numactl --hardware`, `numastat -p <pid>`, `numactl --cpunodebind=0 --membind=0 prog`. A process using more
memory than one node has, or threads migrating across sockets, pays the remote-access penalty. **Memory tiering**
(CXL memory, persistent memory) extends the idea to slower memory tiers, with the kernel promoting hot pages (TPP,
Meta 2023).

## 9. PSI: is memory actually a problem?

`/proc/pressure/memory` (and `memory.pressure` per cgroup):

```text
some avg10=2.04 avg60=0.75 avg300=0.40 total=4123456
full avg10=0.00 avg60=0.00 avg300=0.00 total=23456
```

* **some:** the share of time at least one task was stalled on memory (reclaim, swap-in, refaults).
* **full:** the share of time **all** non-idle tasks were stalled: the machine is doing no useful work.

Unlike free memory or swap usage, PSI measures the **cost** of memory shortage directly. Alert on it, and let systemd-oomd
act on it.

## 10. Pitfalls

* **Alerting on MemFree.** Use MemAvailable and PSI.
* **Summing RSS** across processes or containers.
* **No swap at all**: the kernel can only reclaim file pages, so under pressure it thrashes on code pages before the
  OOM killer finally acts.
* **Container limits that ignore the page cache** charged to the cgroup, or the JVM/Go runtime not knowing the cgroup
  limit (modern runtimes read it).
* **THP `always` for latency-sensitive services** (topic 16).
* **`overcommit_memory = 2` without enough swap**: random allocation failures.

## 11. Check your understanding

1. Why is low `MemFree` usually fine? Which field should you watch instead?
2. Explain VSZ, RSS, PSS and USS. Which one should you sum across processes?
3. What are the three overcommit modes? When does an overcommitted allocation fail?
4. How does the OOM killer choose a victim, and how can you influence it?
5. Compare `memory.max` and `memory.high` in cgroup v2.
6. What do PSI's "some" and "full" lines mean?

## 12. Practical

`practical/` (`make test`):

| File | Shows |
|---|---|
| `kv.h` | reading `Key: value` fields from `/proc` |
| `memstat.c` | the key `/proc/meminfo` fields, overcommit mode, swappiness and PSI |
| `test_memstat.c` | VSZ grows at mmap time, RSS when touched; a `MAP_NORESERVE` promise of 4 × (RAM+swap); RSS vs PSS after fork; `oom_score_adj` raising `oom_score`; THP huge pages for a madvised region; a PSI line |

```bash
make -C topics/20-linux-memory-management/practical test
topics/20-linux-memory-management/practical/bin/memstat
```

## References

* `man 5 proc` (meminfo, smaps, oom_score), `man 7 cgroups`; docs.kernel.org: "Control Group v2" (memory controller),
  "Overcommit Accounting", "Transparent Hugepage Support", "PSI — Pressure Stall Information", "NUMA Memory Policy".
* Brendan Gregg, *Systems Performance*, 2nd ed., ch. 7 "Memory".
* Chris Down, "In defence of swap: common misconceptions" (2018) and his talks on memory management with cgroups.
* Hasan Al Maruf et al., "TPP: Transparent Page Placement for CXL-Enabled Tiered-Memory" (ASPLOS 2023).
* Johannes Weiner, PSI and cgroup memory controller design documents and talks (LPC).
