# 08 · Exercises — CPU scheduling

---

## 🟢 Basic

### B1. Compute by hand

Jobs: A (arrives 0, length 8), B (arrives 1, length 4), C (arrives 2, length 2). Compute the average turnaround and
response time for FCFS, SJF (non-preemptive), STCF and RR with a quantum of 2.

<details>
<summary>Solution</summary>

**FCFS:** A 0–8, B 8–12, C 12–14. Turnaround: 8, 11, 12 → **10.33**. Response: 0, 7, 10 → **5.67**.

**SJF (non-preemptive):** at t=0 only A is there: A 0–8. Then C (shorter) 8–10, then B 10–14. Turnaround: 8, 13, 8 →
**9.67**. Response: 0, 9, 6 → **5**.

**STCF:** at t=1, B (4) < A's remaining 7, so preempt: B runs 1–2. At t=2, C (2) < B's remaining 3: C 2–4. Then B 4–7,
A 7–14. Turnaround: A 14, B 6, C 2 → **7.33**. Response: A 0, B 0, C 0 → **0**.

**RR (q=2):** a new arrival joins the queue before the preempted job.

- t0–2: A (A has 6 left). The queue is then B (arrived 1), C (arrived 2), A.
- t2–4: B (2 left). t4–6: C (done at 6). t6–8: A (4 left). t8–10: B (done at 10). t10–12: A, t12–14: A (done at 14).

Turnaround: A 14, B 9, C 4 → **9**. Response: A 0, B 1 (first run at 2), C 2 (first run at 4) → **1**.

Check your answers with the simulator.
</details>

### B2. Slice length

A context switch costs 5 µs (including cache effects). What fraction of CPU time is overhead with a 1 ms slice, a
100 µs slice and a 10 µs slice?

<details>
<summary>Solution</summary>

Overhead = 5 / (slice + 5): 1 ms → **0.5%**; 100 µs → **4.8%**; 10 µs → **33%**. Very short slices improve response time
but waste the CPU, which is why slices are typically a few milliseconds.
</details>

### B3. Nice arithmetic

Three CPU-bound tasks share one CPU: nice 0 (weight 1024), nice 0 (1024) and nice 10 (110). What share does each get?

<details>
<summary>Solution</summary>

The total weight is 2158. The shares are 1024/2158 ≈ **47.5%**, **47.5%**, and 110/2158 ≈ **5.1%**. Each nice step is about
a 1.25× weight ratio, so 10 steps ≈ 1.25¹⁰ ≈ 9.3× (1024/110).
</details>

---

## 🟡 Medium

### M1. Gaming MLFQ

Without rule 4's refinement (counting the total allotment used at a level, not just whether the job blocked), a
program can stay at the top priority forever. How? How does the allotment rule fix it?

<details>
<summary>Solution</summary>

**The trick:** run for 99% of the time slice, then issue a tiny I/O (or `sched_yield`) just before the slice ends. The
scheduler sees "gave up the CPU early, so it's interactive", keeps the job at the top, and resets its slice, so it gets
~99% of the CPU against honest CPU-bound jobs.

