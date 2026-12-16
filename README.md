# Operating systems: from fundamentals to the Linux kernel

[![CI](https://github.com/ahmedramzyelsheikh/operating-systems/actions/workflows/ci.yml/badge.svg)](https://github.com/ahmedramzyelsheikh/operating-systems/actions/workflows/ci.yml)

A complete study path for **operating systems**, from "what does a kernel do?" to virtual memory, file systems,
io_uring, kernel modules, eBPF, hypervisors and containers. The path has **40 topics in 7 parts**, and every topic
includes:

* **Theory**, in depth, with Mermaid diagrams, tables, worked examples, Linux specifics and pitfalls.
* **Exercises at three levels** (🟢 basic, 🟡 medium, 🔴 advanced), each with a worked solution.
* **A tested C practical on Linux** where code makes the idea click: a shell, a scheduler simulator, spinlocks and
  futex mutexes, a page-table walker, a malloc, an inode file system with a journal, an epoll server and raw
  io_uring, a kernel module and a character driver, a ptrace-based strace, a virtual machine built on KVM, and a
  container made from namespaces and cgroups by hand.

The theory follows the **three easy pieces** of the classic OSTEP book (virtualization, concurrency, persistence),
then goes inside the Linux kernel and out to virtualization, security and current research. The material draws on
the books, courses, university courses, websites and papers in **[REFERENCES.md](REFERENCES.md)**, including:

* *Operating Systems: Three Easy Pieces* (Arpaci-Dusseau)
* *Operating System Concepts* (Silberschatz) and *Modern Operating Systems* (Tanenbaum)
* *The Linux Programming Interface* (Kerrisk) and *Computer Systems: A Programmer's Perspective* (Bryant & O'Hallaron)
* the xv6 book and MIT 6.1810
* *Systems Performance* (Gregg) and the kernel's own documentation and LWN
* classic papers: UNIX, Mesa monitors, FFS, LFS, Xen, L4, Exokernel and "A Decade of Wasted Cores"

## How to use this repository

* **Learning operating systems from scratch.** Follow the parts in order; each part builds on the one before. Do the
  🟢 exercises as you go and come back for the 🟡 and 🔴 ones later.
* **Preparing for systems or kernel work.** Start from the [study plans](#study-plans) below.
* **Looking something up.** Every topic stands alone and links to related topics.

Each topic folder contains:

| File | What's inside |
|------|---------------|
| `README.md` | the theory: concepts, diagrams, tables, Linux examples, pitfalls, "check your understanding", references |
| `exercises.md` | 🟢 basic, 🟡 medium and 🔴 advanced exercises, each with a hidden worked solution |
| `practical/` | C programs on Linux with tests (`make test`): the idea implemented small and clear |

The practicals are plain C17 on Linux with no dependencies beyond the C library. Simulations (schedulers, page
replacement, RAID, journaling) are deterministic, and the tests check exact results. Labs that touch real kernel
features (io_uring, seccomp, KVM, namespaces, kernel modules) run against the live kernel, and skip themselves with a
clear `SKIP` line when the machine can't run them (no root, feature disabled). CI runs everything on Ubuntu with
root, so every lab is exercised there.

## Requirements

* A Linux machine, VM or **WSL 2** with `gcc` and `make` (`sudo apt install build-essential`).
* Optional: `strace`, `gdb`, `perf`, `bpftrace`, and the headers for your kernel (`linux-headers-$(uname -r)`) for
  the kernel module labs; root (or `sudo`) for the module, container and KVM labs.
* A Markdown viewer that renders [Mermaid](https://mermaid.js.org/) diagrams (GitHub, VS Code, JetBrains IDEs).

```bash
bash scripts/test-labs.sh            # build and test every practical
bash scripts/test-labs.sh 05 24      # only topics 05 and 24
make -C topics/05-processes/practical test
```

---

## Roadmap

```mermaid
flowchart LR
    P1[Part 1<br/>Foundations<br/>01–04] --> P2[Part 2<br/>Processes &<br/>scheduling 05–09]
    P2 --> P3[Part 3<br/>Concurrency<br/>10–14]
    P3 --> P4[Part 4<br/>Memory<br/>15–20]
    P4 --> P5[Part 5<br/>Storage &<br/>file systems 21–27]
    P5 --> P6[Part 6<br/>Inside the<br/>Linux kernel 28–34]
    P6 --> P7[Part 7<br/>Virtualization,<br/>security & beyond 35–40]
```

<!-- roadmap:start -->
Legend: ✅ written — all 40 topics are complete (35 with a tested practical).

### Part 1 — Foundations

| # | Topic | Covers | Practical | |
|---|---|---|---|---|
| 01 | [What is an operating system?](topics/01-what-is-an-operating-system/README.md) | abstractions, kernel and user space, monolithic vs microkernel, a short history | — | ✅ |
| 02 | [The hardware the OS builds on](topics/02-hardware-for-the-os/README.md) | privilege levels, interrupts and exceptions, timers, the memory hierarchy | MemoryHierarchy: measuring cache and memory latency | ✅ |
| 03 | [System calls and the kernel boundary](topics/03-system-calls/README.md) | the syscall ABI, libc wrappers, errno, the vDSO, strace | Syscalls: libc, syscall() and raw assembly; the cost of crossing | ✅ |
| 04 | [A tour of Linux for OS students](topics/04-linux-for-os-students/README.md) | shell, /proc, /sys, man pages, the toolbox | MiniPs: a ps built on /proc | ✅ |

### Part 2 — Processes and scheduling

| # | Topic | Covers | Practical | |
|---|---|---|---|---|
| 05 | [Processes](topics/05-processes/README.md) | fork, exec, wait, process states, task_struct | MiniShell: fork/exec/wait, pipes, redirection | ✅ |
| 06 | [Signals and the process lifecycle](topics/06-signals-and-process-lifecycle/README.md) | signals, handlers, zombies, orphans, sessions, job control | SignalLab: handlers, reaping, self-pipe, signalfd | ✅ |
| 07 | [Threads](topics/07-threads/README.md) | pthreads, kernel vs user threads, clone, thread-local storage | ThreadLab: pthreads, TLS and a thread made with clone() | ✅ |
| 08 | [CPU scheduling](topics/08-cpu-scheduling/README.md) | FCFS, SJF, RR, MLFQ, lottery and stride, CFS, EEVDF, sched_ext | SchedSim: a simulator with six policies | ✅ |
| 09 | [Inter-process communication](topics/09-inter-process-communication/README.md) | pipes, FIFOs, shared memory, message queues, UNIX sockets | IpcLab: a shared-memory ring and descriptor passing | ✅ |

### Part 3 — Concurrency

| # | Topic | Covers | Practical | |
|---|---|---|---|---|
| 10 | [Race conditions and locks](topics/10-locks/README.md) | critical sections, spinlocks, ticket locks, futexes | Locks: TAS, ticket and futex-based mutexes | ✅ |
| 11 | [Condition variables, semaphores and monitors](topics/11-condition-variables-and-semaphores/README.md) | producer-consumer, readers-writers, monitors | SyncPatterns: bounded buffer, RW lock, semaphores | ✅ |
| 12 | [Deadlock](topics/12-deadlock/README.md) | the four conditions, prevention, banker's algorithm, detection, lockdep | DeadlockLab: banker's algorithm and a mini lockdep | ✅ |
| 13 | [Memory models and lock-free programming](topics/13-memory-models-and-lock-free/README.md) | C11 atomics, ordering, barriers, RCU, ABA | LockFree: SPSC ring, Treiber stack, litmus tests | ✅ |
| 14 | [Concurrency bugs and tools](topics/14-concurrency-bugs-and-tools/README.md) | atomicity and order violations, ThreadSanitizer, Helgrind, KCSAN | RaceHunt: bugs caught by ThreadSanitizer | ✅ |

### Part 4 — Memory

| # | Topic | Covers | Practical | |
|---|---|---|---|---|
| 15 | [Address spaces](topics/15-address-spaces/README.md) | virtual addresses, process layout, ASLR, /proc/pid/maps | Layout: mapping your own address space | ✅ |
| 16 | [Paging and TLBs](topics/16-paging-and-tlbs/README.md) | page tables, multi-level paging on x86-64, TLBs, shootdowns | PageWalk: a 4-level page-table simulator | ✅ |
| 17 | [Virtual memory](topics/17-virtual-memory/README.md) | page faults, demand paging, swapping, replacement, working sets, thrashing | Replacement: FIFO, LRU, Clock, OPT and Belady's anomaly | ✅ |
| 18 | [Memory allocation](topics/18-memory-allocation/README.md) | free lists, fragmentation, buddy allocator, slab/SLUB, malloc internals | Allocators: a malloc and a buddy allocator | ✅ |
| 19 | [mmap, copy-on-write and shared memory](topics/19-mmap-and-copy-on-write/README.md) | file mappings, MAP_SHARED, copy-on-write after fork | MmapLab: file mappings, sharing, COW faults | ✅ |
| 20 | [Linux memory management in practice](topics/20-linux-memory-management/README.md) | overcommit, the OOM killer, THP, NUMA, memory cgroups, MGLRU | MemStat: RSS, faults and overcommit observed | ✅ |

### Part 5 — Storage and file systems

| # | Topic | Covers | Practical | |
|---|---|---|---|---|
| 21 | [I/O devices, interrupts and DMA](topics/21-io-devices-and-interrupts/README.md) | device registers, polling vs interrupts, DMA, the driver model | — | ✅ |
| 22 | [Storage devices, RAID and the block layer](topics/22-storage-devices-and-raid/README.md) | HDDs, SSDs, NVMe, RAID levels, I/O schedulers | RaidSim: RAID 0, 1 and 5 with reconstruction | ✅ |
| 23 | [The file system interface](topics/23-file-system-interface/README.md) | files, directories, links, permissions, file descriptors | FsTools: stat, ls -l, links and sparse files | ✅ |
| 24 | [File system implementation](topics/24-file-system-implementation/README.md) | inodes, bitmaps, extents, directories, FUSE | TinyFs: an inode file system on a disk image | ✅ |
| 25 | [Crash consistency and journaling](topics/25-crash-consistency-and-journaling/README.md) | fsck, journaling, copy-on-write and log-structured file systems | Journal: write-ahead logging with crash injection | ✅ |
| 26 | [The page cache and durability](topics/26-page-cache-and-durability/README.md) | buffered vs direct I/O, writeback, fsync, atomic replace | Durability: fsync, rename and O_DIRECT | ✅ |
| 27 | [Event-driven and asynchronous I/O](topics/27-event-driven-and-async-io/README.md) | select, poll, epoll, io_uring | AsyncIo: an epoll server and raw io_uring | ✅ |

### Part 6 — Inside the Linux kernel

| # | Topic | Covers | Practical | |
|---|---|---|---|---|
| 28 | [Booting](topics/28-booting/README.md) | firmware and UEFI, bootloaders, kernel start-up, initramfs, systemd | — | ✅ |
| 29 | [Kernel architecture and modules](topics/29-kernel-modules/README.md) | kernel structure, kbuild, loadable modules, procfs | HelloModule: a module with a /proc file | ✅ |
| 30 | [Writing device drivers](topics/30-device-drivers/README.md) | character and misc devices, file_operations, the device model | CharDriver: a ring-buffer character device | ✅ |
| 31 | [The networking stack](topics/31-networking-stack/README.md) | sockets, TCP/IP in the kernel, sk_buff, NAPI, XDP | NetLab: TCP and UDP from the socket API down | ✅ |
| 32 | [Linking and loading](topics/32-linking-and-loading/README.md) | ELF, static and dynamic linking, PLT/GOT, ld.so, LD_PRELOAD | ElfLab: a mini readelf, dlopen and interposition | ✅ |
| 33 | [Tracing and eBPF](topics/33-tracing-and-ebpf/README.md) | ptrace, ftrace, perf, bpftrace, libbpf, CO-RE | MiniStrace: a ptrace system-call tracer | ✅ |
| 34 | [Performance analysis](topics/34-performance-analysis/README.md) | the USE method, flame graphs, profiling, off-CPU analysis | UseCheck: a USE-method checker on /proc | ✅ |

### Part 7 — Virtualization, security and beyond

| # | Topic | Covers | Practical | |
|---|---|---|---|---|
| 35 | [Virtualization and hypervisors](topics/35-virtualization/README.md) | trap-and-emulate, VT-x and AMD-V, EPT, KVM, virtio, microVMs | TinyKvm: a virtual machine with the KVM API | ✅ |
| 36 | [Containers from scratch](topics/36-containers/README.md) | namespaces, cgroups v2, pivot_root, overlayfs, seccomp | MiniContainer: namespaces and cgroups by hand | ✅ |
| 37 | [Operating system security](topics/37-os-security/README.md) | permissions, capabilities, ASLR, NX, canaries, seccomp, LSMs, Spectre | Sandbox: seccomp-bpf, Landlock and stack canaries | ✅ |
| 38 | [Real-time and embedded systems](topics/38-real-time-and-embedded/README.md) | PREEMPT_RT, latency, RTOSes, embedded Linux | Latency: a cyclictest-style latency meter | ✅ |
| 39 | [Distributed file systems and OS ideas](topics/39-distributed-file-systems/README.md) | NFS, AFS, Plan 9, GFS, Ceph | — | ✅ |
| 40 | [Case studies and the frontier](topics/40-case-studies-and-the-frontier/README.md) | xv6, Windows NT, XNU, FreeBSD, seL4, unikernels, Rust in Linux | — | ✅ |
<!-- roadmap:end -->

## Study plans

| Goal | Path | Time |
|---|---|---|
| **University OS course equivalent** | 01–03, 05, 07, 08, 10–12, 15–18, 21, 23–25 | ~10 weeks |
| **Systems programmer on Linux** | 03, 04, 05, 06, 07, 09, 19, 23, 26, 27, 31, 32 | ~6 weeks |
| **Concurrency in depth** | 07 → 10 → 11 → 12 → 13 → 14 | ~3 weeks |
| **Kernel developer track** | 02, 03, 16, 21, 28, 29, 30, 33, 40 | ~6 weeks |
| **Cloud and infrastructure engineer** | 08, 20, 26, 27, 34, 35, 36, 37 | ~4 weeks |
| **Everything** | all parts in order, every exercise and practical | ~4 months at ~8 h/week |

A suggested rhythm for each topic: read the README, answer "Check your understanding" without looking, run the
practical and read its tests, then do the exercises. Keep a terminal open: almost every section has a command to try.

## Repository layout

```text
operating-systems/
├── README.md                  ← you are here
├── REFERENCES.md              ← books, courses, university courses, papers, specs and websites per topic
├── topics/
│   └── NN-topic-name/
│       ├── README.md          ← theory
│       ├── exercises.md       ← exercises + solutions
│       └── practical/         ← C sources, tests, Makefile (make test)
├── lib/check.h                ← the tiny test harness every practical uses
├── mk/lab.mk                  ← shared build rules
├── scripts/                   ← run all labs, check links
└── .github/workflows/ci.yml   ← builds and tests every practical on Ubuntu, checks links
```

## Conventions

* C17 (`-std=gnu17`) with `-Wall -Wextra -Werror`; every practical builds with `make` and tests with `make test`.
* Tests are small C programs using `lib/check.h`, sometimes with a `test.sh`; read them as the demonstration of each
  idea.
* Commands and output shown in the READMEs come from Linux (x86-64) unless stated otherwise; Arm and RISC-V
  differences are called out where they matter.
* Diagrams use Mermaid so they stay as text, diffable and editable.

## Licence

Personal study material. Quotations and ideas belong to their respective authors, credited in each topic and in
[REFERENCES.md](REFERENCES.md).
