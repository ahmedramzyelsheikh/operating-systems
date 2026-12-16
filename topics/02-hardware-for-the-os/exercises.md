# 02 · Exercises — The hardware the OS builds on

---

## 🟢 Basic

### B1. Name the mechanism

Which hardware feature makes each possible? (a) A runaway `while(1);` doesn't freeze the machine; (b) process A can't
read process B's memory; (c) a program can't disable interrupts; (d) a disk transfer doesn't occupy the CPU; (e) a
program can use memory that isn't loaded yet.

<details>
<summary>Solution</summary>

(a) The **timer interrupt**. (b) The **MMU** and per-process page tables. (c) **Privilege levels**: `cli` is privileged.
(d) **DMA** and completion interrupts. (e) **Restartable page faults** (with the MMU's present bit).
</details>

### B2. Read the latency table

Using the practical's output (32 KiB 0.92 ns, 128 KiB 2.73 ns, 1 MiB 10 ns, 64 MiB 103 ns), estimate how long it takes
to follow 10 million random pointers in (a) a 20 KiB structure and (b) a 1 GiB structure.

<details>
<summary>Solution</summary>

(a) About 10⁷ × 0.92 ns ≈ **9 ms** (L1). (b) At least 10⁷ × ~115 ns ≈ **1.15 s** (DRAM, plus TLB misses). It's the same
code and the same number of operations, but **two orders of magnitude** apart. Data layout and working-set size often
matter more than instruction counts.
</details>

### B3. Arm and RISC-V names

What are the Arm and RISC-V equivalents of: x86's ring 3, ring 0, the `syscall` instruction, and the CR3 register?

<details>
<summary>Solution</summary>

| x86-64 | Arm (AArch64) | RISC-V |
|---|---|---|
| Ring 3 | EL0 | U-mode |
| Ring 0 | EL1 | S-mode |
| `syscall` | `svc #0` | `ecall` |
| CR3 (page-table root) | `TTBR0_EL1` / `TTBR1_EL1` | `satp` |
</details>

---

## 🟡 Medium

### M1. Why random?

Modify `latency.c` (or reason about it) to walk the slots **sequentially** (slot i points to slot i+1). What happens
to the measured latency for large working sets, and why?

<details>
<summary>Solution</summary>

Large working sets become much faster per load: a few ns instead of ~100 ns. The **hardware prefetcher** detects the
sequential stride and fetches lines before they're needed, and each 4 KiB page is used fully before the next TLB
miss.

The benchmark then measures memory **bandwidth** under prefetching, not **latency**. Sattolo's random single cycle
defeats the prefetcher and makes every load depend on the previous one, so you see the true load-to-use latency.
</details>

### M2. Count the cycles of a system call

A `getppid()` system call takes about 50–100 ns on a modern CPU without mitigations, and 200–500 ns or more with some
Spectre/Meltdown mitigations enabled. List the hardware and kernel steps that this time is spent on.

<details>
<summary>Solution</summary>

1. The `syscall` instruction: switch to ring 0, load the kernel entry point from `MSR_LSTAR`.
2. The entry code saves user registers on the kernel stack.
3. **Mitigations:** with KPTI, a CR3 switch to the kernel page tables (and a TLB/PCID cost); IBRS/retpolines or other
   speculative-execution barriers on indirect branches; clearing CPU buffers on return (MDS mitigation).
4. Look up the handler in the syscall table, and run `getppid` (a few loads).
5. Return checks (pending signals, rescheduling), restore registers, the CR3 switch back, then `sysret`.

The handler itself is a few nanoseconds. The cost is the **boundary**, which is why the vDSO (topic 03), batching and
io_uring (topic 27) exist.
</details>

### M3. False sharing

Two threads each increment their own counter 100 million times. The counters are adjacent `long`s in a struct. Why is
this much slower than when each counter is in its own 64-byte-aligned slot?

<details>
<summary>Solution</summary>

Both counters live in **one cache line**. Each write needs the line in the Modified state in the writing core's cache,
so the coherence protocol moves the line back and forth between the cores on every increment (or close to it). That
costs tens of nanoseconds per transfer, instead of ~1 ns for an L1 hit.

Padding each counter to its own line (`alignas(64)`, or the kernel's `____cacheline_aligned`) removes the sharing.
Topic 10's practical measures it.
</details>

---

## 🔴 Advanced

### A1. A world without a timer

Design an OS for a CPU with privilege levels and an MMU but **no timer interrupt**. How would you keep one program from
monopolising the CPU? What do you give up?

<details>
<summary>Solution</summary>

Options:

- **Cooperative multitasking:** programs must yield (classic Mac OS, Windows 3.x). A buggy or malicious loop hangs the
  system. It's acceptable only when all code is trusted.
- **Instrumentation:** the compiler or loader inserts yield checks at loop back-edges and function entries (like some
  language runtimes and managed OSes, e.g. Singularity's verified code). It needs a trusted toolchain, or verification
  of the binaries.
- **Use another interrupt source as a clock:** a device that interrupts periodically (a NIC, or a disk you poll
  repeatedly), which is a timer in disguise.
- **A watchdog** from another core or chip, which resets or interrupts a hung core.

**You give up** isolation of CPU time between untrusted programs, and responsiveness guarantees.
</details>

### A2. Explain the steps in your own table

Run `bin/latency` on your machine. Identify the L1, L2 and L3 sizes from the steps, and compare them with `lscpu` or
`/sys/devices/system/cpu/cpu0/cache/index*/size`. Explain any step that doesn't match a cache size.

<details>
<summary>Solution</summary>

Steps usually appear just after each cache capacity is exceeded: e.g. 32 KiB → 64 KiB (L1), around 1–2 MiB (L2) and
around the L3 size.

**Extra steps** that don't match a cache size are often **TLB reach**. With 4 KiB pages, a 64-entry L1 dTLB covers
only 256 KiB, and a ~1,500-entry L2 TLB covers ~6 MiB. Beyond that, every load also needs a page walk, whose own
accesses may miss in the caches. That's why the 8 MiB row in the example is slower than the L3 latency alone would
suggest, and why huge pages help large working sets (topic 20).

Other effects: shared L3 slices (non-uniform L3 latency), noisy neighbours in VMs, and the frequency scaling of the
CPU.
</details>
