# 33 · Tracing and eBPF

> To understand a running system, you need to see inside it without stopping it: which system calls a process makes,
> where the kernel spends time, why a request was slow. This topic covers Linux's tracing toolbox, from **ptrace**
> (strace, gdb) to the kernel's own instrumentation (**tracepoints**, **kprobes**/**uprobes**, **ftrace**, **perf**), and
> **eBPF**, which lets you load small verified programs into the kernel to filter, aggregate and act on events safely
> and cheaply: bpftrace, BCC tools, libbpf and CO-RE, and eBPF's growing roles beyond tracing (networking with XDP,
> security with LSM hooks, and scheduling with sched_ext).
> Practical: `ministrace`, a working strace in ~100 lines of ptrace, which decodes paths from the tracee's memory and
> can **deny** a system call; plus bpftrace one-liners, tested in CI.

---

## 1. The toolbox

| Mechanism | How | Overhead | Typical tools |
|---|---|---|---|
| **ptrace** | The tracer stops the tracee at events (syscalls, signals) and reads/writes its registers and memory | High: two context switches per event | `strace`, `ltrace`, `gdb` |
| **Tracepoints** | Static instrumentation points compiled into the kernel (`sched:sched_switch`, `syscalls:sys_enter_openat`, `block:block_rq_issue`) | Near zero when off | perf, ftrace, bpftrace |
| **kprobes / kretprobes** | Dynamically patch any kernel instruction to call a handler | Low; but unstable (kernel internals change) | bpftrace, perf probe |
| **uprobes / USDT** | The same for user-space functions, or static probes in applications | Low (a trap per hit) | bpftrace on libc, Python, JVM probes |
| **ftrace** | The kernel's built-in function tracer (`/sys/kernel/tracing`) | Low to moderate | `trace-cmd`, `perf ftrace` |
| **perf_events** | Hardware counters (cycles, cache misses), software events, sampling | Low (sampling) | `perf stat`, `perf record` (topic 34) |
| **eBPF** | Verified programs attached to any of the above, with maps for aggregation | Low: aggregation happens in the kernel | bpftrace, BCC, libbpf tools, Cilium, Falco |

## 2. ptrace

```mermaid
sequenceDiagram
  participant T as tracer (ministrace)
  participant C as tracee
  participant K as kernel
  T->>K: fork; child: PTRACE_TRACEME, raise(SIGSTOP), execvp(cmd)
  loop every system call
    T->>K: PTRACE_SYSCALL (resume until the next syscall stop)
    C->>K: syscall entry → tracee stops
    K-->>T: waitpid: stopped (SIGTRAP|0x80)
    T->>K: PTRACE_GETREGS: orig_rax = number, rdi/rsi/rdx = args
    T->>K: PTRACE_PEEKDATA: read strings from the tracee's memory
    T->>K: PTRACE_SYSCALL
    C->>K: syscall exit → stops again
    T->>K: PTRACE_GETREGS: rax = result or -errno
  end
```

The practical's `ministrace` follows exactly this loop. It shows that even `/bin/true` makes ~30 system calls (the
dynamic loader mapping libc, topic 32), decodes `openat`'s path by reading the tracee's memory word by word, and, by
setting the number to -1 at entry, makes the kernel **skip** `mkdir`, which then fails with `ENOSYS` ("Function not
implemented"). Sandboxes like gVisor's ptrace mode and early seccomp-like tools worked this way; today, **seccomp-bpf**
(topic 37) does filtering in the kernel without a tracer.

**Cost:** each system call means four context switches (stop and resume at entry and exit), so strace can slow a
syscall-heavy program by 10–100×. **Restrictions:** Yama's `kernel.yama.ptrace_scope` limits who may attach (by default
only to your own children), and containers often forbid ptrace.

## 3. Kernel instrumentation

```bash
sudo ls /sys/kernel/tracing/events/                       # tracepoint categories
sudo perf list 'sched:*'                                  # tracepoints and hardware events
sudo perf trace -s ls                                     # strace-like, via tracepoints: far lower overhead
sudo perf stat -e 'syscalls:sys_enter_*' -a sleep 1       # count events system-wide
sudo trace-cmd record -e sched_switch sleep 1 && trace-cmd report | head
```

**ftrace** can trace every kernel function call (`function` and `function_graph` tracers), filtered by name, with
timings: invaluable for understanding a code path in the kernel.

## 4. eBPF

**eBPF** is a small, safe virtual machine inside the kernel:

```mermaid
flowchart LR
  SRC["bpftrace script / C (libbpf)"] --> CC[clang/LLVM → BPF bytecode]
  CC --> V["verifier: termination, bounds, valid memory access, types (BTF)"]
  V --> JIT[JIT → native code]
  JIT --> HOOK["attach: tracepoint, kprobe, uprobe, XDP, tc, LSM, cgroup, sched_ext..."]
  HOOK <--> MAPS[("maps: hash, array, per-CPU, ring buffer, LRU")]
  MAPS <--> USER[user space reads results]
```

* The **verifier** proves the program is safe before loading it: no unbounded loops, every memory access checked, only
  allowed helper functions. That's what makes it safe to run user-supplied code in the kernel.
