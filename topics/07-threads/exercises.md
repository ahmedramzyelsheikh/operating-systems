# 07 · Exercises — Threads

---

## 🟢 Basic

### B1. Shared or private?

In a multithreaded program, which are shared between threads: (a) a global array; (b) a local variable in the thread
function; (c) memory from `malloc`; (d) `errno`; (e) an open file descriptor; (f) the current directory; (g) the signal
mask?

<details>
<summary>Solution</summary>

Shared: (a), (c), (e), (f). Private: (b) (on the thread's own stack, although another thread could reach it through a
pointer), (d) (`errno` is thread-local), (g) (each thread has its own mask; the handlers are shared).
</details>

### B2. The loop-variable bug

```c
for (int i = 0; i < 4; i++)
    pthread_create(&t[i], NULL, worker, &i);
```

What's wrong, and how do you fix it?

<details>
<summary>Solution</summary>

All threads get a pointer to the **same** `i`, which keeps changing (and goes out of scope when the loop ends). Threads
may see 4, 4, 4, 4, or any mix of values.

**Fix:** pass a value that doesn't change: an array `int ids[4]` with `&ids[i]`, a malloc'd struct per thread, or cast
the integer itself, `(void *)(intptr_t)i`.
</details>

### B3. Amdahl

A program spends 10% of its time in serial code. What's the maximum speedup on 4, 16 and infinite cores?

<details>
<summary>Solution</summary>

`speedup = 1 / (0.1 + 0.9/N)`:

- 4 cores: 1 / (0.1 + 0.225) ≈ **3.08×**.
- 16 cores: 1 / (0.1 + 0.05625) = **6.4×**.
- Infinite cores: 1 / 0.1 = **10×**.

The serial 10% caps everything, so shrinking it matters more than adding cores.
</details>

---

## 🟡 Medium

### M1. Threads vs processes for a server

Compare a pre-forked process pool (like Apache prefork, or PostgreSQL's process per connection) with a thread pool
(like MySQL), on: memory use, isolation, crash impact, shared caches, and context-switch cost.

<details>
<summary>Solution</summary>

| | Processes | Threads |
|---|---|---|
| Memory | Each has its own address space (copy-on-write sharing of code and read-only data); per-process caches are duplicated | One address space; shared caches and pools |
| Isolation and crashes | A crash or memory corruption kills one worker | A bug in one thread can corrupt or crash the whole server |
| Shared state | Needs explicit shared memory (PostgreSQL's shared buffers) | Natural, but needs locks |
| Context switch | Switching address spaces (CR3/TLB; PCID reduces it) | Cheaper: same address space |
| Security | Can drop privileges per process | Shared credentials |

PostgreSQL chose processes for robustness and simpler (historically, portable) code, and uses a shared-memory
segment for its buffer cache. The cost: connection poolers are needed for many connections.
</details>

### M2. Stack overflow in a thread

A recursive function works in `main` but crashes with SIGSEGV when run in a thread created with a 64 KiB stack. Why,
and how do you diagnose and fix it?

<details>
<summary>Solution</summary>

The main thread's stack is sized by `ulimit -s` (often 8 MiB) and grows on demand. A thread's stack is a **fixed**
mapping (here 64 KiB) with a **guard page** below it. Deep recursion walks off the end into the guard page, which
causes the SIGSEGV.

**Diagnose:** in gdb, the faulting address is just below the thread's stack mapping (`info proc mappings`), and the
backtrace shows deep recursion.

**Fix:** a larger stack (`pthread_attr_setstacksize`), less recursion (an explicit stack, or iteration), or moving
large local arrays to the heap.
</details>

### M3. Count the context switches

Run `psum` with 64 threads on a 16-CPU machine under `perf stat -e context-switches,cpu-migrations` (or
`/usr/bin/time -v`). Compare with 16 threads. Explain the difference and its effect on runtime.

<details>
<summary>Solution</summary>

With 64 CPU-bound threads on 16 CPUs, the scheduler time-slices: involuntary context switches rise sharply (each
thread is preempted when its slice ends), and migrations increase as the load balancer moves threads between CPUs.
Each switch costs a few microseconds directly, plus cache and TLB warm-up afterwards.

The runtime stays about the same as with 16 threads, or gets slightly worse. The CPU-bound work is the same, and the
extra threads add only overhead. "More threads" helps when threads block (I/O), not for pure computation. `/usr/bin/time -v`
reports voluntary and involuntary context switches separately.
</details>

---

## 🔴 Advanced

### A1. Implement a tiny green-thread library

Using `getcontext`/`makecontext`/`swapcontext` (or hand-written assembly), sketch an N:1 cooperative thread library
with `gt_create`, `gt_yield` and `gt_exit`. What happens when a green thread calls a blocking `read`, and how do real
runtimes avoid that problem?

<details>
<summary>Solution</summary>

**Design:**

- Each green thread has a `ucontext_t` and a malloc'd stack, set up with `makecontext(&ctx, fn, ...)`.
- A ready queue holds the runnable threads.
- `gt_yield` puts the current thread at the back of the queue, and `swapcontext`s to the next one.
- `gt_exit` marks the thread done and switches to the next, freeing its stack later (not while running on it).
- A scheduler loop in `main` runs until the queue is empty.

(`swapcontext` also saves the signal mask with a system call, so production libraries write the context switch in a
few lines of assembly.)

**A blocking `read`** blocks the **only** kernel thread, so every green thread stops.

**Real runtimes:**

- Make every I/O non-blocking: try the operation, and on `EAGAIN` register the descriptor with epoll and switch to
  another task. Resume the task when epoll reports the descriptor ready (Go's netpoller, Tokio).
- Run blocking calls that can't be made non-blocking (file I/O on some systems, DNS) on a separate thread pool.
- Use M:N scheduling so that one kernel thread blocking doesn't stop everything. Go hands the blocked thread's
  processor to another thread (the "P handoff").
</details>

### A2. Virtual threads and pinning

Java 21's virtual threads run millions of threads on a few carrier (kernel) threads. Explain "pinning" (a virtual
thread blocking inside `synchronized`, or in native code), why it hurts, and what it reveals about M:N designs.

<details>
<summary>Solution</summary>

**Normally**, when a virtual thread blocks on I/O or a `java.util.concurrent` lock, the runtime **unmounts** it: it
saves its stack frames to the heap, and frees the carrier thread for other virtual threads.

**Pinning:** in some situations the virtual thread can't be unmounted, so blocking blocks the **carrier** kernel
thread too:

- Inside `synchronized` (fixed in JDK 24, where monitors became unmount-aware).
- During native (JNI) calls or foreign function calls.

With a small carrier pool (= the number of cores), a few pinned threads can starve everything: throughput collapses,
or the program deadlocks.

**What it reveals:** M:N runtimes depend on **every** blocking point being visible to, and cooperating with, the
runtime. Anything the runtime can't see (native code, OS-level locks, page faults, blocking file system calls) blocks
a kernel thread. Go has the same issue with cgo calls, and compensates by spawning extra threads. Kernel support
(scheduler activations, or user-space scheduling hooks such as Linux's `UMCG` proposals and `sched_ext`) aims at
exactly this gap.
</details>
