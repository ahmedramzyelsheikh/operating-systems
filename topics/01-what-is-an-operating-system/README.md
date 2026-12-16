# 01 · What is an operating system?

> An operating system is the software that sits between programs and hardware. It **virtualizes** the machine
> (every program believes it has its own CPU and memory), **coordinates concurrency** (many things happen at once
> without corrupting each other), and **persists** data (files survive crashes and power loss). This topic builds the
> mental model the rest of the repository uses: the kernel and user space, the abstractions an OS provides
> (processes, address spaces, files, sockets), how programs ask the kernel for help (system calls), the main kernel
> designs (monolithic, microkernel, hybrid, exokernel, unikernel), and a short history that explains why things are
> the way they are. No practical yet: Part 1's practicals start in topic 02.

---

## 1. Three jobs

The book *Operating Systems: Three Easy Pieces* (OSTEP) organises the whole subject into three ideas, and this
repository follows it:

| Piece | The OS... | Examples | Topics |
|---|---|---|---|
| **Virtualization** | turns one physical resource into many virtual ones | each process has its own CPU (time-sharing) and its own memory (address spaces) | 05–09, 15–20, 35 |
| **Concurrency** | lets many activities run at once, correctly | threads, locks, condition variables, interrupt handlers | 07, 10–14 |
| **Persistence** | keeps data safe beyond a program's life and across crashes | files, directories, journaling, fsync | 21–27 |

On top of these sit **protection** (one program can't read another's memory or crash the machine), **resource
management** (who gets the CPU next, which page leaves memory), and **a standard interface** (the same program runs on
many machines).

## 2. The kernel and user space

The **kernel** is the part of the OS that runs with full hardware privileges. Everything else, including the shell,
the C library, and system daemons, runs in **user space** with restricted privileges.

```mermaid
flowchart TB
  subgraph US["User space (unprivileged, CPU ring 3 / EL0 / U-mode)"]
    A[bash] --- B[firefox] --- C[postgres]
    L[libc, libpthread, ld.so]
  end
  subgraph KS["Kernel space (privileged, ring 0 / EL1 / S-mode)"]
    SC[System call interface]
    P[Processes & scheduler] --- M[Memory manager] --- F[VFS & file systems] --- N[Network stack]
    D[Device drivers]
  end
  HW[(CPU, RAM, disks, NICs, timers)]
  A & B & C --> L --> SC
  SC --> P & M & F & N
  P & M & F & N --> D --> HW
```

The CPU enforces the boundary: in user mode, privileged instructions (disable interrupts, change page tables, talk
to devices directly) trap into the kernel instead of executing (topic 02). A program crosses into the kernel only in
three ways:

1. **System calls**: a deliberate request (`read`, `fork`, `mmap`), through a special instruction (topic 03).
2. **Exceptions**: the program did something that needs the kernel (a page fault, a division by zero).
3. **Interrupts**: a device or timer needs attention, unrelated to what the program is doing (topic 21).

Try it: `strace -c ls` counts the system calls a simple `ls` makes. On a typical Linux system that's 100–200 calls of
around 20–30 kinds.

## 3. The abstractions

| Abstraction | Virtualizes | What a program sees | Linux interface |
|---|---|---|---|
| **Process** | the CPU and the machine | "I'm running alone" | `fork`, `execve`, `wait`, `/proc/<pid>` |
| **Thread** | a CPU core | several flows of control sharing memory | `pthread_create` (`clone`) |
| **Address space** | physical memory | a private, huge, contiguous memory | `mmap`, `brk`, page faults |
| **File** | disk blocks | named, persistent byte sequences | `open`, `read`, `write`, `fsync` |
| **Directory** | disk metadata | a tree of names | `mkdir`, `rename`, `link` |
| **Socket** | the network card | reliable byte streams or datagrams | `socket`, `connect`, `send` |
| **File descriptor** | any of the above | a small integer to use with read/write | everything is a file (mostly) |

UNIX's lasting idea is that **many things look like files**: devices (`/dev/sda`), kernel state (`/proc`, `/sys`),
pipes and sockets all use `read` and `write` on a file descriptor. Plan 9 pushed this further (topic 39).

## 4. Mechanism and policy

A useful design principle: separate **mechanism** (how to do something) from **policy** (which thing to do).

* Mechanism: the context switch (save one process's registers, load another's). Policy: the scheduler, which picks
  who runs next (topic 08).
* Mechanism: page tables and page faults. Policy: which page to evict (topic 17).

Linux follows this widely: the scheduler classes, I/O schedulers, congestion control algorithms and LSMs are
pluggable policies over shared mechanisms, and with **sched_ext** and **eBPF**, some policies can even be loaded at
run time (topics 08, 33).

## 5. Kernel architectures

```mermaid
flowchart LR
  subgraph Mono["Monolithic (Linux, FreeBSD)"]
    m1[Apps] --> m2[One big kernel:<br/>FS, net, drivers, MM, sched]
  end
  subgraph Micro["Microkernel (seL4, QNX, MINIX 3)"]
    u1[Apps] --> u2[FS server] & u3[Net server] & u4[Driver servers]
    u2 & u3 & u4 --> u5[Tiny kernel: IPC, address spaces, threads]
  end
  subgraph Hyb["Hybrid (Windows NT, macOS XNU)"]
    h1[Apps] --> h2[Microkernel-style core<br/>+ most services in kernel space]
  end
```

