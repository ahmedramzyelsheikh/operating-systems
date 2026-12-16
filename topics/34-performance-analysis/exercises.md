# 34 · Exercises — Performance analysis

---

## 🟢 Basic

### B1. Little's law

A service handles 2,000 requests/s, and each request holds a database connection for 15 ms. How many connections does it
need on average? What happens if the database slows down to 60 ms per query?

<details>
<summary>Solution</summary>

L = λ × W = 2,000 × 0.015 = **30 connections** on average (size the pool with headroom for bursts, e.g. 40–50). At 60 ms:
2,000 × 0.06 = **120 connections**. If the pool has 50, requests queue for a connection, latency grows further, and
throughput caps at 50 / 0.06 ≈ 833 requests/s. A slow dependency turns into exhausted pools upstream: that's how a
slowdown cascades.
</details>

### B2. Load average

A 4-CPU server has a load average of 12, but `mpstat` shows the CPUs 30% busy. What's going on?

<details>
<summary>Solution</summary>

Linux load average counts runnable tasks **and** tasks in uninterruptible sleep (D state), typically waiting for disk I/O
or NFS. With the CPUs only 30% busy, most of the load must be D-state tasks: an I/O problem. Check `vmstat 1` (the b
column; `wa`), `iostat -xz 1` (latency, queue), `cat /proc/pressure/io`, and `ps -eo state,pid,cmd | grep '^D'`.
</details>

### B3. Utilization and latency

A disk serves each request in 2 ms. Using R = S / (1 − U), what's the response time at 50%, 80% and 95% utilization?

<details>
<summary>Solution</summary>

50%: 2 / 0.5 = **4 ms**. 80%: 2 / 0.2 = **10 ms**. 95%: 2 / 0.05 = **40 ms**. Going from 80% to 95% busy quadruples
latency: run latency-sensitive resources well below 100% utilization (simple model, but the shape is general).
</details>

---

## 🟡 Medium

### M1. USE in practice

`usecheck` prints: CPU 45%, run queue max 3 on 8 CPUs, PSI cpu 1%; memory 92%, PSI memory 18%, swap 3,400 pages, majflt
900; disk nvme0n1 70%, aqu-sz 0.4. Diagnose, and say what you'd look at next.

<details>
<summary>Solution</summary>

- **CPU:** not the problem (moderate utilization, no saturation).
- **Memory:** **saturated**. 18% of the time tasks stall on memory, the system is swapping, and major faults are high: the
  working set doesn't fit in RAM.
- **Disk:** busy, but the queue is short. Much of its I/O is probably the swapping and refaulting itself, a symptom rather
  than a cause.

**Next:**

- Find who uses memory: `ps aux --sort=-rss`, PSS via `smem`, `/proc/*/smaps_rollup`, per-cgroup `memory.current` and
  `memory.stat`.
- Check for a leak (does RSS grow over time?), and for the page cache being squeezed out.
- Fix by reducing memory use, adding RAM, or limiting the culprit with cgroup `memory.high`.
</details>

### M2. Read a flame graph

A CPU flame graph of a web service shows a wide tower: `handle_request → render_json → serialize_value → malloc →
_int_malloc`, about 35% of the width. What does it tell you, and what would you try?

<details>
<summary>Solution</summary>

About 35% of CPU samples are in memory allocation called from JSON serialization: probably many small allocations per
value (building strings piece by piece).

**Options:**

- Reuse buffers, reserve capacity up front, or serialize directly into one output buffer.
- Use a faster allocator (jemalloc, mimalloc, tcmalloc).
- Cache serialized results for hot objects.

Then re-profile to confirm. A flame graph shows *where* the time goes, not whether that work is necessary. Also check
off-CPU time if latency, not CPU, is the complaint.
</details>

### M3. Why 250 Hz?

The practical's profiler asked for 997 Hz but got 250 Hz. Explain why, and how perf achieves higher rates.

<details>
<summary>Solution</summary>

`ITIMER_PROF` measures process CPU time. The kernel accounts CPU time and checks CPU-time timers on scheduler **ticks**,
so the timer can't fire more often than `CONFIG_HZ` (250 on this kernel; 1000 on others). perf instead uses
**perf_events**: for software sampling it uses high-resolution timers (`cpu-clock`), and for hardware events it programs a
**performance counter** to overflow after N cycles or instructions, raising an interrupt (an NMI on x86). It records the
PC and stack in the kernel into a ring buffer mapped to user space, so it can sample at many kHz with exact attribution,
even in the kernel.
</details>

---

## 🔴 Advanced

### A1. Off-CPU analysis

A request takes 200 ms, but the CPU profile shows only 15 ms of CPU per request. Describe how you'd find the other 185 ms
with off-CPU analysis, and how the tool works.

<details>
<summary>Solution</summary>

The thread spends ~185 ms blocked: waiting on I/O, locks, sleeps, or other services. Off-CPU analysis records **why**
threads leave the CPU and for how long:

- Trace `sched:sched_switch`. When a thread is switched out (not preempted, but blocking), record a timestamp and its
  **stack**, keyed by thread id.
- When it's switched back in (or woken: `sched_wakeup`), compute the blocked time and add it to a map keyed by stack.
- Aggregating in the kernel with eBPF keeps the overhead manageable (`offcputime` from BCC/libbpf-tools; `perf sched`
  records everything and is heavier).

Render as an **off-CPU flame graph**: you'll see, e.g., `read → ... → io_schedule` (disk), `futex_wait` (a lock: find the
holder), or `tcp_recvmsg` (waiting for a backend). Wakeup-stack analysis (`wakeuptime`, `offwaketime`) shows **who**
woke the thread, linking a waiter to the blocker.
</details>

### A2. Benchmark a change honestly

You changed a hash table's implementation and want to claim "30% faster". Design the benchmark and the analysis.

<details>
<summary>Solution</summary>

**Design:**

- **Representative workload:** realistic key distribution and sizes, read/write mix, and table sizes both smaller and
  larger than the caches (topic 02). A micro-benchmark plus an end-to-end application benchmark.
- **Control variables:** pin CPU frequency (or disable turbo), pin to cores and a NUMA node (`taskset`, `numactl`), an
  idle machine, the same compiler and flags, with warm-up runs.
- **Prevent dead-code elimination:** consume results.

**Measure:**

- Many runs of each, randomly interleaved (A B B A ...), reporting the median and spread (or confidence intervals).
- Latency **distributions** (p50, p99), not just throughput.

**Explain:** use `perf stat` (instructions, IPC, cache misses, branch misses) to show *why* it's faster, e.g. fewer cache
misses. A speed-up you can't explain may be an artefact: code alignment, a different memory layout, or a measurement
bug.

**Report:** "30% higher throughput (median of 20 runs, ±2%) on workload W with a 10M-entry table; p99 lookup latency
improved from X to Y; no change for tables that fit in L2". Include the conditions under which it doesn't hold.
</details>
