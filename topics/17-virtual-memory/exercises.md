# 17 · Exercises — Virtual memory

---

## 🟢 Basic

### B1. Count faults

Reference string 1 2 3 1 4 2 5 1 2 3, with 3 frames. Count faults for FIFO, LRU and OPT.

<details>
<summary>Solution</summary>

**FIFO:** 1F 2F 3F 1h 4F(evicts 1) 2h 5F(evicts 2) 1F(evicts 3) 2F(evicts 4) 3F(evicts 5) → **8**.

**LRU:** 1F 2F 3F 1h 4F(evicts 2, LRU) 2F(evicts 3) 5F(evicts 1) 1F(evicts 4) 2h 3F(evicts 5) → **8**.

**OPT:** 1F 2F 3F 1h 4F (next uses: 1 at t=7, 2 at t=5, 3 at t=9 → evict 3) 2h 5F (next: 1 at 7, 2 at 8, 4 never → evict
4) 1h 2h 3F → **6**.

Check with `simulate()` in the practical.
</details>

### B2. Minor or major?

Classify: (a) first write to a freshly `malloc`ed page; (b) running a program whose code is in the page cache; (c) the
first access to a page that was swapped out; (d) reading a file region that was never read before through `mmap`;
(e) a write to a copy-on-write page after `fork`.

<details>
<summary>Solution</summary>

(a) Minor (zero-fill). (b) Minor (map the cached page). (c) Major (swap-in I/O). (d) Major (read from disk; readahead may
make the following pages minor). (e) Minor (copy in memory).
</details>

### B3. Read vmstat

`vmstat 1` shows `si 0 so 0` with 2 GB of swap used. Another machine shows `si 1500 so 2200` and 80% `wa`. Which one has
a memory problem?

<details>
<summary>Solution</summary>

The second. The first has cold pages sitting in swap, with no swap traffic: harmless, and it frees RAM for useful data.
The second is actively swapping pages in and out while CPUs wait on I/O: classic **thrashing**. Check
`/proc/pressure/memory`, find which processes or cgroups need memory, and reduce the load or add memory.
</details>

---

## 🟡 Medium

### M1. Implement the clock by hand

With 3 frames and the clock algorithm (new pages enter with the reference bit set), trace the string 1 2 3 4 1 2 5 1 2 3 4 5:
show the frames, reference bits and hand position at each fault, and count faults.

<details>
<summary>Solution</summary>

Notation: frames [page/bit], hand position ^.

1. 1F → [1/1, -, -]; 2F → [1/1, 2/1, -]; 3F → [1/1, 2/1, 3/1], hand at 0.
2. 4F: the hand clears 1, 2, 3 (all referenced) and comes back to frame 0 → evict 1 → [4/1, 2/0, 3/0], hand → 1.
3. 1F: frame 1 (2/0) → evict 2 → [4/1, 1/1, 3/0], hand → 2.
4. 2F: frame 2 (3/0) → evict 3 → [4/1, 1/1, 2/1], hand → 0.
5. 5F: clears 4, 1, 2 → evict 4 at frame 0 → [5/1, 1/0, 2/0], hand → 1.
6. 1 hit → [5/1, 1/1, 2/0]. 2 hit → [5/1, 1/1, 2/1].
7. 3F: hand at 1: clear 1, clear 2, clear 5, back to frame 1 (1/0) → evict 1 → [5/0, 3/1, 2/0], hand → 2.
8. 4F: frame 2 (2/0) → evict 2 → [5/0, 3/1, 4/1], hand → 0.
9. 5 hit → [5/1, 3/1, 4/1].

Total: **9 faults**, the same as FIFO here (with all bits set, the clock degenerates to FIFO). Run `simulate(CLOCK, ...)`
to confirm.
</details>

### M2. Latency spikes from direct reclaim

A latency-sensitive service shows occasional 200 ms stalls. `perf` and `/proc/vmstat` show `allocstall` increasing
during the stalls. Explain, and propose fixes.

<details>
<summary>Solution</summary>

