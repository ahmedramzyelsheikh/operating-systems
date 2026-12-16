# 40 · Case studies and the frontier

> The concepts of the previous 39 topics, seen whole: how real operating systems put them together, and where OS
> research and practice are heading. The case studies are UNIX and Linux, Windows NT, macOS/XNU, Android, FreeBSD, and
> the microkernel family (Mach, L4/seL4, QNX, Fuchsia). The frontier covers memory-safe kernels (Rust), formally
> verified kernels, kernel bypass and its return to the kernel (io_uring), extensibility with eBPF and sched_ext,
> memory disaggregation with CXL, heterogeneous hardware, confidential computing, and the datacenter as the computer.
> The topic closes with a map of where to go next.

---

## 1. Kernel architectures, revisited

```mermaid
flowchart LR
  subgraph Mono["monolithic (Linux, FreeBSD)"]
    direction TB
    U1[apps] --> K1["kernel: scheduler, VM, FS, net, drivers — one address space"]
  end
  subgraph Micro["microkernel (seL4, QNX, Zircon)"]
    direction TB
    U2[apps] --> S2[servers: FS, net, drivers in user space]
    S2 --> K2["kernel: IPC, threads, address spaces"]
  end
  subgraph Hybrid["hybrid (NT, XNU)"]
    direction TB
    U3[apps] --> K3["Mach/NT core + BSD/executive services, mostly in kernel mode"]
  end
```

The 1992 Tanenbaum–Torvalds debate ("LINUX is obsolete") framed the trade-off: microkernels isolate failures and are
easier to verify; monolithic kernels avoid IPC costs and were faster to build. Thirty years on, both won where their
strengths matter: Linux everywhere performance and ecosystem dominate; microkernels (QNX, seL4, many RTOSes) where
isolation and certification do. Since L4 (Liedtke, 1993) showed IPC can be fast, the performance argument has weakened.

## 2. Case studies

| | Linux | Windows NT | macOS / iOS (XNU) | Android | FreeBSD |
|---|---|---|---|---|---|
| Kernel type | monolithic, loadable modules | hybrid: microkernel-inspired executive, all in kernel mode | hybrid: Mach + BSD + IOKit in one kernel | Linux (GKI: a generic kernel + vendor modules) | monolithic, modules |
| Origins | 1991, Torvalds; GPL | 1993, Cutler (ex-VMS) | NeXTSTEP (1989): Mach 2.5 + 4.3BSD | 2008, on Linux | 4.4BSD-Lite (1994) |
| Processes and threads | tasks (`clone`), EEVDF, sched_ext | processes + threads, priority-based preemptive, 32 levels | Mach tasks/threads, BSD processes on top | Linux; apps forked from **Zygote** (pre-initialised runtime, copy-on-write) | processes, threads, ULE scheduler |
| IPC | pipes, sockets, futexes, io_uring, Binder (for Android) | ALPC, named pipes, COM/RPC | **Mach messages and ports** (capabilities), XPC | **Binder** (object-capability RPC with reference counting) | pipes, sockets, kqueue |
| Memory | page cache, folios, MGLRU, THP | working sets, section objects, prefetch (SuperFetch) | Mach VM objects, compressed memory | Linux + lmkd (low-memory killer driven by PSI), zRAM | UMA allocator, superpages |
| File systems | ext4, XFS, Btrfs, bcachefs (out of mainline since 2025) | NTFS, ReFS | APFS (copy-on-write, snapshots, encryption) | ext4/f2fs, file-based encryption | UFS2, **ZFS** (native) |
| Drivers | in-kernel C, now also Rust | WDM/KMDF in kernel, UMDF in user space; signed | IOKit (C++ subset), DriverKit in user space | vendor modules, HALs in user space (AIDL) | in-kernel |
| Security | DAC, capabilities, LSMs, seccomp, namespaces | ACLs, tokens, integrity levels, VBS/HVCI (hypervisor-protected kernel) | sandbox profiles, SIP, code signing, entitlements | per-app UID, SELinux (enforcing), seccomp, verified boot | jails, Capsicum, MAC framework |

**Windows NT** in more detail:

* **HAL:** hardware abstraction.
* **Kernel:** scheduling and interrupts, with **IRQLs** (a priority hierarchy for interrupts and DPCs).
* **Executive:** object manager (everything is an object with a handle and an ACL), memory manager, I/O manager (layered
  driver stacks, **IRPs**, asynchronous by design), and security reference monitor.
