# 08 · CPU scheduling

> With more runnable threads than cores, something must decide who runs next, for how long, and where. That's the
> scheduler: a policy on top of the context-switch mechanism (topic 05). This topic builds up the classic policies
> and the metric each optimises (FCFS, SJF, STCF, round robin), the practical design that approximates them without
> knowing the future (the **multi-level feedback queue**), proportional share (**lottery**, **stride**), and then
> real Linux: scheduling classes, **CFS** and its replacement **EEVDF** (Linux 6.6), nice values and weights,
> real-time and deadline scheduling, multiprocessor load balancing, and pluggable BPF schedulers (**sched_ext**, Linux
> 6.12).
> Practical: a deterministic simulator of eight policies that reproduces the textbook numbers exactly, and a test
> that measures the real kernel splitting one CPU 3:1 between nice 0 and nice 5.

---

## 1. Metrics

| Metric | Definition | Who cares |
|---|---|---|
| **Turnaround time** | completion − arrival | Batch jobs |
| **Response time** | first run − arrival | Interactive programs |
| **Waiting time** | turnaround − CPU time | Queueing analysis |
| **Throughput** | jobs completed per unit of time | Servers |
| **Fairness** | how evenly CPU is shared (by weight) | Multi-user systems, containers |
| **Tail latency** | 99th-percentile wake-up-to-run delay | Latency-sensitive services, audio |

These conflict: the best turnaround policy (SJF/STCF) has poor response time, and the best response time policy (RR)
has poor turnaround.

## 2. The classic policies

| Policy | Rule | Optimises | Problem |
|---|---|---|---|
| **FCFS** | Run in arrival order, to completion | Simplicity | **Convoy effect**: short jobs stuck behind a long one |
| **SJF** | Shortest job first, non-preemptive | Average turnaround (if all arrive together) | Needs job lengths; late short jobs still wait |
| **STCF / SRTF** | Shortest remaining time first, preemptive | Average turnaround, in general | Needs lengths; long jobs can starve |
| **Round robin** | Each runnable job gets a time slice in turn | Response time | Turnaround is near-worst; slice length trade-off |

The practical reproduces OSTEP's examples exactly. With jobs of 100, 10 and 10 arriving together: FCFS averages a
turnaround of 110, SJF averages 50. With three 5-tick jobs: RR with a 1-tick slice averages a response of 1 but a
turnaround of 14, while SJF gives a response of 5 and a turnaround of 10.

```text
Workload: A=30 at t=0, B=5 at t=2, C=5 at t=4   (from bin/schedsim)
FCFS   turnaround 33.0  response 19.7  AAAAAAAAAAAAAAAAAAAAAAAAAAAAAABBBBBCCCCC
STCF   turnaround 17.7  response  1.0  AABBBBBCCCCCAAAAAAAAAAAAAAAAAAAAAAAAAAAA
RR(2)  turnaround 22.3  response  0.7  AABBAACCBBAACCBAACAAAAAAAAAAAAAAAAAAAAAA
MLFQ   turnaround 21.0  response  0.0  AABBCCAAAABBBCCCAAAAAAAAAAAAAAAAAAAAAAAA
```

**The time slice:** short slices give good response but more context-switch overhead (direct cost, plus cold caches
and TLBs afterwards). Typical slices are a few milliseconds.

## 3. MLFQ: learning from the past

