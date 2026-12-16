# 38 · Exercises — Real-time and embedded systems

---

## 🟢 Basic

### B1. Classify

Hard, firm or soft? (a) A car's airbag controller; (b) a video call; (c) a high-frequency trading engine; (d) a
factory robot arm's motor control loop; (e) a smartwatch's step counter.

<details>
<summary>Solution</summary>

(a) **Hard:** a late airbag can kill. (b) **Soft:** late frames degrade quality. (c) **Firm:** a late order is
worthless (the opportunity has gone), but the system survives. (d) **Hard:** missed control deadlines can destabilise
the loop and damage equipment or injure people. (e) **Soft:** a delayed count is fine; even missed samples barely
matter.
</details>

### B2. Liu and Layland

Three tasks: (C=1, T=4), (C=2, T=6), (C=3, T=12). Compute U, compare with the RM bound, and decide with response-time
analysis.

<details>
<summary>Solution</summary>

**Utilization:** U = 1/4 + 2/6 + 3/12 = 0.25 + 0.333 + 0.25 = **0.833**. The RM bound for n = 3 is 3(2<sup>1/3</sup> − 1) ≈
0.780. U exceeds it, so the bound is inconclusive.

**Response-time analysis** (priority order A > B > C):

- R<sub>A</sub> = 1 ≤ 4.
- R<sub>B</sub> = 2 + ⌈R/4⌉·1. Try R = 3: 2 + 1 = 3. That's a fixed point: 3 ≤ 6.
- R<sub>C</sub> = 3 + ⌈R/4⌉·1 + ⌈R/6⌉·2.
  - Start at R = 6: 3 + 2 + 2 = 7.
  - R = 7: 3 + 2 + 4 = 9.
  - R = 9: 3 + 3 + 4 = 10.
  - R = 10: 3 + 3 + 4 = 10, a fixed point: 10 ≤ 12.

