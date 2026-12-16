# 20 · Exercises — Linux memory management in practice

---

## 🟢 Basic

### B1. Read free -h

```text
               total        used        free      shared  buff/cache   available
Mem:            31Gi        12Gi       512Mi       1.0Gi        18Gi        17Gi
Swap:          8.0Gi       200Mi       7.8Gi
```

Is this machine short of memory?

<details>
<summary>Solution</summary>

No. Only 512 MiB is completely free, but 18 GiB is buffer/page cache, most of it reclaimable, and `available` says 17 GiB
can be used without swapping. 200 MiB in swap is just cold pages. Check `/proc/pressure/memory` and `vmstat` si/so to be
sure; if they're near zero, all is well.
</details>

### B2. Which metric?

Which metric answers each question? (a) How much RAM would I get back by killing this process? (b) How much RAM do
these 40 worker processes use in total? (c) How much address space has this process reserved? (d) Is this container
about to be OOM-killed?

<details>
<summary>Solution</summary>

(a) **USS** (private memory). (b) The **sum of PSS** (or the cgroup's `memory.current`). (c) **VSZ**. (d) The cgroup's
`memory.current` compared with `memory.max`, plus `memory.events` and `memory.pressure`.
</details>

### B3. Overcommit mode

A program calls `malloc(64 GB)` on a 16 GB machine with 4 GB of swap. What happens in each overcommit mode?

<details>
<summary>Solution</summary>

- **Mode 0 (heuristic):** usually **refused** (NULL): a single allocation larger than RAM + swap is "obviously" impossible.
  (Many smaller allocations adding up to 64 GB would succeed.)
- **Mode 1 (always):** **succeeds**. The program is OOM-killed (or another process is) if it touches more than the
  machine can provide.
- **Mode 2 (strict):** refused unless it fits under `CommitLimit` (swap + RAM × `overcommit_ratio`, 4 + 8 = 12 GB with the
  default 50%) together with existing commitments.
</details>

---

## 🟡 Medium

### M1. The OOM-killed container

A Kubernetes pod with a 2 GiB memory limit keeps getting `OOMKilled`, but the application's own metrics say its heap is
only 1.2 GiB. List the likely explanations and how to check each.

<details>
<summary>Solution</summary>

1. **Non-heap memory:** thread stacks, JIT code caches, direct/off-heap buffers, native libraries, GC overhead. Check
   `smaps_rollup` or the runtime's native memory tracking (e.g. JVM NMT).
2. **Page cache charged to the cgroup:** the pod writes or reads large files; their cache pages count towards
   `memory.current`. Usually reclaimable, but dirty pages and tmpfs (`emptyDir` with `medium: Memory`) aren't. Check
   `memory.stat` (`file`, `file_dirty`, `shmem`).
3. **The runtime doesn't respect the limit** (an old JVM or another runtime sizing its heap from the host's RAM). Check
   the effective max heap and container awareness flags.
4. **Kernel memory** charged to the cgroup (socket buffers, many open files and dentries). Check `kernel` and `sock` in
   `memory.stat`.
5. **Spikes** between metric samples. Check `memory.events` (`max`, `oom_kill`) and `memory.peak`.

Fixes: right-size the limit, cap the runtime's non-heap pools, limit tmpfs, or use `memory.high` to throttle before the
hard limit.
</details>

### M2. Protecting a database

A machine runs a database and batch jobs. When batch jobs run, the database's page cache gets evicted, and its latency
doubles. Design the cgroup settings to fix this.

<details>
<summary>Solution</summary>

Put each in its own cgroup:

- **Database:** `memory.low` (or `memory.min` for a hard guarantee) set to its working set, e.g. 24 GiB. The kernel then
  avoids reclaiming its memory (including its page cache) while other cgroups have reclaimable memory.
- **Batch:** `memory.high` set to what you can spare (e.g. 8 GiB), so its own page cache is reclaimed first and it's
  throttled instead of pushing the database out. Optionally also a `memory.max` with `memory.oom.group = 1`.
- **Batch I/O:** use `POSIX_FADV_DONTNEED` or `O_DIRECT` for one-off scans if you control the code.

**Verify:** the database's `memory.pressure` and refault counters (`workingset_refault` in `memory.stat`) should stay low
while batch runs.
</details>

### M3. NUMA penalty

A single-process in-memory database on a 2-socket server is 30% slower than on a 1-socket machine with the same core
count. `numastat -p` shows half its memory on each node. Explain and fix.

<details>
<summary>Solution</summary>

Threads run on both sockets, but each memory page lives on one node, so about half of all memory accesses are
**remote**: higher latency and limited inter-socket bandwidth.

**Fixes:**

- Partition the data: shard the database into one instance per socket, each bound with
  `numactl --cpunodebind=N --membind=N`.
- Make the application NUMA-aware: per-node memory pools, and threads working on their node's data.
- If it must be one process spanning both: `numactl --interleave=all` at least makes performance predictable (balanced
  bandwidth), and automatic NUMA balancing can help with stable access patterns.
- Measure with `perf stat -e node-load-misses` or `numastat` before and after.
</details>

---

## 🔴 Advanced

### A1. Build a mini oomd

Design a user-space OOM daemon that kills the right process **before** the machine thrashes, using PSI. What signals
would it watch, how would it pick a victim, and how do you avoid killing too eagerly?

<details>
<summary>Solution</summary>

**Watch:**

- `/proc/pressure/memory` and per-cgroup `memory.pressure`. Poll the files, or better, register a PSI **trigger** (write
  `"some 150000 1000000"` to the file and `poll()` it, to be notified when stalls exceed 150 ms in a 1 s window).
- Swap usage and refault rates as secondary signals.

**Act when:** `full avg10` exceeds a threshold (e.g. 20%) for some duration, or `some` stays high, meaning tasks are
spending much of their time waiting on memory.

**Pick a victim:**

- Prefer killing whole **cgroups** (services or containers) over single processes, so the service restarts cleanly.
- Choose the cgroup with the largest memory growth or usage that isn't protected (an allow-list for critical services,
  respecting `memory.min`).
- Kill with `memory.oom.group`-like semantics: all processes in the cgroup.

**Avoid over-eagerness:** require sustained pressure (not one spike); add a cooldown after each kill, since pressure
takes time to fall; log the decision with the cgroup's memory statistics; and make it dry-run capable. That's what
systemd-oomd does (`ManagedOOMMemoryPressure=kill` with a pressure limit per slice).
</details>

### A2. Swap or no swap?

A team disables swap on all their servers "for performance". Under memory pressure, machines become unresponsive for
minutes before the OOM killer acts. Explain the mechanism, and argue for a better configuration.

<details>
<summary>Solution</summary>

**Mechanism:** without swap, anonymous memory can't be evicted at all. Under pressure, the kernel can only reclaim
**file-backed pages**: the page cache, and the **code pages** of running programs. It evicts the executable code of the
programs that are running, which then fault it straight back in from disk. The system thrashes on code pages: everything
is slow, but the kernel is still technically "making progress" reclaiming file pages, so the OOM killer doesn't trigger
for a long time.

**Better configuration:**

- A **modest swap** (or zram/zswap): lets the kernel move truly cold anonymous pages (initialisation-only data, idle
  daemons) out of RAM, freeing room for the page cache and keeping the code of busy programs resident.
- Set `vm.swappiness` sensibly for the workload.
- Run **systemd-oomd** (or another PSI-based killer) to act within seconds when pressure rises, instead of waiting for
  the kernel OOM killer.
- Protect key services with `memory.low`/`memory.min`.

Chris Down's "In defence of swap" explains this in detail.
</details>
