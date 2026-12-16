# 03 · System calls and the kernel boundary

> A system call is how a program asks the kernel to do something it isn't allowed to do itself: open a file, create
> a process, map memory, send a packet. This topic follows one call from `printf` down to the CPU instruction and
> back: the libc wrapper, the calling convention, the system call table, error returns, the **vDSO** that avoids the
> kernel altogether, how to watch calls with `strace`, and why crossing the boundary is expensive enough to shape API
> design (batching, `io_uring`, `sendfile`).
> Practical: write the same message four ways (printf, `write`, `syscall()`, a raw `syscall` instruction), check the
> raw ABI's error convention, find the vDSO, and measure what a system call costs.

---

## 1. Why system calls exist

User programs run without privileges (topic 02), so anything that touches shared hardware or other processes has to
go through the kernel, which **checks** the request (permissions, arguments, limits) and **performs** it. System calls
are the kernel's API. Linux has around 450 of them on x86-64, but most programs use a few dozen.

```mermaid
sequenceDiagram
  participant P as Program
  participant L as libc
  participant CPU
  participant K as Kernel
  P->>L: printf("hi\n")
  L->>L: format into the stdout buffer
  L->>CPU: write(1, buf, 3): rax=1, rdi=1, rsi=buf, rdx=3, syscall
  CPU->>K: enter at entry_SYSCALL_64 (ring 0)
  K->>K: sys_call_table[1] → ksys_write → vfs_write → tty driver
  K->>CPU: rax = 3 (bytes written) or -errno
  CPU->>L: sysret
  L->>P: return value; on error set errno, return -1
```

## 2. The calling convention

On **x86-64 Linux**:

| Item | Register |
|---|---|
| System call number | `rax` (e.g. 0 = `read`, 1 = `write`, 39 = `getpid`, 60 = `exit`) |
| Arguments 1–6 | `rdi`, `rsi`, `rdx`, `r10`, `r8`, `r9` (note `r10`, not `rcx`) |
| Instruction | `syscall` (it saves the return address in `rcx` and flags in `r11`) |
| Return value | `rax`: a result ≥ 0, or **−errno** (−4095 … −1) on failure |

AArch64 uses `x8` for the number, `x0`–`x5` for arguments and `svc #0`. RISC-V uses `a7`, `a0`–`a5` and `ecall`. System
call numbers **differ by architecture**: `write` is 1 on x86-64 and 64 on AArch64. Always use `SYS_write` from
`<sys/syscall.h>`.