* **Maps** store state and pass data: counts and histograms are aggregated **in the kernel**, so only summaries cross to
  user space (that's why eBPF tools are cheap compared with copying every event out).
* **BTF and CO-RE** ("compile once, run everywhere"): type information embedded in the kernel lets one compiled program
  adapt to different kernel versions' struct layouts, which made portable eBPF tools practical (libbpf-tools).
* **Uses beyond tracing:** XDP and tc for networking (topic 31; Cilium's Kubernetes networking), LSM hooks for security
  policy (Tetragon, Falco), cgroup hooks, **sched_ext** schedulers (topic 08), HID drivers, and more.

### bpftrace

A high-level language for one-liners and short scripts (`practical/bpftrace/`):

```bash
sudo bpftrace -e 'tracepoint:raw_syscalls:sys_enter { @[comm] = count(); }'            # syscalls by process
sudo bpftrace -e 'tracepoint:syscalls:sys_enter_openat { printf("%s %s\n", comm, str(args.filename)); }'
sudo bpftrace -e 'kprobe:vfs_read { @bytes = hist(arg2); }'                              # read sizes histogram
sudo bpftrace -e 'profile:hz:99 { @[kstack] = count(); }'                                # sample kernel stacks
sudo bpftrace practical/bpftrace/runqlat.bt                                               # scheduler run-queue latency
```

**BCC and libbpf-tools** ship ready-made tools: `execsnoop`, `opensnoop`, `biolatency`, `tcpconnect`, `tcpretrans`,
`runqlat`, `offcputime`, `profile`. The CI runs a bpftrace program on `sys_enter_openat`, and checks it saw `cat` open
`/etc/hostname`.

## 5. Choosing a tool

| Question | Tool |
|---|---|
| What is this process doing right now? | `strace -p`, `perf trace -p`, `cat /proc/<pid>/stack` |
| Which files does it open? | `opensnoop`, `strace -e trace=openat` |
| Why is it slow, CPU-wise? | `perf record -g` + flame graph (topic 34) |
| Where does it wait (off-CPU)? | `offcputime` (eBPF), `perf sched` |
| Disk latency? | `biolatency`, `iostat -x` |
| Which processes start and exit? | `execsnoop`, `exitsnoop` |
| Production, low overhead, always on? | eBPF-based tools, continuous profilers (Parca, Pyroscope) |

## 6. Pitfalls

* **strace on a busy production process**: it can slow it dramatically. Prefer `perf trace` or eBPF.
* **kprobes on internal functions** that get renamed, inlined or removed between kernel versions; prefer tracepoints.
* **High-frequency probes that print every event** (a `printf` per syscall): aggregate in maps instead.
* **Missing kernel symbols or BTF** in minimal or old kernels, so eBPF tools fail to load.
* **Forgetting that eBPF programs need privileges** (`CAP_BPF`, `CAP_PERFMON`), and that unprivileged eBPF is disabled by
  default for security reasons.

## 7. Check your understanding

1. Walk through how strace intercepts a system call with ptrace. Why is it slow?
2. How can a ptrace-based tracer deny a system call?
3. Compare tracepoints, kprobes and uprobes.
4. What does the eBPF verifier check, and why is that essential?
5. Why are eBPF tools cheaper than strace for counting events?
6. What are BTF and CO-RE for?

## 8. Practical

`practical/` (`make test`):

| File | Shows |
|---|---|
| `tracer.h`, `ministrace.c` | a ptrace syscall tracer: `PTRACE_TRACEME`, `PTRACE_SYSCALL` stops, `PTRACE_GETREGS` (x86-64), `PTRACE_PEEKDATA` string decoding, and syscall denial by rewriting `orig_rax` |
| `test_trace.c` | `/bin/true` starts with `execve`; `write(1, "hello\n", 6) = 6` from a shell's echo; `openat("/etc/hostname")` decoded; a denied `mkdir` fails with `ENOSYS` and creates nothing |
| `bpftrace/*.bt` | syscall counts, an opensnoop, run-queue latency and block I/O latency histograms |
| `test.sh` | with bpftrace and root: an eBPF program on `sys_enter_openat` sees `cat` open a file (skips otherwise) |

```bash
make -C topics/33-tracing-and-ebpf/practical test
topics/33-tracing-and-ebpf/practical/bin/ministrace ls /tmp
topics/33-tracing-and-ebpf/practical/bin/ministrace -d mkdir mkdir /tmp/nope     # mkdir: Function not implemented
```

## References

* Brendan Gregg, *BPF Performance Tools* (2019) and *Systems Performance*, 2nd ed. (2020); brendangregg.com.
* Liz Rice, *Learning eBPF* (O'Reilly, 2023; free from Isovalent); ebpf.io.
* docs.kernel.org: "BPF Documentation", "ftrace - Function Tracer", "Kprobes", "Uprobe-tracer"; the bpftrace reference
  guide (github.com/bpftrace/bpftrace).
* Andrii Nakryiko, "BPF CO-RE reference guide" and "BCC to libbpf conversion guide" (nakryiko.com).
* `man 2 ptrace`, `man 1 strace`, `man 1 perf-trace`.
* Eli Bendersky, "How debuggers work" (a series on ptrace).
