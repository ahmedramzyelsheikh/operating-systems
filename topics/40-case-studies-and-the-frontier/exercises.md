# 40 · Exercises — Case studies and the frontier

---

## 🟢 Basic

### B1. Same concept, different systems

How does each system create a new process to run another program? (a) Linux; (b) Windows; (c) Android apps.

<details>
<summary>Solution</summary>

(a) **Linux:** `fork` (or `clone`/`vfork`/`posix_spawn`) then `execve` (topic 05).

(b) **Windows:** `CreateProcess` creates the process, its address space, the initial thread, and loads the image in one
call. There's no fork (it's hard to do with Windows' design; WSL1 emulated it, and Cygwin had to emulate it expensively).

(c) **Android:** the activity manager asks **Zygote**, a process that has already loaded the runtime (ART) and common
classes, to `fork()`. The child specialises (sets UID, SELinux context, seccomp) and runs the app, sharing the
pre-loaded pages copy-on-write (topic 19). That's faster start-up and lower memory than starting a fresh runtime per
app.
</details>

### B2. Where does it live?

In each system, where does the file system driver run? (a) Linux ext4; (b) a FUSE file system on Linux; (c) a file
system on seL4-based systems; (d) a DriverKit driver on macOS.

<details>
<summary>Solution</summary>

(a) In the kernel. (b) In a user-space process: the kernel's FUSE module forwards VFS requests over `/dev/fuse`
(microkernel-style, inside a monolithic kernel). (c) In a user-space server component; the kernel only provides IPC,
threads and address spaces. (d) In user space (a dext process), with the kernel forwarding hardware events. Moving
drivers out of the kernel limits the damage a driver bug can do.
</details>

### B3. Match the idea to the system

Match: (1) capabilities as the only way to name kernel objects; (2) a formal proof of functional correctness; (3)
schedulers loaded as BPF programs; (4) asynchronous I/O through shared rings; (5) a VM per serverless function.
Systems: io_uring, Zircon, Firecracker, sched_ext, seL4.

<details>
<summary>Solution</summary>

(1) Zircon (also seL4). (2) seL4. (3) sched_ext. (4) io_uring. (5) Firecracker.
</details>

---

## 🟡 Medium

### M1. Why Binder?

Android could have used Unix domain sockets for all app ↔ system service communication. What does Binder provide that
sockets don't (easily)?

<details>
<summary>Solution</summary>

**Object references:** Binder passes **object references** (handles to remote objects) that the kernel translates
between processes. They work as unforgeable **capabilities**: you can call a service only if someone gave you a
reference. Sockets need names in the file system and their own access checks.