**All deadlines are met under RM** (the README's Gantt chart shows C finishing at 10). Under EDF, U ≤ 1, so it's
schedulable too.
</details>

### B3. Why absolute deadlines?

The practical sleeps with `clock_nanosleep(TIMER_ABSTIME)` to the next deadline. What goes wrong with `usleep(1000)`
in the loop?

<details>
<summary>Solution</summary>

`usleep(1000)` sleeps *at least* 1 ms from when it's called, so each iteration's period = the work time + 1 ms +
the wake-up latency. Errors **accumulate** (drift): after 1,000 iterations the loop might be 100 ms behind schedule.
With absolute deadlines (`next += period`), each wake-up targets the ideal time. Lateness doesn't accumulate, and you can
measure it exactly (the practical's `late[i]`). It's also why the minimum lateness is never negative.
</details>

---

## 🟡 Medium

### M1. Find the latency source

A cyclictest run on a 4-core embedded Linux board shows max latency 45 µs for hours, then occasional 3 ms spikes. List
the likely causes and how you'd identify the culprit.

<details>
<summary>Solution</summary>

**Candidates:**

- A non-preemptible kernel section: a driver holding a raw spinlock or disabling interrupts (without PREEMPT_RT, any
  spinlock).
- An interrupt storm or a long IRQ handler (not threaded).
- SMIs (firmware).
- A page fault or memory compaction (not `mlockall`'d).
- CPU frequency or C-state exit latency.
- An RT task at higher priority, or RT throttling kicking in.
- Thermal throttling.

**How to identify:**

- `rtla timerlat -T 500 --trace` (or cyclictest with `-b 1000` to stop and dump the ftrace buffer on the first latency
  above 1 ms) shows what the CPU was doing during the spike (IRQs, softirqs, preempt-off sections, which task).
- `hwlatdetect` checks for hardware/firmware stalls with the OS quiet.
- `/proc/interrupts` deltas show IRQ storms.
- Then fix the root cause: thread the IRQ, move it to another core, isolate the RT core, or fix the driver.
</details>

### M2. SCHED_DEADLINE

A control task must run 2 ms of computation every 10 ms, finishing within 5 ms of each period's start. Express this with
`SCHED_DEADLINE`, and explain admission control and what happens if the task overruns.

<details>
<summary>Solution</summary>

**The parameters:** `sched_setattr()` with `sched_policy = SCHED_DEADLINE`, `sched_runtime = 2 ms` (a budget with some
margin above the WCET), `sched_deadline = 5 ms` and `sched_period = 10 ms` (shell: `chrt -d --sched-runtime 2000000
--sched-deadline 5000000 --sched-period 10000000 0 cmd`).

**Admission control:** the kernel checks that the total bandwidth (Σ runtime/period, here 0.2) stays within the limit for
the root domain (by default 95% per CPU). Otherwise the call fails with `EBUSY`. So, unlike with FIFO priorities, the
guarantee is checked when you ask for it.

**Overrun:** CBS (constant bandwidth server) **throttles** the task when it exhausts its 2 ms budget, until its next
period. One misbehaving task can't break others' guarantees. With `SCHED_FLAG_DL_OVERRUN`, the task receives SIGXCPU
to learn about it.
</details>

### M3. RTOS or Linux?

A medical infusion pump needs a precise motor control loop, a touchscreen UI, Wi-Fi for logs, and IEC 62304
certification. Propose an architecture.

<details>
<summary>Solution</summary>

**Split by criticality, one processor (or core) each:**

- **The safety part** (motor control, occlusion detection, dose limits, alarms) runs on a microcontroller with a
  certified RTOS (SafeRTOS, or Zephyr with a safety-certified configuration), or a small bare-metal loop. It has an
  independent watchdog, and a hardware interlock that can stop the motor regardless of software.
- **The rich part** (touchscreen UI, Wi-Fi, logging) runs on an application processor with embedded Linux (Yocto, A/B
  updates).

**The connection** is a narrow, well-defined protocol (UART/SPI with checksums, or RPMsg on a heterogeneous SoC with
Cortex-A plus Cortex-M). The safety MCU **validates every command** (dose limits) and treats the Linux side as
untrusted.

**Why:** certification effort concentrates on the small safety component, while Linux gives a rich UI and connectivity
without having to be certified to the highest class. That's mixed criticality by hardware separation.
</details>

---

## 🔴 Advanced

### A1. Prove the inversion bound

With the priority ceiling protocol (immediate ceiling), show that a high-priority task can be blocked by at most one
lower-priority critical section, and that deadlock is impossible.

<details>
<summary>Solution</summary>

**The protocol:** each lock's **ceiling** is the highest priority of any task that uses it. A task holding a lock runs at
that lock's ceiling immediately.

**At most one critical section:** suppose a high-priority task H is released while low-priority task L holds lock m.

- If ceiling(m) ≥ prio(H), then L runs at ≥ prio(H) until it releases m, so H waits for (part of) **one** critical
  section.
- Could a second lower-priority task L2 also be holding a lock when H wants it? For L2 to have taken a lock n after L
  took m, L2 must have been running, which needs prio(L2) > ceiling(m) ≥ prio(H)... but L2 has lower priority than H. A
  contradiction.
- So when H arrives, at most one lower-priority critical section is in progress. Blocking ≤ the longest critical section
  of lower-priority tasks with ceiling ≥ prio(H).

**No deadlock:** a deadlock needs task A to hold m and wait for n, while B holds n and waits for m.

- When A holds m, it runs at ceiling(m).
- B can only run (to take n) if prio(B) > ceiling(m). But B uses m, so ceiling(m) ≥ prio(B). A contradiction: B can't
  get to take n while A holds m.

This analysability is why OSEK/AUTOSAR use immediate ceiling ("resources").
</details>

### A2. Make a Linux box hard(er) real-time

You must run a 10 kHz control loop (100 µs period, 30 µs compute, max latency budget 50 µs) on an x86 industrial PC
with Linux. Give a complete configuration plan, and how you'd validate it.

<details>
<summary>Solution</summary>

**Kernel:** PREEMPT_RT (mainline since 6.12). Boot with:

- `isolcpus=domain,managed_irq,3 nohz_full=3 rcu_nocbs=3 irqaffinity=0-2`, which dedicates core 3;
- `intel_idle.max_cstate=1 processor.max_cstate=1` (or hold `/dev/cpu_dma_latency` at 0);
- a fixed frequency (performance governor), and turbo disabled for consistency;
- in the BIOS: disable SMT on the RT core (or entirely), and minimise SMIs (no legacy USB emulation, no power
  management features that trigger SMIs).

**The application:**

- `mlockall(MCL_CURRENT|MCL_FUTURE)`, pre-fault stack and heap, no allocation, I/O or logging in the loop (hand data to
  a non-RT thread through a lock-free ring, topic 13).
- SCHED_FIFO 90 (or SCHED_DEADLINE), pinned to core 3.
- PI mutexes only (`PTHREAD_PRIO_INHERIT`), and no shared locks with non-RT code if possible.
- Absolute-time `clock_nanosleep`, or better, wake on the device's own interrupt (a threaded IRQ at a priority just
  above the control thread).

**The system:** move all IRQs and kernel threads off core 3; disable `irqbalance`; check RT throttling settings; and use
devices with RT-friendly drivers (EtherCAT master: IgH or SOEM).

**Validation:**

- Run cyclictest (or `rtla timerlat`) on core 3 at 100 µs for **24–72 hours** under worst-case stress (`stress-ng` on
  the other cores: CPU, memory, I/O, network flood, GPU), and record the max latency histogram.
- The max must stay < 50 µs with margin.
- Keep `rtla timerlat` with auto-analysis running in the background to catch the cause of any outlier.
- Re-validate after every kernel, BIOS or hardware change.

If 50 µs can't be met, move the loop to a co-processor or an RTOS core (mixed criticality).
</details>