**Fix (OSTEP's rule 4):** account for the **total time used at a level**, whatever the number of slices. Once the
allotment is used up, the job is demoted, however it gave up the CPU along the way. Modern schedulers use
proportional or virtual-time accounting, which counts the CPU actually used.
</details>

### M2. Why EEVDF over CFS?

CFS was already "completely fair". What problem with latency did EEVDF address, and how does the requested slice let
an application express latency needs without getting more CPU?

<details>
<summary>Solution</summary>

**CFS** picked the smallest vruntime, which is fair over time, but it had no direct way to express "this task needs
to run **soon**, but not **much**". It relied on heuristics (wake-up preemption, sleeper credit, latency tunables) that
were hard to reason about and to tune, and could be gamed.

**EEVDF** separates the two:

- **How much** CPU is still set by the weight, enforced by eligibility (lag ≥ 0).
- **How soon** is set by the virtual deadline = eligible time + slice / weight.

A task that requests a **shorter slice** gets earlier deadlines, so it runs sooner after waking, but in shorter
pieces, and its total share is still its weight. Latency-sensitive tasks (audio, UI) can request short slices
(`sched_setattr`'s `sched_runtime` for fair tasks, available since 6.12), while batch tasks request long ones for
efficiency.
</details>

### M3. Throttled container

A Kubernetes pod with `cpu: 500m` limit runs a web service. Its average CPU is 30%, but p99 latency spikes every few
requests. `cpu.stat` shows `nr_throttled` rising. Explain and propose fixes.

<details>
<summary>Solution</summary>

A 500m limit becomes `cpu.max = 50000 100000`: at most 50 ms of CPU per 100 ms period. A multithreaded request burst
(e.g. 8 threads × 10 ms, for GC or parallel work) uses the 50 ms budget within the first few milliseconds of the
period, and then **every thread is throttled** until the period ends: up to ~90 ms of added latency. The 30% average
hides the bursts.

**Fixes:**

- Raise or **remove the CPU limit**, keeping a CPU **request** (weight) for fair sharing.
- Reduce thread-level parallelism (GC threads, thread pools) to match the quota.
- Enable `cpu.max.burst` (CFS burst, Linux 5.14+) to carry unused quota over.
- Check with `cat /sys/fs/cgroup/<pod>/cpu.stat` (`nr_throttled`, `throttled_usec`).
</details>

---

## 🔴 Advanced

### A1. Extend the simulator with I/O

Add I/O to `sched.c`: each job alternates CPU bursts and I/O waits (e.g. "run 3, block 5, run 3, ..."). Show that MLFQ
keeps an I/O-bound job at high priority (good response) while a CPU-bound job sinks. What new metric would you report?

<details>
<summary>Solution</summary>

**Changes:**

- A job gets a list of phases; add a "blocked until" time. A job that's blocked isn't runnable.
- When a CPU phase ends before the slice does, the job blocks and **keeps its level** (MLFQ rule 4a). Under the
  allotment rule, count the ticks it used toward its allotment.
- When the I/O finishes, the job becomes runnable again at its level, and preempts lower levels.

**Expected result:** with an interactive job (run 1, block 5, repeated) and a CPU hog, the interactive job stays at
level 0. Each time it wakes, it runs within one tick (it preempts the hog), so its **response time after each wake-up**
is ~0. The hog sinks to the bottom and uses the gaps.

**A new metric:** the wake-up latency (from becoming runnable to running) per phase, its p99, and CPU utilisation
(the CPU is used while the interactive job does I/O).
</details>

### A2. Design a sched_ext policy

You run a server that handles latency-critical RPCs on some threads and batch compaction on others. Design (in prose
or pseudo-code) a sched_ext scheduler for it: what each callback does (`select_cpu`, `enqueue`, `dispatch`), how
you'd identify the classes of threads, and what could go wrong.

<details>
<summary>Solution</summary>

**Classifying threads:** by cgroup (the RPC threads in one cgroup, compaction in another), or by a BPF map that user
space fills with TIDs, or by comm name.

**Two dispatch queues (DSQs):** `LATENCY` (FIFO) and `BATCH` (vtime-ordered, by weight).

- **`select_cpu`:** for latency threads, prefer an **idle** CPU (`scx_bpf_select_cpu_dfl`, which picks an idle core in
  the same LLC), and dispatch directly to it for the lowest wake-up latency.
- **`enqueue`:** latency threads go to `LATENCY` with a short slice (e.g. 1 ms). Batch threads go to `BATCH`, ordered by
  vtime, with a long slice (e.g. 20 ms) for cache efficiency.
- **`dispatch`:** each CPU consumes from `LATENCY` first, then `BATCH`. To avoid starving batch work, track how long
  `BATCH` has waited, and consume from it if that exceeds a threshold (aging).
- **Preemption:** when a latency thread wakes and all CPUs are busy with batch, kick one batch CPU (`scx_bpf_kick_cpu`
  with preempt) to make room.

**What can go wrong:**

- Starvation of batch work, or of kernel threads (the watchdog then ejects the scheduler, and the fair class takes
  over).
- Bugs in priority inversion when latency threads wait on locks held by batch threads.
- Overhead in the BPF callbacks on every wake-up.
- Behaviour differences between machines and topologies.

Validate with p99 wake-up latency (`runqlat`, `perf sched`) and compaction throughput.
</details>
