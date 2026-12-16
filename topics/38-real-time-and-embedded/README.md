# 38 · Real-time and embedded systems

> In a real-time system, a correct answer delivered late is a wrong answer. This topic covers what "real-time" means
> (hard, firm, soft; deadlines, jitter, worst-case execution time), the scheduling theory that proves deadlines are met
> (rate-monotonic, EDF, response-time analysis), priority inversion and its fixes (inheritance, ceilings: the Mars
> Pathfinder story), Linux's real-time features (SCHED_FIFO/RR, SCHED_DEADLINE, PREEMPT_RT merged in 6.12, CPU
> isolation), and embedded operating systems: RTOSes like FreeRTOS and Zephyr, microcontrollers without MMUs, and
> embedded Linux.
> Practical: a cyclictest-style latency meter. The tests show that deadlines are only ever missed late; that timer slack
> trades punctuality for power; that SCHED_FIFO keeps a 39 µs p99 under a load that pushes a normal thread to 6 ms; and
> that priority inversion costs a high-priority thread 220 ms with a plain mutex but 20 ms with priority inheritance.

---

## 1. What real-time means

| Kind | A missed deadline means... | Examples |
|---|---|---|
| **Hard** | system failure, possibly catastrophic | airbag, flight control, ABS brakes, pacemaker |
| **Firm** | the result is worthless, but the system survives occasional misses | video frame decoding, trading |
| **Soft** | degraded quality, proportional to lateness | audio playback, games, UI |

**Real-time is about predictability, not speed.** A system that usually responds in 1 µs but occasionally takes 50 ms is
fast but not real-time; one that always responds within 100 µs is. The figures that matter:

* **Latency:** the time from an event (interrupt, timer) to the response starting. Its parts: interrupt latency, plus
  scheduling latency (getting the right thread onto a CPU), plus time spent in non-preemptible sections.
* **Jitter:** the variation of latency or period.
* **WCET** (worst-case execution time): the longest a task can take, found by measurement plus margin, or by static
  analysis (aiT). Caches, pipelines and multicore interference make it hard.
* The figure that matters is the **maximum** latency, not the average: the practical's histograms show the long tail.

## 2. Scheduling theory

A periodic task set: task *i* runs for C<sub>i</sub> every period T<sub>i</sub>, with a deadline at the end of each
period. Utilization U = Σ C<sub>i</sub>/T<sub>i</sub>.

* **Rate-monotonic (RM)** scheduling assigns fixed priorities: the shorter the period, the higher the priority. It's
  optimal among fixed-priority schemes. Liu and Layland (1973) proved all deadlines are met if
  U ≤ n(2<sup>1/n</sup> − 1): 0.83 for 2 tasks, 0.78 for 3, → ln 2 ≈ 0.69 for many. That's a sufficient test.
  **Response-time analysis** gives the exact test: R<sub>i</sub> = C<sub>i</sub> + Σ<sub>j∈hp(i)</sub>
  ⌈R<sub>i</sub>/T<sub>j</sub>⌉ C<sub>j</sub>, iterated to a fixed point, and every R<sub>i</sub> must be ≤ its deadline.
* **Earliest deadline first (EDF)** gives dynamic priorities: always run the job whose deadline is nearest. It's optimal
  on one CPU: schedulable if and only if U ≤ 1. But when overloaded, EDF misses deadlines unpredictably (a domino
  effect), whereas RM sacrifices the lowest-priority tasks first.

```mermaid
gantt
  title RM schedule: A (C=1, T=4, high), B (C=2, T=6), C (C=3, T=12, low); U = 0.25+0.33+0.25 = 0.83
  dateFormat X
  axisFormat %s
  section A
  A :a1, 0, 1
  A :a2, 4, 5
  A :a3, 8, 9
  section B
  B :b1, 1, 3
  B :b2, 6, 8
  section C
  C :c1, 3, 4
  C :c2, 5, 6
  C :c3, 9, 10
```

Multicore real-time scheduling is much harder: global EDF suffers "Dhall's effect", and partitioning tasks to cores is
bin packing. Shared caches and memory bandwidth make each core's WCET depend on the others.

## 3. Priority inversion

```mermaid
sequenceDiagram
  participant L as low (holds lock)
  participant M as medium
  participant H as high
  L->>L: lock(m), start 20 ms critical section
  H->>H: wakes, preempts L, lock(m) → blocks
  M->>M: wakes: higher than L, runs 200 ms (H waits on L, L waits on M)
  Note over H: unbounded inversion: H effectively has M's priority or lower
  M-->>L: M done
  L->>L: finishes, unlock(m)
  L-->>H: H finally runs (220 ms late)
```

