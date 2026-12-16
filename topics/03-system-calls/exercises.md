# 03 · Exercises — System calls and the kernel boundary

---

## 🟢 Basic

### B1. Count them

How many system calls does each make (ignoring start-up): (a) `printf("a"); printf("b"); printf("c\n");` to a
terminal; (b) the same with stdout redirected to a file; (c) `for (i = 0; i < 1000; i++) write(1, "x", 1);`;
(d) `fwrite` of 1 MB to a file?

<details>
<summary>Solution</summary>

(a) **1** `write`: stdout to a terminal is line-buffered, so the newline flushes "abc\n" once. (b) **1**, at exit: fully
buffered to a file (unless the buffer fills). (c) **1,000**: each `write` is a system call. (d) About **1 MB / buffer
size** writes. glibc uses a buffer of the file's `st_blksize` (typically 4 KiB), but large `fwrite`s are often passed
straight through as one big `write`, so it can be just one or a few calls. Check with `strace -c`.
</details>

### B2. Decode the error

A raw system call returns `-2`. A libc wrapper returns `-1`. What do these mean, and how do you get the text message?

<details>
<summary>Solution</summary>

`-2` from the raw kernel is `-ENOENT` (no such file or directory). The libc wrapper returns `-1` and sets `errno = 2`
(`ENOENT`). Use `strerror(errno)` or `perror("open")` for the message. Check `errno` only after a call has failed, and
save it before calling anything else that could change it.
</details>

### B3. Read strace

```text
openat(AT_FDCWD, "/etc/hostname", O_RDONLY) = 3
read(3, "box\n", 131072)                  = 4
read(3, "", 131072)                       = 0
close(3)                                  = 0
```

What program behaviour does this show?

<details>
<summary>Solution</summary>

The program opened `/etc/hostname` and got file descriptor 3 (0–2 are stdin, stdout and stderr). It read with a
128 KiB buffer and got 4 bytes ("box\n"). The second `read` returned 0, which means end of file. Then it closed the
descriptor. That's exactly what `cat /etc/hostname` does before writing the 4 bytes to stdout.
</details>

---

## 🟡 Medium

### M1. The fork buffer bug

```c
printf("hello ");
fork();
printf("world\n");
```

Run with output to a terminal and to a file (`./a.out > out.txt`). Explain the difference.

<details>
<summary>Solution</summary>

To a **terminal**, stdout is line-buffered. "hello " has no newline, so it sits in the buffer when `fork` copies the
process. Both processes then print "world\n", flushing "hello world" twice: `hello world` appears twice.

To a **file**, it's fully buffered, with the same result: both copies of the buffer contain "hello ", and both flush
at exit. You see "hello world" twice in the file.

If you `fflush(stdout)` before `fork`, "hello " is written once, and you get `hello world` plus `world`.

The lesson: `fork` copies user-space buffers too. Flush before forking, or use `write` directly.
</details>

### M2. A new system call without a wrapper

Linux added `cachestat` (6.5) and `mseal` (6.10) before glibc exposed wrappers for them. How do you call such a system
call from C, and what must you be careful about?

<details>
<summary>Solution</summary>

Use `syscall(SYS_cachestat, fd, &range, &cs, 0)` (or `syscall(__NR_mseal, addr, len, 0)`), with the struct
definitions from the kernel's UAPI headers (`<linux/mman.h>`), or your own copies matching the kernel ABI.

**Be careful about:**

- The **number** must come from headers that match the target architecture.
- The **kernel may not support it** (an older kernel): handle `ENOSYS`.
- **Argument types and padding:** pass exactly the types the kernel expects. 64-bit values on 32-bit ABIs may need
  register pairs.
- **errno semantics:** `syscall()` returns -1 and sets errno, just like wrappers.
- Libraries like liburing exist partly to hide these details for io_uring.
</details>

### M3. Why is `r10` used?

On x86-64, the fourth system-call argument goes in `r10`, while the fourth function-call argument goes in `rcx`. Why?

<details>
<summary>Solution</summary>

The `syscall` instruction itself **overwrites `rcx`** with the return address (and `r11` with RFLAGS), so it can't
carry an argument. The kernel ABI uses `r10` instead. The libc wrapper moves the fourth argument from `rcx` to `r10`
before executing `syscall`. That's why raw inline assembly must list `rcx` and `r11` as clobbered, as `rawsys.h` does.
</details>

---

## 🔴 Advanced

### A1. Reduce the calls

A logging library writes each log line with its own `write` call. Under load it makes 200,000 calls per second, and
`perf` shows 30% of CPU time in system-call overhead. Propose three designs, with their trade-offs.

<details>
<summary>Solution</summary>

1. **Buffer in user space and flush periodically** (every 4–64 KiB, or every N ms). Far fewer calls. The risk is
   losing buffered logs on a crash: flush on error-level lines, and in signal or crash handlers where safe.
2. **`writev`** to batch several lines into one call without copying them into one buffer.
3. **A dedicated logging thread** with a lock-free queue: application threads never make system calls. You must bound
   the queue (and decide whether to drop or block when it's full), and lines can be lost at a crash.
4. **io_uring** for asynchronous writes in batches (topic 27).
5. For durability, separate "written to the kernel" from "on disk": `fsync` policies are a different trade-off
   (topic 26).

Measure before and after with `strace -c` and `perf stat -e raw_syscalls:sys_enter`.
</details>

### A2. A minimal static program

Write a program with no libc at all (`-nostdlib -static`) that prints "hi" and exits with status 3, using only
`rawsys.h`-style system calls and your own `_start`. What does the kernel do with your program at `execve` time, and
what normally done by libc are you now responsible for?

<details>
<summary>Solution</summary>

```c
#include "rawsys.h"
void _start(void) {
    raw_syscall3(SYS_write, 1, (long)"hi\n", 3);
    raw_syscall3(SYS_exit_group, 3, 0, 0);
    __builtin_unreachable();
}
```

Build it with `gcc -nostdlib -static -O2 -o tiny tiny.c`, then run `./tiny; echo $?` to see `hi` and `3`.

**At `execve`:** the kernel parses the ELF headers, maps the segments, sets up a fresh stack with `argc`, `argv`,
`envp` and the auxiliary vector (including the vDSO address), sets up the registers, and jumps to the ELF entry point
(`_start`). There's no dynamic loader, because the binary is static.

**Now your responsibility:** parsing `argc`/`argv` from the stack; `exit` (never return from `_start`); stack
alignment for any calls; no `errno`, no stdio, no `malloc`, no thread-local storage setup, and no constructors or
`atexit` handlers. That's everything `crt1.o` and libc normally do (topic 32).
</details>
