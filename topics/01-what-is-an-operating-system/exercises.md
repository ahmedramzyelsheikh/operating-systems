# 01 · Exercises — What is an operating system?

---

## 🟢 Basic

### B1. Which piece?

Classify each OS feature as virtualization, concurrency or persistence: (a) two programs both use address
`0x400000` without conflict; (b) a database survives a power cut without losing committed data; (c) two threads
increment a shared counter correctly; (d) ten programs share one CPU core; (e) `rename()` is atomic.

<details>
<summary>Solution</summary>

(a) Virtualization (of memory: separate address spaces). (b) Persistence (journaling, fsync). (c) Concurrency
(locks, atomics). (d) Virtualization (of the CPU: time-sharing). (e) Persistence (crash-consistent metadata updates),
with a concurrency aspect too (no other process sees a half-renamed file).
</details>

### B2. Into the kernel

For each event, say whether it enters the kernel through a system call, an exception or an interrupt: (a) `read()`
on a file; (b) the timer fires every 4 ms; (c) a program touches a page not yet in memory; (d) a network packet
arrives; (e) a program executes `int3` (a breakpoint); (f) `exit(0)`.

<details>
<summary>Solution</summary>

(a) System call. (b) Interrupt. (c) Exception (page fault). (d) Interrupt (from the NIC). (e) Exception (a software
breakpoint trap). (f) System call (`exit_group`).
</details>

### B3. Kernel or user space?

Where does each run on a typical Linux system? (a) `printf`'s formatting; (b) the code that writes bytes to the
terminal device; (c) `malloc`; (d) the TCP retransmission timer; (e) the dynamic loader; (f) the ext4 journal.

<details>
<summary>Solution</summary>

(a) User space (libc). (b) Kernel (the TTY layer and driver). (c) User space (libc's allocator, which asks the kernel
for memory with `brk` or `mmap` only occasionally). (d) Kernel (network stack). (e) User space (`ld.so`). (f) Kernel
(ext4 and jbd2).
</details>

---

## 🟡 Medium

### M1. Mechanism vs policy

Identify the mechanism and the policy in each: (a) Linux's `cpufreq` governors; (b) the OOM killer; (c) Linux's
I/O schedulers (`mq-deadline`, `bfq`, `none`); (d) `nice` values.

<details>
<summary>Solution</summary>

- **(a)** Mechanism: the driver that changes the CPU frequency. Policy: the governor (`performance`, `powersave`,
  `schedutil`) deciding when and to what frequency.
- **(b)** Mechanism: killing a process to free memory. Policy: choosing the victim (the `oom_score` heuristic, tunable
  via `oom_score_adj`).
- **(c)** Mechanism: the block layer's request queues and dispatch. Policy: which request to dispatch next.
- **(d)** Mechanism: the scheduler's weighting of CPU time. Policy: the administrator's or user's choice of priority
  (the nice value itself), which maps to a weight.
</details>

### M2. A driver bug

A buggy Wi-Fi driver dereferences a NULL pointer. Describe what happens on Linux (monolithic) and on a microkernel
system like QNX or MINIX 3.

<details>
<summary>Solution</summary>

**Linux:** the driver runs in kernel space, so the fault is a kernel oops. Depending on the context, the kernel kills
the current task and taints itself, or panics (with `panic_on_oops`). Kernel state may be corrupted: the system is
untrustworthy until rebooted. A Wi-Fi bug can take down the database server running on the same machine.

**Microkernel:** the driver is a user-space process. The fault kills only that process. A reincarnation server
(MINIX 3) or supervisor restarts it, and other services keep running, perhaps losing the Wi-Fi connection briefly.

The price is IPC on the path between the network stack and the driver, which modern microkernels make small.
</details>

### M3. Count the boundary crossings

Run `strace -c -f python3 -c 'print(1)'` and `strace -c -f /bin/true` (or reason about them if you can't). Why does
Python make so many more system calls? Which calls dominate, and why?

<details>
<summary>Solution</summary>

`/bin/true` makes a few dozen calls: `execve`, the dynamic loader mapping libc (`openat`, `mmap`, `mprotect`, `close`),
`brk`, `arch_prctl`, `set_tid_address`, `exit_group`.

Python makes hundreds to thousands: the interpreter searches for and opens many module files (`newfstatat`, `openat`,
`read`, `getdents64`), maps shared libraries and `.pyc` files, sets up signal handlers (`rt_sigaction`), and allocates
memory (`mmap`, `brk`).

**Dominant calls:** file lookups (`newfstatat`/`openat`) from the import system, and `mmap`/`read` to load code. The
lesson: start-up cost is mostly the loader and the file system, which is why tools like `strace` and `perf trace` are
the first stop when "it's slow to start".
</details>

---

## 🔴 Advanced

### A1. Design the boundary

You're designing an OS for a car's infotainment and driver-assistance computer. Media playback, maps and third-party
apps run alongside braking assistance. Choose a kernel architecture and isolation strategy, and justify it.

<details>
<summary>Solution</summary>

**Separate criticality levels, strongly:**

- Run safety functions (driver assistance) on a **certified RTOS or microkernel** (QNX, seL4-based, or a separate
  real-time core), with deterministic scheduling (topic 38).
- Run infotainment and apps on **Linux or Android** in its own partition.
- Use a **hypervisor** (a separation kernel) to partition CPUs, memory and devices between them, so an Android crash
  or exploit can't touch the safety domain (topic 35).

**Why:** a monolithic kernel can't give the fault isolation and verifiability required for safety. A microkernel gives
small trusted code and restartable services. Linux gives the app ecosystem and drivers. Communication between domains
goes through narrow, validated channels.

This is how many vehicles are actually built (mixed-criticality systems).
</details>

### A2. Where should it live?

For each feature, argue whether it belongs in the kernel or in user space, and name a real system that made the other
choice: (a) a file system; (b) a TCP stack; (c) a GUI window system; (d) a packet filter firewall; (e) a CPU scheduler
policy.

<details>
<summary>Solution</summary>

- **(a) File system:** usually in the kernel, for performance and the shared page cache. **FUSE** puts file systems in
  user space (sshfs, many cloud file systems): easier to write and safer, but slower.
- **(b) TCP stack:** in the kernel, for sharing between processes and security. **User-space stacks** (DPDK-based,
  mTCP, Google's Snap) bypass the kernel for very high packet rates.
- **(c) Window system:** in user space on Linux (X11, Wayland compositors). Early Windows NT moved parts of GDI into the
  kernel (win32k.sys) for speed, at a large security cost.
- **(d) Packet filter:** in the kernel (netfilter/nftables), so it applies to all traffic. **eBPF/XDP** runs
  user-supplied filters inside the kernel, safely verified: a middle path.
- **(e) Scheduler policy:** in the kernel (CFS/EEVDF). **sched_ext** lets BPF programs define the policy, loaded from
  user space; ghOSt (Google) delegated decisions to a user-space agent.

The trend: keep **mechanisms** in the kernel, and make **policies** loadable and safe (eBPF).
</details>