`allocstall` counts **direct reclaim**: an allocating task found free memory below the minimum watermark, and had to
reclaim pages itself (scanning LRU lists, writing back dirty pages, maybe waiting for I/O) before its allocation could
succeed. The request stalls for that long.

**Fixes:**

- Keep more headroom: raise `vm.min_free_kbytes` or `vm.watermark_scale_factor`, so kswapd starts earlier and works in
  the background.
- Reduce memory pressure: limit page cache growth from batch jobs (cgroup `memory.high` on the noisy neighbour),
  drop caches of one-off scans (`POSIX_FADV_DONTNEED`).
- Pre-fault and lock the service's critical memory (`mlockall`, `MAP_POPULATE`).
- Give the service its own cgroup with `memory.low`/`memory.min` protection.
- Check whether THP compaction is the culprit (`compact_stall` in vmstat; topic 16's A2).
</details>

### M3. Working set estimation

How would you estimate the working set of a running process on Linux without modifying it? Name two mechanisms.

<details>
<summary>Solution</summary>

1. **Idle page tracking** (`/sys/kernel/mm/page_idle/bitmap`): mark all of the process's pages idle (using
   `/proc/<pid>/pagemap` to find the PFNs, which needs root), wait an interval, then check which pages were accessed
   since. Those pages are the working set for that interval.
2. **`/proc/<pid>/clear_refs` + `smaps`:** writing `1` clears the referenced bits of the process's pages; after an
   interval, `Referenced:` in `smaps` shows how much memory was touched.
3. **DAMON** (data access monitoring, Linux 5.15+): region-based sampling of accesses with low overhead, exposed through
   sysfs and the `damo` tool, usable for proactive reclaim.
4. **Experiment:** shrink the process's cgroup `memory.high` gradually until major faults and PSI stalls rise; the knee
   is the working set.
</details>

---

## 🔴 Advanced

### A1. Implement LRU-2 (or a two-list scheme)

Add a policy to `repl.c` that resists scans: pages enter an "inactive" list and are promoted to "active" on a second
reference; evictions come from inactive first. Compare it with LRU on a workload that mixes a hot set of 50 pages
(accessed repeatedly) with a one-off scan of 500 pages, using 80 frames.

<details>
<summary>Solution</summary>

**Implementation:** keep two LRU-ordered lists (or stamps plus a flag). On a miss, insert into inactive. On a hit in
inactive, move to active (the head). Evict from the inactive tail; if inactive is empty, demote the active tail to
inactive. Keep the active list bounded (e.g. at most 2/3 of the frames) by demoting when it grows too big.

**Workload:** interleave accesses to the hot set (50 pages) with the scan (500 distinct pages, each touched once).

- **LRU:** the scan pages are "recently used", so they push hot pages out, and the hot set faults again after the scan:
  roughly 500 + 50 + (refaults of the hot set) faults.
- **Two lists:** scan pages are touched only once, so they stay inactive and get evicted among themselves. The hot set
  lives in active and survives: about 500 + 50 faults, with no refaults.

This is the idea behind Linux's active/inactive lists, 2Q, ARC and LIRS, and why MGLRU tracks generations.
</details>

### A2. The cost of a major fault on NVMe

A major fault on a modern NVMe SSD takes ~100 µs. A minor fault ~0.5 µs. A memory access ~100 ns. If 1 in 10,000
memory accesses causes a major fault, and the rest hit memory, compute the effective access time. What miss rate keeps
the slowdown under 10%?

<details>
<summary>Solution</summary>

**Effective access time** = 0.9999 × 100 ns + 0.0001 × 100,000 ns ≈ 99.99 + 10 = **~110 ns**: a 10% slowdown from one
fault per 10,000 accesses.

For a slowdown under 10%: p × 100,000 ns < 10 ns → **p < 10⁻⁴**, i.e. fewer than 1 major fault per 10,000 accesses.
With a hard disk (10 ms), the same 10% budget needs p < 10⁻⁶. Even a tiny fault rate matters, which is why systems
with working sets larger than RAM fall off a cliff, and why the OS works so hard on replacement.
</details>