**Mars Pathfinder (1997)**: the high-priority bus management task waited on a mutex held by the low-priority
meteorological task, while medium-priority communications tasks ran. A watchdog saw the bus task miss its deadline and
reset the spacecraft, repeatedly. Engineers enabled **priority inheritance** on that mutex (a VxWorks option) by
uploading a patch to Mars.

* **Priority inheritance (PI):** a lock holder temporarily inherits the highest priority of the tasks waiting for it.
  Linux implements this with `rt_mutex`, which PI futexes use (`PTHREAD_PRIO_INHERIT`). The practical measures 220 ms
  without it, 20 ms with it.
* **Priority ceiling (PCP / immediate ceiling):** a lock has a ceiling equal to the highest priority of any task that
  uses it, and the holder runs at that ceiling (`PTHREAD_PRIO_PROTECT`). It prevents deadlock and bounds blocking to one
  critical section, which makes it popular in safety-critical RTOSes (OSEK/AUTOSAR).

## 4. Real-time Linux

* **Policies:** `SCHED_FIFO` (fixed priority 1–99, runs until it blocks or yields), `SCHED_RR` (same, with time slices
  among equal priorities), and **`SCHED_DEADLINE`** (EDF with constant-bandwidth servers: a task declares runtime,
  deadline and period, and the kernel admits it only if the total stays schedulable, then enforces the budget).
  `chrt -f 80 cmd` runs a command as FIFO 80.
* **RT throttling:** by default, RT tasks may use at most 95% of each second (`sched_rt_runtime_us`), so a runaway FIFO
  loop can't lock up the machine completely (replaced by deadline servers in recent kernels).
* **Preemption models:** `PREEMPT_NONE` (server), `PREEMPT_VOLUNTARY` (desktop), `PREEMPT` (full: the kernel is
  preemptible except in spinlocked or IRQ-off sections), and `PREEMPT_LAZY` (6.13, full preemption for RT tasks, lazy
  for others). `PREEMPT_DYNAMIC` chooses at boot.
* **PREEMPT_RT** (merged in 6.12 after ~20 years out of tree) makes almost everything preemptible:
  * **threaded interrupt handlers:** IRQ handlers become kernel threads with priorities;
  * **sleeping spinlocks:** most `spinlock_t`s become PI `rt_mutex`es;
  * **bounded critical sections:** `raw_spinlock_t` remains only for the truly non-preemptible parts.
  
  Worst-case latencies drop from milliseconds to tens of microseconds on suitable hardware.
* **Tuning:**
  * `mlockall()`: avoid page faults.
  * Pre-fault stacks and heap; avoid allocation in the RT loop.
  * `isolcpus`/`nohz_full`/`rcu_nocbs`: dedicate cores, with no timer tick on them.
  * Pin IRQs elsewhere (`/proc/irq/*/smp_affinity`).
  * Disable deep C-states and frequency scaling (`/dev/cpu_dma_latency`).
  * Watch for SMIs (firmware interrupts that are invisible to the OS).
