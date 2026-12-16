# 02 · The hardware the OS builds on

> The OS is built on a handful of hardware features: **privilege levels** that stop programs from doing whatever
> they like, **traps** (exceptions, interrupts and system-call instructions) that hand control to the kernel, a
> **timer** that lets the kernel take the CPU back, an **MMU** that translates virtual addresses, and a **memory
> hierarchy** whose speed varies by two orders of magnitude. This topic covers what each feature is, how x86-64, Arm
> and RISC-V name it, and why the OS can't exist without it.
> Practical: measure your own machine's memory hierarchy by pointer chasing, and watch the CPU refuse a privileged
> instruction from user mode.

---

## 1. The CPU's view: fetch, decode, execute, and state

A core repeatedly fetches the instruction at the **program counter**, executes it, and updates its **registers**.
That register state (general registers, stack pointer, program counter, flags) is what a **context switch** saves and
restores (topic 05). Everything else the OS needs is **extra hardware** around this loop.

## 2. Privilege levels

| | x86-64 | Arm (AArch64) | RISC-V | Used by |
|---|---|---|---|---|
| Most privileged | Ring 0 (and SMM, VMX root) | EL3 (secure monitor), EL2 (hypervisor) | M-mode (machine) | Firmware, hypervisors |
| Kernel | Ring 0 | EL1 | S-mode (supervisor) | The OS kernel |
| User | Ring 3 | EL0 | U-mode | Applications |

In user mode, the CPU refuses **privileged instructions**:

* changing page tables (`mov cr3` on x86, `satp` on RISC-V);
* disabling interrupts (`cli`), halting (`hlt`);
* accessing I/O ports or device registers, unless the kernel maps them;
* reading or writing control and model-specific registers.

Trying one causes a **fault** (a general-protection fault on x86) that enters the kernel, which usually kills the
process with `SIGSEGV` or `SIGILL`. The practical does exactly this with `hlt`.

## 3. Traps: how control enters the kernel

All three kinds of entry use the same hardware path: save the current program counter and a few registers, switch to
the kernel's privilege level and stack, and jump to a handler found in a table set up by the kernel (the **IDT** on
x86, the **vector table** on Arm, `stvec` on RISC-V).

```mermaid
sequenceDiagram
  participant U as User program (ring 3)
  participant CPU
  participant K as Kernel (ring 0)
  U->>CPU: syscall / fault / device interrupt
  CPU->>CPU: save RIP, RSP, RFLAGS; switch to kernel stack; raise privilege
  CPU->>K: jump to handler from IDT / MSR_LSTAR
  K->>K: save remaining registers, handle the event
  K->>CPU: sysret / iret
  CPU->>U: restore registers, drop privilege, continue
```

| Kind | Cause | Synchronous? | Examples |
|---|---|---|---|
| **System call** | The program asks (`syscall` on x86-64, `svc` on Arm, `ecall` on RISC-V) | Yes | `read`, `write`, `mmap` |
| **Exception (fault/trap/abort)** | The current instruction can't complete | Yes | Page fault, divide by zero, breakpoint, invalid opcode |
| **Interrupt** | A device or timer signals the CPU | No (asynchronous) | Timer tick, NIC packet, disk completion, inter-processor interrupt (IPI) |

A **fault** is restartable: after a page fault, the kernel loads the page and the faulting instruction runs again
(topic 17). This restartability is what makes demand paging possible.

## 4. The timer: taking the CPU back

Without a timer interrupt, a program in an infinite loop would keep the CPU forever: the kernel only runs when
something traps. Every core has a programmable timer (the local APIC timer on x86, the generic timer on Arm, `mtime`
on RISC-V). The kernel programs it so it regains control, which is how **preemptive multitasking** works (topic 08).

Linux used a fixed periodic tick (`CONFIG_HZ`, typically 250 or 1000 Hz). Modern kernels are **tickless**
(`NO_HZ_IDLE`, `NO_HZ_FULL`): idle cores, and cores running a single task, stop the tick to save power and reduce
jitter.

## 5. Memory protection and the MMU

The **memory management unit** translates every virtual address a program uses into a physical one, through **page
tables** set up by the kernel (topic 16). Each page table entry also carries permission bits: present, writable,
user-accessible, executable (NX). The **TLB** caches recent translations. A miss walks the page tables in hardware
(on x86 and Arm).

This gives isolation for free: a process simply has no mapping for another process's memory, or for kernel memory
(or only a supervisor-only mapping, protected further by KPTI after Meltdown, topic 37).

Extra protections: **SMEP/SMAP** (x86) and **PXN/PAN** (Arm) stop the kernel from executing or accidentally reading
user memory, which defeats a whole class of exploits.

## 6. The memory hierarchy