| Design | Idea | Strengths | Weaknesses |
|---|---|---|---|
| **Monolithic** | All services in one privileged address space | Fast (function calls, shared data); simple to optimise | A bug in any driver can crash or compromise everything |
| **Microkernel** | Kernel only does IPC, scheduling, address spaces; everything else is user-space servers | Isolation, reliability, can be formally verified (seL4) | IPC cost on every service request (much reduced since L4) |
| **Hybrid** | A microkernel structure with services moved back into the kernel for speed | Pragmatic | The isolation benefits mostly disappear |
| **Exokernel / library OS** | Kernel only securely multiplexes hardware; abstractions live in user-level libraries | Applications choose their own abstractions | Hard to share; little mainstream use, but the ideas live on in kernel bypass (DPDK, SPDK) |
| **Unikernel** | Application and a minimal OS compiled into one image, running on a hypervisor | Tiny, fast to boot, small attack surface | One application per image; debugging is harder |

Linux is monolithic but **modular**: drivers and file systems can be loaded as modules at run time (topic 29). It
runs in a single address space, so a module has full kernel privileges.

The Tanenbaum–Torvalds debate (1992) argued exactly this trade-off. Thirty years later, both sides won somewhere:
Linux dominates servers and phones (Android), while microkernels run in cars, modems, the Intel ME, and wherever
formal assurance matters.

## 6. A short history

| Era | What happened | Why it still matters |
|---|---|---|
| 1950s | Batch systems: one job at a time, a resident monitor loads the next | The idea of an OS as a "program loader" |
| 1960s | Multiprogramming and time-sharing (CTSS, **Multics**); IBM OS/360 | Protection, virtual memory, hierarchical file systems |
| 1968 | Dijkstra's **THE** system: layered design, semaphores | Structure and synchronization |
| 1969–1974 | **UNIX** at Bell Labs (Thompson, Ritchie), in C | Files, processes, pipes, the shell: still the model today |
| 1970s–80s | BSD UNIX (virtual memory, sockets, FFS); Mach microkernel | The network stack and the VM design many systems inherited |
| 1991 | **Linux** (Torvalds), under the GPL; GNU user space | The dominant server, cloud, phone (Android) and supercomputer OS |
| 1993 | **Windows NT** (Cutler), hybrid design | The desktop and much of the enterprise |
| 2000s | Virtualization (VMware, **Xen**, KVM); macOS on XNU | The cloud runs on hypervisors (topic 35) |
| 2010s | Containers (namespaces + cgroups, Docker, Kubernetes); eBPF | The modern deployment unit (topic 36), programmable kernels (topic 33) |
| 2020s | io_uring; Rust in the Linux kernel (no longer experimental since Linux 7.0, 2026); sched_ext; confidential computing | Topics 27, 33, 40 |

## 7. What runs where on Linux

* **The kernel**: one image (`/boot/vmlinuz-*`) plus modules (`/lib/modules/$(uname -r)`), version shown by
  `uname -r`. In late 2026, mainline is at 7.x, with long-term releases such as 6.12 and 6.18 maintained for years.
* **PID 1**: the first user-space process, usually **systemd**, which starts everything else (topic 28).
* **The C library** (glibc or musl): wraps system calls, implements `printf`, `malloc` (topic 18), threads.
* **The dynamic loader** (`ld-linux-x86-64.so.2`): loads shared libraries when a program starts (topic 32).
* **Daemons**: services like `sshd`, `journald`, `udevd`.
* **Pseudo-file systems**: `/proc` (processes and kernel state), `/sys` (devices and drivers), `/dev` (device nodes)
  (topic 04).

```bash
uname -a                    # kernel version and architecture
ps -o pid,ppid,comm -p 1    # PID 1
ldd /bin/ls                 # the libraries and loader ls uses
cat /proc/version           # how the kernel was built
```

## 8. Pitfalls in thinking about OSes

* **"The OS is the GUI."** The desktop is an application. The OS is mostly invisible.
* **"System calls are just function calls."** Each one crosses a privilege boundary, costing from tens of nanoseconds to
  microseconds, and may block or be interrupted (topic 03).
* **"Microkernels are slow."** First-generation ones were. L4-family kernels made IPC fast enough that the cost is
  usually small compared with the isolation gained.
* **"Linux is the OS."** Linux is the kernel. A Linux distribution is the kernel plus GNU or other user space,
  systemd, package managers, and so on.
* **"Abstractions are free."** Every layer (page cache, buffering, scheduling) is a trade-off, and performance work
  is often about knowing when to bypass one.

## 9. Check your understanding

1. Name the three pieces of OSTEP, and give an example of what the OS does for each.
2. What are the three ways control passes from a program to the kernel?
3. Why does the CPU need at least two privilege levels?
4. Explain mechanism vs policy with one example from scheduling and one from memory.
5. Compare monolithic and microkernel designs. Where would you use each today?
6. Which user-space components does a "hello world" program depend on in Linux?

## References

* Remzi & Andrea Arpaci-Dusseau, *Operating Systems: Three Easy Pieces*, ch. 2 "Introduction to Operating Systems"
  (free at ostep.org).
* Andrew Tanenbaum & Herbert Bos, *Modern Operating Systems*, 5th ed., ch. 1.
* Dennis Ritchie & Ken Thompson, "The UNIX Time-Sharing System" (*CACM*, 1974).
* Jochen Liedtke, "On µ-Kernel Construction" (SOSP 1995); Gerwin Klein et al., "seL4: Formal Verification of an OS
  Kernel" (SOSP 2009).
* Dawson Engler, Frans Kaashoek & James O'Toole, "Exokernel" (SOSP 1995).
* Russ Cox, Frans Kaashoek & Robert Morris, *xv6: a simple, Unix-like teaching operating system*, ch. 1–2.
* The Linux kernel documentation (docs.kernel.org); kernelnewbies.org for what changed in each release.