The **multi-level feedback queue** (Corbató's CTSS, 1962) approximates SJF without knowing job lengths, by observing
behaviour:

1. Higher-priority queues run first; within a queue, round robin.
2. New jobs start at the top.
3. A job that uses its whole allotment at a level moves down one level (it looks CPU-bound).
4. A job that gives up the CPU early (it blocked on I/O) keeps its level (it looks interactive).
5. **Priority boost:** periodically move every job to the top, so CPU-bound jobs can't starve, and jobs whose behaviour
   changes are re-evaluated.

```mermaid
flowchart TB
  N[New job] --> Q0
  Q0["Q0: highest priority, slice 2"] -- used whole slice --> Q1["Q1: slice 4"]
  Q1 -- used whole slice --> Q2["Q2: lowest priority, slice 8"]
  Q2 -- used whole slice --> Q2
  B{{every S ticks: boost}} -.-> Q0
```

The practical shows: a short job arriving while a long job runs finishes as if alone (SJF-like); and a stream of short
jobs starves a long job at the bottom **unless** the boost is enabled. Windows, macOS and older Solaris schedulers are
MLFQ variants.

## 4. Proportional share

Instead of optimising turnaround, give each job a guaranteed **share** of the CPU.

* **Lottery scheduling** (Waldspurger & Weihl, 1994): each job holds tickets, and each slice goes to a random ticket.
  Simple, and probabilistically fair: the practical gets 0.75 ± 0.02 for 3:1 tickets over 20,000 ticks.
* **Stride scheduling:** deterministic. Each job has a stride = BIG / tickets and a pass value; run the job with the
  lowest pass, then add its stride. 3:1 tickets give exactly 300:100 ticks over 400.

## 5. Linux: scheduling classes

The kernel asks each **scheduling class** in priority order for a task to run:

| Class | Policies | Use |
|---|---|---|
| stop | (internal) | Migration and CPU hotplug |
| **deadline** | `SCHED_DEADLINE` | Periodic real-time tasks with a runtime, deadline and period (EDF + CBS) |
| **rt** | `SCHED_FIFO`, `SCHED_RR` | Fixed priorities 1–99; always beat normal tasks |
| **fair** | `SCHED_NORMAL` (`SCHED_OTHER`), `SCHED_BATCH`, `SCHED_IDLE` | Everything else: EEVDF |
| **ext** | `SCHED_EXT` | BPF-defined schedulers (sched_ext, 6.12+) |
| idle | (internal) | The idle task per CPU |

Real-time tasks can starve the whole system, so the kernel reserves 5% by default for non-RT tasks
(`/proc/sys/kernel/sched_rt_runtime_us`). Tools: `chrt`, `nice`, `renice`, `taskset`, `schedtool`.

## 6. From CFS to EEVDF

**CFS** (Completely Fair Scheduler, Linux 2.6.23–6.5) tracked each task's **virtual runtime**: CPU time divided by its
weight. It always ran the task with the smallest vruntime, using a red-black tree. Fair in the long run, but with
heuristics for latency.

**EEVDF** (Earliest Eligible Virtual Deadline First; Stoica et al., 1995) replaced CFS's pick logic in **Linux 6.6**:

* Each task's **lag** = the CPU time it should have received − what it got. Tasks with lag ≥ 0 are **eligible**.
* Each task has a **virtual deadline** = eligible time + requested slice / weight.
* Pick the eligible task with the **earliest virtual deadline**.

Fairness comes from eligibility (no task can run far ahead of its share), and latency is controllable per task: a
shorter requested slice gives earlier deadlines, so latency-sensitive tasks run sooner without getting more CPU in
total. The practical's EEVDF splits CPU 2:1 by weight, and a task arriving later starts at the current virtual time
(zero lag), so it can't "catch up" by monopolising the CPU.

**Nice values map to weights** (`sched_prio_to_weight`): nice 0 is 1024, and each nice step is ~1.25× (≈10% CPU).
Nice 5 is 335, so nice 0 vs nice 5 on one CPU splits ≈ 3:1. The practical measures the real kernel doing exactly that
(3.03 on one test machine).

## 7. Multiprocessor scheduling

* **Per-CPU run queues** avoid one global lock, and keep tasks near their warm caches (**cache affinity**).
* **Load balancing** periodically (and when a CPU goes idle) moves tasks between run queues, following the topology
  hierarchy (SMT siblings → cores → LLC → NUMA node) with **scheduling domains**.
* **Affinity:** `sched_setaffinity`/`taskset` pin tasks; cpusets do it for groups (topic 36).
* **Energy-aware scheduling** on big.LITTLE/hybrid CPUs (Arm, Intel P/E cores) places tasks by capacity and power.
* Bugs here are subtle: "The Linux Scheduler: a Decade of Wasted Cores" (Lozi et al., 2016) found idle cores while
  threads waited, caused by load-balancing bugs.

## 8. Groups and containers

The fair class schedules **groups**: with cgroup v2's `cpu.weight`, two containers with equal weights get equal CPU
regardless of how many threads each runs. `cpu.max` sets a hard quota (CFS bandwidth control): exceeding it causes
**throttling**, a common cause of latency in Kubernetes (topic 36).

## 9. sched_ext: schedulers in BPF

Since Linux 6.12, **sched_ext** lets a BPF program implement the scheduling policy (enqueue, dispatch, select CPU),
loaded at run time from user space, with the kernel falling back to the fair scheduler if the BPF scheduler misbehaves
or stalls. Examples (in the `scx` project) include `scx_lavd` (latency-aware, for gaming), `scx_rusty` and `scx_bpfland`.
It makes scheduling research and workload-specific policies practical without patching the kernel (Google's ghOSt
explored the same idea with a user-space agent).

## 10. Pitfalls

* **Optimising averages** when the tail is what users feel.
* **Real-time priorities without a plan:** a `SCHED_FIFO` loop can lock up a CPU.
* **CPU limits in containers** that throttle bursty, latency-sensitive services (prefer weights, or generous limits).
* **Assuming CFS behaviour** from old articles: since 6.6 the fair class is EEVDF, and tunables like
  `sched_latency_ns` changed or disappeared.
* **Pinning everything:** affinity prevents the load balancer from helping.
* **Too many threads** for CPU-bound work (topic 07).

## 11. Check your understanding

1. Which policy minimises average turnaround when all jobs arrive at once? And with later arrivals?
2. Why does round robin have good response time and bad turnaround?
3. State MLFQ's rules. Why is the priority boost needed?
4. How does stride scheduling achieve exact proportions? Why is lottery only approximately fair?
5. Explain lag, eligibility and virtual deadlines in EEVDF. How does a requested slice affect latency?
6. Why do two processes at nice 0 and nice 5 on one CPU split about 3:1?
7. What does sched_ext allow that wasn't possible before?

## 12. Practical

`practical/` (`make test`):

| File | Shows |
|---|---|
| `sched.c`, `sched.h` | a tick-based simulator: FCFS, SJF, STCF, RR, MLFQ (with boost), lottery, stride and an EEVDF model |
| `schedsim.c` | five policies on one workload, with timelines |
| `test_sched.c` | OSTEP's numbers (convoy, SJF, STCF, RR response/turnaround); MLFQ's SJF-like behaviour and starvation without boost; lottery ≈ 3:1, stride = 3:1 exactly; EEVDF weights and zero-lag arrival |
| `test_nice.c` | two CPU-bound processes on one real CPU, nice 0 vs nice 5 → about 3:1 |

```bash
make -C topics/08-cpu-scheduling/practical test
topics/08-cpu-scheduling/practical/bin/schedsim
```

## References

* OSTEP ch. 7 "Scheduling: Introduction", ch. 8 "Multi-level Feedback", ch. 9 "Lottery Scheduling", ch. 10
  "Multiprocessor Scheduling" (with the Python simulators `scheduler.py`, `mlfq.py`, `lottery.py`).
* Carl Waldspurger & William Weihl, "Lottery Scheduling" (OSDI 1994); Waldspurger's thesis on stride scheduling (1995).
* Ion Stoica & Hussein Abdel-Wahab, "Earliest Eligible Virtual Deadline First" (1995).
* LWN: "An EEVDF CPU scheduler for Linux" (2023) and "Completing the EEVDF scheduler" (2024); docs.kernel.org,
  "EEVDF Scheduler" and "Extensible Scheduler Class" (sched_ext).
* Jean-Pierre Lozi et al., "The Linux Scheduler: a Decade of Wasted Cores" (EuroSys 2016).
* Jack Tigar Humphries et al., "ghOSt: Fast & Flexible User-Space Delegation of Linux Scheduling" (SOSP 2021).
* `man 7 sched`, `man 1 chrt`, `man 2 sched_setattr`.