* **Measuring:** `cyclictest` (rt-tests) is the standard (the practical's `cyclic` is a miniature); `rtla timerlat` and
  `osnoise` (tracing-based) find the *causes* of latency; `hwlatdetect` finds hardware and firmware stalls.
* **Timer slack:** for non-RT threads, the kernel may delay timer expiries by up to the slack (50 µs default) to batch
  wake-ups and save power. RT threads get zero slack. The practical shows a 2 ms slack turning 1 ms sleeps into ~2 ms of
  lateness.

## 5. Embedded operating systems

| | Bare metal | RTOS | Embedded Linux |
|---|---|---|---|
| Hardware | 8/16/32-bit MCU, KiBs of RAM | MCU (Cortex-M, RISC-V), tens of KiB+ | MPU with MMU (Cortex-A), MiBs+ |
| Structure | super loop + interrupt handlers | kernel library linked with the app: tasks, queues, semaphores, timers | full OS, processes, drivers, file systems |
| Memory protection | none | none, or an MPU (regions, no virtual memory) | MMU, processes |
| Determinism | excellent (if simple) | excellent: small, analysable | good with PREEMPT_RT |
| Examples | Arduino sketches | **FreeRTOS** (Amazon), **Zephyr** (Linux Foundation), RTEMS, ThreadX (Eclipse), VxWorks, QNX (microkernel), NuttX (POSIX) | Yocto/Buildroot images, Android, OpenWrt |

* **An RTOS kernel** is often only a few thousand lines: a fixed-priority preemptive scheduler, with context switches in a
  few hundred cycles, tick or tickless timing, and ISR-safe queue APIs. The application and kernel are one image with
  one address space.
* **Embedded Linux** adds a bootloader (U-Boot), a **device tree** describing hardware that can't be discovered (topic 28),
  a cross-compiled root file system (Buildroot, Yocto), read-only or A/B partitions for safe updates (RAUC, Mender, OSTree),
  and watchdogs.
* **Mixed criticality:** a safety-critical RTOS and a rich OS (Linux) side by side on one SoC, separated by a hypervisor
  (Jailhouse, Xen, ACRN), on separate cores (asymmetric multiprocessing with remoteproc/RPMsg), or by TrustZone.
* **Certification:** IEC 61508 (industrial), ISO 26262 (automotive, ASIL levels), DO-178C (avionics, DAL levels), IEC
  62304 (medical) require evidence: requirements tracing, coverage, and WCET analysis. That's why certified RTOSes
  (SafeRTOS, INTEGRITY, PikeOS, QNX) exist, and why Linux is hard to certify.
* **Power:** sleep modes, tickless idle, dynamic voltage and frequency scaling (DVFS), wake-up sources. An RTOS idle task
  typically enters the deepest sleep state allowed by the next timer.

## 6. Pitfalls

* **Measuring averages** instead of worst cases, over too short a run (real systems run cyclictest for hours under
  stress load).
* **Hidden blocking in the RT path:** `malloc`, page faults, `printf` (locks, I/O), logging, priority-unaware mutexes.
* **A runaway SCHED_FIFO task** at high priority starving the system (including the shell you'd use to kill it).
* **Ignoring SMT siblings, shared caches and memory bandwidth:** a "dedicated" core still shares them.
* **Forgetting the watchdog,** or kicking it from a timer interrupt (which keeps running when the main loop hangs).

## 7. Check your understanding

1. Distinguish hard, firm and soft real-time, with examples.
2. Is the set {(C=1, T=4), (C=2, T=6), (C=3, T=12)} schedulable under RM? Under EDF?
3. Explain priority inversion and two protocols that bound it.
4. What does PREEMPT_RT change in the kernel?
5. Why do RT threads get no timer slack?
6. When would you choose an RTOS over embedded Linux?

## 8. Practical

`practical/` (`make test`; the SCHED_FIFO and inversion parts need root, and test.sh reruns them with sudo where available,
as on CI):

| File | Shows |
|---|---|
| `rt.h` | absolute-deadline periodic sleeps (`clock_nanosleep(TIMER_ABSTIME)`), lateness statistics (min, avg, p50, p99, max), measuring threads with an explicit policy and priority |
| `cyclic.c` | a mini cyclictest: `-i` interval, `-p` FIFO priority, `-m` mlockall, and a log-scale histogram |
| `test_rt.c` | never early (min ≥ 0); 1 ns vs 2 ms timer slack (≈30 µs vs ≈2 ms median); as root, with 2 CPU hogs per CPU: SCHED_OTHER p99 ≈ 6 ms vs SCHED_FIFO p99 ≈ 40 µs; priority inversion on one CPU: 220 ms with a plain mutex vs 20 ms with `PTHREAD_PRIO_INHERIT` |
| `test.sh` | reruns as root; prints a FIFO cyclictest summary |

```bash
make -C topics/38-real-time-and-embedded/practical test
topics/38-real-time-and-embedded/practical/bin/cyclic -l 5000
sudo topics/38-real-time-and-embedded/practical/bin/cyclic -l 5000 -p 80 -m     # then again with a load running
```

## References

* Liu and Layland, "Scheduling Algorithms for Multiprogramming in a Hard-Real-Time Environment" (JACM, 1973); Sha,
  Rajkumar and Lehoczky, "Priority Inheritance Protocols" (IEEE ToC, 1990).
* Buttazzo, *Hard Real-Time Computing Systems*, 4th ed. (2024); Kopetz, *Real-Time Systems*, 3rd ed. (2022).
* Glenn Reeves, "What really happened on Mars?" (1997, the Pathfinder account).
* docs.kernel.org: "Real-time preemption", "Deadline Task Scheduling", "Real-Time group scheduling"; the rt-tests suite
  (cyclictest) and `rtla` documentation; the Linux Foundation's realtime wiki.
* FreeRTOS kernel book *Mastering the FreeRTOS Real Time Kernel*; Zephyr Project documentation; Bootlin's free embedded
  Linux and real-time training materials.
* Yocto Project and Buildroot manuals; Chris Simmonds, *Mastering Embedded Linux Development*, 4th ed. (2024).