| Level | Typical size (2026 desktop/server core) | Latency | Managed by |
|---|---|---|---|
| Registers | ~16–32 general registers | 0 cycles | Compiler |
| L1 data cache | 32–64 KiB per core | ~4–5 cycles (~1 ns) | Hardware |
| L2 cache | 1–3 MiB per core | ~12–16 cycles (~3–4 ns) | Hardware |
| L3 (last-level) cache | 8–100+ MiB shared | ~40–80 cycles (~10–20 ns) | Hardware |
| DRAM | GBs–TBs | ~80–120 ns | **OS** (allocation, paging) |
| NVMe SSD | TBs | ~10–100 µs | **OS** (page cache, file systems) |
| Hard disk | TBs | ~5–10 ms | **OS** |
| Network storage | PBs | ~0.1–10 ms | **OS** + distributed systems |

Output of this topic's practical on one machine (WSL 2, a recent x86-64 laptop):

```text
 working set   ns / load
       32 KiB        0.92     ← L1
      128 KiB        2.73     ← L2
        1 MiB       10.05     ← L3
        8 MiB       23.31     ← L3, with TLB misses starting
       64 MiB      103.50     ← DRAM
      256 MiB      115.37     ← DRAM + page walks
```

The steps are the cache sizes. Two lessons the OS relies on:

* **Locality matters.** Programs reuse recent data (temporal locality) and nearby data (spatial locality), which is why
  caches, the TLB, the page cache and page replacement all work.
* **Data moves in cache lines** (64 bytes on most CPUs). Two threads writing to different variables in the same line
  fight over it (**false sharing**, topic 10).

## 7. Multiple cores

* **Cache coherence** (MESI-family protocols) keeps each core's cached copy of a line consistent, but costs
  inter-core traffic: a contended lock bouncing between cores is slow (topic 10).
* **Memory ordering:** cores may reorder loads and stores (x86 allows store→load reordering; Arm and RISC-V allow
  much more), so lock-free code needs barriers (topic 13).
* **Atomic instructions** (`lock cmpxchg`, Arm LSE, RISC-V AMOs) are the foundation of every lock.
* **IPIs** let one core interrupt another: for rescheduling, and for **TLB shootdowns** after page tables change
  (topic 16).
* **NUMA:** in multi-socket machines, each socket has local memory; remote memory is slower (topic 20).

## 8. Devices

Devices are controlled through **registers**, reached by port I/O (`in`/`out` on x86) or, much more often,
**memory-mapped I/O**. They signal completion with **interrupts** (now usually MSI/MSI-X messages over PCIe), and move
data with **DMA**, writing straight into memory while the CPU does other work. An **IOMMU** restricts which memory a
device may DMA into (topic 21).

## 9. Pitfalls

* **Treating memory as uniformly fast.** The same algorithm can be 100× slower if its working set leaves the cache.
* **Benchmarking without a warm-up**, or with a working set the prefetcher can predict (sequential scans hide latency;
  that's why the practical uses a random cycle).
* **Assuming x86's memory ordering everywhere.** Code that "works" on x86 can break on Arm (topic 13).
* **Forgetting that a page-table change on one core needs a TLB shootdown on others.**

## 10. Check your understanding

1. What happens, step by step, when a user program executes a privileged instruction?
2. Compare system calls, exceptions and interrupts. Which are synchronous?
3. Why can't an OS provide preemptive multitasking without a timer interrupt?
4. Why must a page fault be restartable?
5. Why does the practical use a random single-cycle permutation rather than a sequential scan?
6. What is a TLB shootdown, and why does it need inter-processor interrupts?

## 11. Practical

`practical/` (`make test`):

| File | Shows |
|---|---|
| `chase.h` | pointer chasing over a random single cycle (Sattolo's algorithm), timed with `CLOCK_MONOTONIC` |
| `latency.c` | prints ns per dependent load for working sets from 4 KiB to 256 MiB: find your L1, L2, L3 and DRAM |
| `test_hierarchy.c` | the cycle visits every slot; DRAM is several times slower than L1; `hlt` in user mode raises `SIGSEGV` |

```bash
make -C topics/02-hardware-for-the-os/practical test
topics/02-hardware-for-the-os/practical/bin/latency
```

## References

* Randal Bryant & David O'Hallaron, *Computer Systems: A Programmer's Perspective*, 3rd ed., ch. 6 (memory
  hierarchy) and ch. 8 (exceptional control flow).
* Ulrich Drepper, "What Every Programmer Should Know About Memory" (2007).
* OSTEP ch. 6 "Mechanism: Limited Direct Execution".
* Intel 64 and IA-32 Architectures Software Developer's Manual, Vol. 3 (system programming); Arm Architecture
  Reference Manual (A-profile); *The RISC-V Instruction Set Manual, Volume II: Privileged Architecture*.
* xv6 book, ch. 4 "Traps and system calls".
* David Patterson & John Hennessy, *Computer Organization and Design* (RISC-V edition).