**Identity:** reliable **caller identity** (the kernel stamps the caller's UID and PID on each transaction), so services
can check permissions.

**Reference counting and death notifications:** a service learns when a client dies, so it can release resources.

**Synchronous RPC with thread pool management:** the kernel picks a server thread and transfers the caller's priority
(priority inheritance across processes).

**Efficiency:** a single copy, from the sender into a buffer mapped into the receiver.

Sockets are byte streams; you'd rebuild all of this in user space.
</details>

### M2. What does the proof prove?

seL4 is "proved correct". List three kinds of bug or attack the proof rules out, and three it doesn't.

<details>
<summary>Solution</summary>

**Ruled out** (for the verified configuration and platforms):

- Memory-safety bugs in the kernel (buffer overflows, null dereferences, use-after-free).
- Behaviour that deviates from the specification (wrong system call results, broken capability checks).
- Violations of integrity and confidentiality between properly configured partitions, including (on some platforms)
  timing channels through kernel state.

**Not covered:**

- **Assumptions:** bugs in the hardware, in the unverified boot code or assembly, in the compiler (partly addressed by
  binary-level verification), and in the specification itself (it might specify the wrong thing).
- **Everything outside the kernel:** user-level servers and drivers, which need their own assurance, plus the system's
  configuration (a correct kernel enforcing a bad capability distribution).
- **Hardware side channels** like Spectre (some time-protection research addresses them), and physical attacks.
</details>

### M3. io_uring vs DPDK

A service needs 10 million packets per second per core. Compare DPDK (kernel bypass) and io_uring/AF_XDP for
performance, isolation, tooling and operational cost.

<details>
<summary>Solution</summary>

**DPDK:**

- **Performance:** the highest raw packet rate. User-space poll-mode drivers own the NIC (via VFIO), batch packets, and
  make no system calls or interrupts.
- **Isolation and tooling:** the NIC (or a virtual function) is invisible to the kernel. There's no kernel TCP/IP stack,
  firewall, `tcpdump` or `ss`; you bring your own stack (or use none), and cores spin at 100% even when idle.
- **Operational cost:** high. Huge pages, dedicated cores, NIC-specific drivers, and debugging without the usual tools.

**AF_XDP + XDP:**

- **Performance:** XDP programs process packets in the driver before the stack (drop, redirect, rewrite); AF_XDP sockets
  deliver raw frames to user space through shared rings with zero copy. Throughput is close to DPDK.
- **Isolation and tooling:** the NIC stays a normal kernel interface, so other traffic still uses the kernel stack, and
  BPF tooling works.
- **io_uring** covers sockets and storage with batching and zero-copy receive, keeping full TCP semantics.

**Choice:**

- Pure packet processing (load balancers, firewalls): XDP first, then DPDK if needed.
- TCP services: io_uring.
- Specialised appliances that need every cycle: DPDK.
</details>

---

## 🔴 Advanced

### A1. Design a Rust driver abstraction

The Linux Rust bindings must let a driver register a character device without `unsafe` in the driver. Sketch how the
abstraction ensures (a) the device is unregistered before its data is freed, (b) callbacks can't race with removal,
and (c) user pointers are never dereferenced directly.

<details>
<summary>Solution</summary>

**(a) Lifetime tied to ownership (RAII):**

- `Registration<T>` owns the C `struct miscdevice` / cdev.
- Its `Drop` implementation unregisters the device. Rust's drop order means the registration is dropped (unregistered)
  before the driver data it borrows or owns.
- The data is pinned (`Pin<Box<...>>`), because the C side holds pointers to it.

**(b) No races with removal:**

- File operations receive a reference whose lifetime the abstraction guarantees: an `Arc<T>` held by each open file
  keeps the data alive while files are open.
- Unregistration waits for in-flight callbacks (devres and revocable resources: `Revocable<T>` returns `None` after
  removal, so later accesses fail cleanly instead of using freed memory).
- Locks are typed (`Mutex<T>` wraps the data it protects, so it can't be accessed without locking).

**(c) User pointers:**

- User addresses arrive as a `UserSlice` (address + length), not a pointer.
- The only operations are `reader().read_slice(&mut buf)` and `writer().write_slice(&data)`, which call
  `copy_from_user`/`copy_to_user` and return `Result`.

All the `unsafe` lives in the abstraction layer, reviewed once. Drivers written against it inherit these guarantees from
the type system, so the bug classes behind most kernel CVEs can't be written in driver code.
</details>

### A2. Your OS of 2035

Using what you've learned across the 40 topics, design an operating system for a 2035 server with 256 cores, 4 TB of
CXL-tiered memory, 8 accelerators and 800 Gb/s networking, running mutually distrusting tenants. Give the key
decisions, and justify each with a concept from the course.

<details>
<summary>Solution</summary>

One defensible design:

1. **Structure:** a small, verified, capability-based core (seL4-style: topics 01 and 40) for isolation and confidential
   tenants, hosting Linux-compatible personalities in VMs or library OSes for compatibility (topic 35). Drivers run in
   user space in Rust (topics 29–30, 40), with IOMMU-enforced DMA isolation.
2. **Isolation between tenants:** confidential VMs (SEV-SNP/TDX successors) per tenant (topics 35, 37). Core scheduling
   and cache/memory-bandwidth partitioning (Intel RDT, Arm MPAM) against side channels.
3. **Scheduling:** per-core run queues with a pluggable policy layer (sched_ext-style, topic 08). Dedicated cores for
   latency-critical work, with microsecond reallocation (Caladan-style) for the rest; SCHED_DEADLINE-like reservations
   for SLOs (topic 38).
4. **Memory:** tiered placement driven by hardware access telemetry (DAMON-like, topic 20): hot pages in local DRAM,
   warm pages in CXL, cold pages compressed. Huge pages by default to keep the 2D page walks of virtualization cheap
   (topics 16, 35).
5. **I/O:** asynchronous, completion-based rings everywhere (io_uring generalised, topic 27), zero-copy into tenant
   memory, with the protection enforced by the IOMMU and hardware queues per tenant (Arrakis-style control/data plane
   separation, topic 40).
6. **Accelerators:** schedulable, preemptible resources with shared virtual memory (topic 19), partitioned per tenant
   (MIG-style), and accounted in the same cgroup-like resource model (topic 36).
7. **Storage:** log-structured, crash-consistent by design (topics 24–26), on disaggregated, erasure-coded storage
   (topic 39).
8. **Observability:** eBPF-style verified probes, always on, with in-kernel aggregation (topics 33–34).
9. **Safety:** Rust or verified code in every privileged component, and a minimal TCB (topic 37).

A good answer is judged less on the exact choices than on tracing each one to the course's principles: isolation,
the cost of crossing boundaries, locality, the trade-offs between policy and mechanism, and designing for failure.
</details>
