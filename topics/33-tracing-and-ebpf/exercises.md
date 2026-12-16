# 33 · Exercises — Tracing and eBPF

---

## 🟢 Basic

### B1. Pick the tool

Which tool would you use? (a) See every file a misbehaving program opens at start-up, on your laptop; (b) count system calls
per process on a busy production server for 10 seconds; (c) find out why a process is stuck right now; (d) measure the
disk latency distribution.

<details>
<summary>Solution</summary>

(a) `strace -f -e trace=openat ./prog` (overhead doesn't matter on a laptop). (b) An eBPF tool: `bpftrace -e
'tracepoint:raw_syscalls:sys_enter { @[comm] = count(); }'` (or `syscount`), aggregating in the kernel. (c)
`cat /proc/<pid>/stack` (kernel stack, as root), `strace -p <pid>` to see the blocking call, or gdb for the user stack.
(d) `biolatency` (BCC/libbpf-tools) or the practical's `biolatency.bt`.
</details>

### B2. Read strace output

```text
openat(AT_FDCWD, "/etc/app.conf", O_RDONLY) = -1 ENOENT (No such file or directory)
openat(AT_FDCWD, "/usr/etc/app.conf", O_RDONLY) = 3
read(3, "port=8080\n", 4096)            = 10
```

What does the program do?

<details>
<summary>Solution</summary>

It looks for its configuration in `/etc/app.conf` first (not found), then falls back to `/usr/etc/app.conf`, which exists
(descriptor 3), and reads a 10-byte file containing `port=8080`. strace answers "which config file is it actually using?"
instantly.
</details>

### B3. Why so slow?

A program that makes 2 million small `read` calls per second runs 30× slower under strace. Explain.

<details>
<summary>Solution</summary>

With ptrace, every system call stops the tracee twice (entry and exit). Each stop means waking the tracer, two context
switches, register reads with more system calls by the tracer, and resuming. That turns a ~100 ns system call into tens
of microseconds. `strace -c` (counting only) helps a little; `perf trace` or eBPF avoid stopping the process at all.
</details>

---

## 🟡 Medium

### M1. Extend ministrace

Add two features to `ministrace`: (a) follow child processes (`fork`, `clone`); (b) print the time each system call took.
Which ptrace options and calls do you need?

<details>
<summary>Solution</summary>

- **(a)** Set `PTRACE_O_TRACEFORK | PTRACE_O_TRACEVFORK | PTRACE_O_TRACECLONE` (and `PTRACE_O_TRACEEXEC`). New children
  then start traced and stopped. Use `waitpid(-1, &status, __WALL)` to get events from any tracee, keep per-pid state (the
  in-syscall flag, the pending event), handle the `PTRACE_EVENT_FORK` stops (`PTRACE_GETEVENTMSG` gives the new pid), and
  resume each tracee individually.
- **(b)** Record `clock_gettime(CLOCK_MONOTONIC)` at the entry stop, and subtract at the exit stop (that's `strace -T`). The
  value includes the tracing overhead, so it's only meaningful for slow calls (blocking I/O, waits).
</details>

### M2. Tracepoint or kprobe?

You want to measure how long processes wait on the run queue before they get a CPU. Would you use tracepoints or kprobes,
and which events?

<details>
<summary>Solution</summary>

**Tracepoints**: `sched:sched_wakeup` and `sched:sched_wakeup_new` (the task becomes runnable: record a timestamp keyed by
pid) and `sched:sched_switch` (when `next_pid` gets the CPU: compute the delta and add it to a histogram). That's the
practical's `runqlat.bt`. Tracepoints are a stable interface, so the script keeps working across kernel versions; kprobes
on internal scheduler functions (like `ttwu_do_wakeup`) can break when functions are renamed or inlined.
</details>

### M3. The verifier says no

A bpftrace/libbpf program that reads a packet header gets rejected with "invalid access to packet, off=14 size=20". What does
the verifier want, and why?

<details>
<summary>Solution</summary>

Before reading the IP header (20 bytes at offset 14), the program must **prove** the packet is long enough:
`if (data + 14 + 20 > data_end) return XDP_PASS;`. The verifier tracks the range of each pointer, and rejects any access it
can't prove is within the packet, because an out-of-bounds read in the kernel could leak memory or crash the system. The
same applies to map lookups (check for NULL) and loops (bounded). It's the cost of being allowed to run in the kernel.
</details>

---

## 🔴 Advanced

### A1. Write a libbpf tool

Outline a libbpf/CO-RE tool `slowopen` that reports `openat` calls taking more than 10 ms, with the process name, the path
and the duration. Describe the BPF side, the maps, and the user-space side.

<details>
<summary>Solution</summary>

**BPF side** (C, compiled with clang, using `vmlinux.h` for CO-RE types):

- `tracepoint/syscalls/sys_enter_openat`: store `{start_ns, filename pointer}` in a **hash map** keyed by thread id
  (`bpf_get_current_pid_tgid()`).
- `tracepoint/syscalls/sys_exit_openat`: look up the entry; if `now − start > 10 ms`, reserve a record in a **ring buffer**
  map (`bpf_ringbuf_reserve`), fill in `comm` (`bpf_get_current_comm`), the path (`bpf_probe_read_user_str` from the saved
  pointer), the duration and the return value, then `bpf_ringbuf_submit`. Delete the hash entry either way.

**User space** (libbpf with a generated **skeleton**): open, load (the verifier runs here) and attach the programs, then poll
the ring buffer with `ring_buffer__poll`, printing each event. Handle Ctrl-C to detach cleanly.

**CO-RE** lets the compiled tool run on different kernel versions, because field offsets are relocated at load time using
the kernel's BTF. This is how the libbpf-tools versions of BCC tools are built.
</details>

### A2. Observability vs security

eBPF is used both to observe systems and to enforce security (Falco, Tetragon, LSM programs). Discuss the risks of eBPF
itself, and how Linux limits them.

<details>
<summary>Solution</summary>

**Risks:**

- **Verifier bugs** have allowed unprivileged users to get kernel read/write access (several CVEs), and eBPF has been used in
  Spectre-style attacks.
- **Malicious eBPF loaded by an attacker with privileges** can hide processes, intercept data, or act as a rootkit
  (eBPF-based rootkits exist).
- **Excessive overhead** from careless programs on hot paths.

**Limits:**

- **Unprivileged eBPF is disabled by default** (`kernel.unprivileged_bpf_disabled`); loading needs `CAP_BPF` (plus
  `CAP_PERFMON` or `CAP_NET_ADMIN` depending on the program type).
- **The verifier**, constant blinding and JIT hardening, and Spectre mitigations in the verifier.
- **BPF token** (Linux 6.9) delegates restricted eBPF rights to containers without granting full capabilities.
- **Signed BPF programs** (recent kernels, with stricter checks in 7.3) and LSM hooks on BPF operations.
- **Auditing:** `bpftool prog list` shows every loaded program.

eBPF is a powerful kernel extension mechanism: grant it like kernel-module access.
</details>