* **Environment subsystems:** Win32; originally OS/2 and POSIX; now WSL.
* **WSL2** runs a real Linux kernel in a lightweight Hyper-V VM (this repo's labs were developed in one).
* **Virtualization-based security:** the hypervisor protects the kernel's integrity from the kernel itself.

**XNU:** Mach provides tasks, threads, ports and VM; BSD provides POSIX processes, VFS, networking and the security
model; IOKit provides object-oriented drivers. Apple moved drivers out of the kernel (DriverKit), and in 2025 added
exclaves (isolated secure domains).

**Android:** the same Linux kernel, but a very different OS above it:

* **Binder** for all IPC between apps and system services.
* **Zygote** for fast app start.
* **lmkd and PSI** instead of the kernel OOM killer.
* **SELinux and seccomp** on every app.
* **GKI:** Google's generic kernel image with stable vendor module interfaces, so kernels can be updated separately from
  drivers.

## 3. The microkernel family

* **Mach** (CMU, 1985): ports, messages, external pagers. It was slow as a pure microkernel (IPC ~100 µs), which is why
  XNU merged BSD into the kernel.
* **L4** (Liedtke, 1993): IPC in ~100 cycles by minimising everything, ending the "microkernels are slow" argument. Its
  descendants run in billions of devices (OKL4 in modem chips; Apple's Secure Enclave runs an L4 variant).
* **seL4** (2009): the first general-purpose OS kernel with a **machine-checked proof** of functional correctness: the C
  implementation matches its formal specification, so no buffer overflows, null dereferences or memory leaks, and the
  kernel enforces isolation (integrity and confidentiality proofs followed), with binary verification and WCET analysis.
  ~10,000 lines of C, ~200,000 lines of proof. Used in defence (DARPA HACMS drones), automotive, and LionsOS / the seL4
  Device Driver Framework.
* **QNX** (1982): a commercial real-time microkernel; in hundreds of millions of cars (infotainment, digital cockpits).
* **Fuchsia / Zircon** (Google): a capability-based microkernel (handles to kernel objects, no global file system
  namespace), components with explicit capabilities; it ships on Nest Hub devices.
* **Redox** (Rust, microkernel) and **Hubris** (Oxide's Rust embedded OS) show Rust microkernels in practice.

## 4. The frontier

### Memory safety: Rust in kernels

**Rust in Linux** was merged in 6.1 (2022) and is no longer experimental as of 7.0 (2026). Drivers written in Rust
include the Apple AGX GPU driver (Asahi), Nova (NVIDIA GPUs), NVMe and null block drivers, Android's Binder, the QR-code
panic screen, and Tyr (Arm Mali). The goal is to eliminate the memory-safety bugs (~2/3 of kernel CVEs) in new code,
with safe abstractions over kernel APIs. Research kernels go further: **Theseus** (structure the OS around Rust's
ownership), **Asterinas** (a "framekernel": a Linux-compatible kernel with a minimal unsafe core), **RedLeaf**.

### Verification

Beyond seL4: CertiKOS (concurrent, verified), Hyperkernel and Serval (push-button verification with SMT solvers), FSCQ
and DFSCQ (verified crash-safe file systems, topic 25), **Verus** and **Atmosphere** (verified Rust systems code), and
AWS's use of formal methods (TLA+, Zelkova, and the verified Firecracker components). Proofs are becoming cheaper,
especially with automation.

### Kernel bypass, and the kernel's answer

For 10–400 Gb/s networks and million-IOPS NVMe, a system call and a copy per I/O cost too much.

* **Kernel bypass:** DPDK and SPDK poll devices directly from user space. Research systems **Arrakis** and **IX** (OSDI
  2014) split the control plane (kernel) from the data plane (application), using hardware virtualization (SR-IOV,
  IOMMU) for protection.
* **The kernel's answer:** **io_uring** (topic 27: shared rings, batched, asynchronous, zero-copy receive in 6.15+),
  **AF_XDP** and **XDP** (topic 31), `MSG_ZEROCOPY`, and busy polling. These offer most of the speed without giving up
  the kernel's protection and tooling.
* **Shenango, Caladan** (microsecond-scale core reallocation) and **Demikernel** (a library OS for µs-scale I/O)
  continue the line.

### Extensibility

**eBPF** (topic 33) turned Linux into a programmable platform: verified code in networking (XDP, Cilium), observability,
security (BPF-LSM), and now scheduling. **sched_ext** (6.12, topic 08) lets you write CPU schedulers as BPF programs and
load them at runtime: Meta and Google run custom schedulers; scx_lavd targets gaming latency. The open questions are
the verifier's expressiveness and safety. This is the old dream of extensible kernels (SPIN, VINO, Exokernel) realised
with a safety mechanism people trust.

### Memory: disaggregation and tiering

* **CXL** (Compute Express Link) attaches memory over PCIe-based links: memory expanders, pooled memory shared by hosts.
  To the OS it appears as CPU-less NUMA nodes with higher latency (~2× DRAM).
* **Tiered memory:** the kernel must place hot pages in DRAM and cold pages in CXL memory or compressed swap. NUMA
  balancing with memory tiering, DAMON (access monitoring), multi-gen LRU, and TPP (Meta) are the mechanisms.
* **Far memory** research (AIFM, Infiniswap, LegoOS's disaggregated OS) asks: what if memory isn't in the same box?
* Persistent memory (Intel Optane) was discontinued in 2022, but the work it prompted (DAX, crash-consistent data
  structures) carries over to CXL-attached persistent and shared memory.

### Heterogeneous hardware

GPUs, TPUs, NPUs, DPUs/IPUs (SmartNICs running their own OS), and FPGAs. The OS role is evolving: unified virtual memory
between CPU and GPU (HMM, topic 19), GPU scheduling and isolation (time-slicing, MIG partitions), accelerators as
first-class schedulable resources, and offloading the hypervisor and storage stack to DPUs (AWS Nitro). Increasingly the
"OS" of an AI cluster is a mix of the kernel, drivers, CUDA/ROCm runtimes, and the cluster scheduler.

### Confidential computing and the shrinking TCB

SEV-SNP, TDX and Arm CCA (topic 35) remove the hypervisor and host OS from the guest's trusted computing base. This
reverses decades of assumptions ("the OS can see everything") and raises new design problems: hardened guest
interfaces, attestation, and side channels.

### The datacenter as a computer

At warehouse scale, the cluster manager acts as the operating system: Borg, Omega and **Kubernetes** schedule
containers onto machines, handle failures, and allocate resources, much as a kernel schedules threads onto cores.
Serverless platforms (Lambda on Firecracker microVMs) shrink the unit of execution to a function. Research asks what a
true datacenter OS looks like: global scheduling with microsecond-level reaction, disaggregated resources, and
heavy-tailed latency (the "tail at scale").

### Machine learning and the OS

Two directions: **OS for ML** (GPU memory management, checkpointing, collective communication, inference serving with
paged KV caches, which apply virtual-memory paging to attention state as vLLM's PagedAttention does) and **ML for OS**
(learned index structures, learned scheduling and caching policies, LLM-assisted kernel development, configuration
tuning, and bug finding). Both are active, with the caution that OS policies need predictable worst cases.

## 5. Where to go next

| If you liked... | Go deeper with |
|---|---|
| The whole picture | read the Linux source with Elixir (elixir.bootlin.com); follow LWN.net weekly |
| Building an OS | MIT 6.1810 xv6 labs; Berkeley CS162 Pintos; Writing an OS in Rust (os.phil-opp.com); OSDev wiki |
| The kernel | Linux Kernel Programming (Billimoria), kernelnewbies.org, the LFX mentorship program, sending a first patch |
| Performance | Systems Performance (Gregg), perf and bpftrace on real systems |
| Distributed systems | MIT 6.5840 labs (Raft, sharded KV) |
| Research | SOSP, OSDI, EuroSys, USENIX ATC, ASPLOS proceedings; the Morning Paper archive |
| Verification | the seL4 tutorials, Verus, Software Foundations |

See [REFERENCES.md](../../REFERENCES.md) for the full list of books, courses, specifications and papers.

## 6. Check your understanding

1. Compare Linux, NT and XNU kernel structures. Where do drivers run in each?
2. Why did Mach's performance problems not doom microkernels? What did L4 change?
3. What does seL4's proof guarantee, and what doesn't it cover?
4. Why does Android use Binder instead of plain Unix IPC?
5. How do io_uring and XDP answer kernel bypass?
6. What new problems does CXL memory create for the kernel's memory manager?

## References

* Tanenbaum and Bos, *Modern Operating Systems*, 5th ed. (2022), case-study chapters; Yosifovich et al., *Windows
  Internals*, 7th ed.; Levin, *\*OS Internals* (macOS/iOS); McKusick, Neville-Neil and Watson, *The Design and
  Implementation of the FreeBSD Operating System*, 2nd ed.
* Liedtke, "On µ-Kernel Construction" (SOSP 1995); Klein et al., "seL4: Formal Verification of an OS Kernel" (SOSP 2009);
  Heiser and Elphinstone, "L4 Microkernels: The Lessons from 20 Years of Research and Deployment" (TOCS 2016).
* Engler et al., "Exokernel" (SOSP 1995); Peter et al., "Arrakis" and Belay et al., "IX" (OSDI 2014); Baumann et al.,
  "The Multikernel" (SOSP 2009); Boos et al., "Theseus" (OSDI 2020).
* Barroso, Hölzle and Ranganathan, *The Datacenter as a Computer*, 3rd ed. (2018); Verma et al., "Large-scale cluster
  management at Google with Borg" (EuroSys 2015); Dean and Barroso, "The Tail at Scale" (CACM 2013).
* Maruf et al., "TPP: Transparent Page Placement for CXL-Enabled Tiered Memory" (ASPLOS 2023); Kwon et al., "Efficient
  Memory Management for Large Language Model Serving with PagedAttention" (SOSP 2023).
* docs.kernel.org "Rust" section; rust-for-linux.com; sched-ext.com; the seL4 whitepaper (sel4.systems).