**The error convention:** the kernel returns `-EBADF`. glibc's wrapper turns it into a return of `-1` and sets the
thread-local `errno` to `EBADF`. Code calling the raw instruction (or the kernel's own internal APIs) sees the negative
value directly. The practical checks both.

## 3. Four ways to make the same call

| Way | Example | When |
|---|---|---|
| Library function | `printf`, `fopen`, `malloc` | Almost always: buffering, portability |
| libc wrapper | `write(fd, buf, n)` | Unbuffered I/O, most system calls |
| Generic entry | `syscall(SYS_gettid)` | Calls without a wrapper (new calls before glibc adds them) |
| Raw instruction | inline `syscall` | Writing a libc, a sandbox, a static tiny binary; learning |

`printf` doesn't call `write` every time: stdout is **line-buffered** to a terminal and **fully buffered** to a pipe or
file. That's why `printf` output may appear after a later `write`, or be lost if the program crashes before the
buffer is flushed.

## 4. Inside the kernel

1. `entry_SYSCALL_64` (arch/x86/entry) switches to the kernel stack, saves registers into `struct pt_regs`, and applies
   speculation mitigations.
2. `do_syscall_64` looks up `sys_call_table[nr]`. Handlers are defined with `SYSCALL_DEFINEn(name, ...)` macros
   (e.g. `SYSCALL_DEFINE3(write, unsigned int, fd, const char __user *, buf, size_t, count)` in `fs/read_write.c`).
3. The handler **validates** user pointers and copies data with `copy_from_user`/`copy_to_user`, which handle faults
   safely. The kernel never trusts a user pointer.
4. On the way out, the kernel checks for **pending work**: signals to deliver (topic 06), and whether to reschedule
   (topic 08). Then `sysret` returns.

**Blocking:** a call like `read` on an empty pipe puts the thread to sleep in the kernel. Another thread runs, and the
sleeper wakes when data arrives. If a signal arrives while it's sleeping, the call may return `EINTR`, or be
transparently restarted (`SA_RESTART`).

## 5. The vDSO: system calls without the kernel

Some calls are so frequent and so simple that crossing into the kernel would dominate their cost. Linux maps a small
shared library, the **vDSO** (virtual dynamic shared object), into every process. It contains user-space versions of
`clock_gettime`, `gettimeofday`, `time` and `getcpu`, which read data the kernel keeps updated in a shared page.

```bash
grep vdso /proc/self/maps          # the [vdso] mapping
LD_SHOW_AUXV=1 /bin/true | grep SYSINFO_EHDR
```

From the practical's `syscost` on one machine:

```text
function call                                 1.4 ns
getppid() system call                       149.6 ns
clock_gettime() via vDSO                     20.8 ns
clock_gettime() as a real system call       220.5 ns
```

A system call costs ~100× a function call here (on a VM with speculative-execution mitigations). Without mitigations
on bare metal, it's closer to 50–100 ns. Either way, the boundary is expensive.

## 6. Designing around the cost

| Technique | Idea | Examples |
|---|---|---|
| **Buffering** | Fewer, larger calls | stdio buffers; `BufferedWriter` in every language |
| **Vectored I/O** | One call, many buffers | `readv`, `writev`, `sendmmsg` |
| **Zero-copy** | Move data inside the kernel | `sendfile`, `splice`, `copy_file_range` |
| **Shared rings** | Submit and complete without a call per operation | `io_uring` (topic 27) |
| **vDSO** | Avoid the kernel for read-only data | `clock_gettime` |
| **Kernel bypass** | Drive the device from user space | DPDK, SPDK, RDMA |

## 7. Watching system calls

```bash
strace ls                         # every call, with arguments and results
strace -c ls                      # a summary: counts, errors, time per call
strace -f -e trace=process bash -c 'ls | wc -l'   # fork/exec/wait across children
strace -e trace=openat,read -p <pid>              # attach to a running process
ltrace -S ls                      # library calls and system calls together
perf trace -s ls                  # lower overhead, uses tracepoints (topic 33)
```

`strace` uses `ptrace` (topic 33), so it slows the traced program significantly. Don't use it on a busy production
process without knowing the cost; `perf trace` and eBPF tools are much lighter.

## 8. Pitfalls

* **Ignoring return values.** `write` can write fewer bytes than asked (a short write), and any call can fail.
* **Using errno without checking the return value first.** errno is only meaningful after a failure.
* **Forgetting `EINTR`** on blocking calls in programs that handle signals.
* **Assuming one `printf` = one `write`.** Buffering changes the order and the count, especially with `fork` (buffered
  output can be duplicated in the child).
* **Hard-coding system call numbers.** They differ per architecture.
* **Thousands of tiny calls** (1-byte reads) when one large call would do.

## 9. Check your understanding

1. Which registers carry the number, the arguments and the result of an x86-64 Linux system call?
2. What does the raw kernel return on failure, and how does libc change it?
3. Why can `clock_gettime` run without entering the kernel, and how does a process find the vDSO?
4. Why may `printf` output appear after a later `write` call?
5. What happens in the kernel when a system call blocks, and when a signal interrupts it?
6. Name three techniques that reduce the number of system calls.

## 10. Practical

`practical/` (`make test`):

| File | Shows |
|---|---|
| `rawsys.h` | a system call in inline assembly for x86-64 and AArch64, with no libc |
| `fourways.c` | the same `write` via printf, the wrapper, `syscall()` and the raw instruction |
| `syscost.c` | the cost of a function call, a system call, the vDSO, and a forced `clock_gettime` system call |
| `test_syscalls.c` | the three paths agree on `getpid`; raw `-EBADF` vs libc's `-1`/`errno`; the vDSO is an ELF image in memory |
| `test.sh` | with `strace` installed: exactly four `write(1, …)` calls |

```bash
make -C topics/03-system-calls/practical test
strace -e trace=write topics/03-system-calls/practical/bin/fourways
topics/03-system-calls/practical/bin/syscost
```

## References

* `man 2 syscall`, `man 2 syscalls`, `man 7 vdso`, `man 2 intro`, `man 1 strace` (man7.org).
* Michael Kerrisk, *The Linux Programming Interface*, ch. 3 "System Programming Concepts".
* OSTEP ch. 6 "Limited Direct Execution".
* LWN: "Anatomy of a system call" (parts 1 and 2, David Drysdale, 2014); "On vsyscalls and the vDSO" (2011).
* The x86-64 System V psABI (Linux kernel calling convention appendix).
* Linux source: `arch/x86/entry/entry_64.S`, `arch/x86/entry/syscalls/syscall_64.tbl`, `include/linux/syscalls.h`.
