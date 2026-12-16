# 07 · Threads

> A thread is an independent flow of control inside a process: its own registers, program counter and stack, but
> sharing the address space, open files and everything else with the other threads. Threads give parallelism on
> multiple cores and let a program block on I/O in one place while working elsewhere, at the price of shared-memory
> concurrency (Part 3). This topic covers the thread model, the POSIX threads API, how Linux implements threads (tasks
> and `clone`), thread-local storage, user-level vs kernel-level threading (1:1, N:1, M:N, green threads, goroutines,
> virtual threads), and when threads help.
> Practical: tests showing exactly what threads share and what they don't, a parallel sum with speedups, and a thread
> built by hand with `clone()` and joined with a futex, which is what `pthread_create` and `pthread_join` do
> underneath.

---

## 1. Processes vs threads

| | Shared by all threads of a process | Private to each thread |
|---|---|---|
| Memory | Code, globals, heap, memory mappings | **Stack** (and its contents) |
| CPU state | — | Registers, program counter, stack pointer |
| Resources | File descriptors, current directory, credentials | Thread-local storage, `errno` |
| Signals | Handlers (dispositions) | Signal mask, pending thread-directed signals |
| Identity | PID (the thread group ID) | TID (`gettid()`) |
| Scheduling | — | Each thread is scheduled independently |

```mermaid
flowchart TB
  subgraph P["Process (PID 500)"]
    direction LR
    subgraph AS["Shared address space"]
      code[code] --- data[globals] --- heap[heap] --- mmaps[mappings]
    end
    T1["Thread 500<br/>regs + stack"] --> AS
    T2["Thread 501<br/>regs + stack"] --> AS
    T3["Thread 502<br/>regs + stack"] --> AS
    FD[(fd table)]
  end
```

## 2. The pthreads API

```c
pthread_t t;
pthread_create(&t, NULL, worker, arg);   // start worker(arg) in a new thread
void *result;
pthread_join(t, &result);                // wait for it and collect its return value
pthread_detach(t);                       // or: let it clean up by itself when it ends
pthread_exit(value);                     // end the calling thread
pthread_self();                          // the current thread's handle
```

Synchronization (mutexes, condition variables, barriers, read-write locks) is covered in topics 10–11. Compile with
`-pthread`.

## 3. How Linux implements threads

Linux has no separate "thread" object: a thread is a **task** (`task_struct`) created with `clone`, with flags saying
what to share with the creator.

| `clone` flag | Shares |
|---|---|
| `CLONE_VM` | The address space |
| `CLONE_FILES` | The file descriptor table |
| `CLONE_FS` | Current directory, root, umask |
| `CLONE_SIGHAND` | Signal handlers |
| `CLONE_THREAD` | Membership of the thread group: same PID, `getpid()` returns the group leader's ID |
| `CLONE_SETTLS` | Sets the new thread's TLS pointer (the `fs` register on x86-64) |
| `CLONE_CHILD_CLEARTID` | At exit, the kernel zeroes a word and does a futex wake on it, which is how `pthread_join` waits |

`pthread_create` in glibc allocates a stack (with a guard page), sets up the thread descriptor and TLS, and calls
`clone3` with all of these flags. `fork` is `clone` with **none** of them (everything copied). Containers use the same
call with namespace flags (topic 36). The practical builds a thread with `clone` directly, then waits on the futex
that the kernel clears when the thread exits.

Because each thread is a task, `top -H`, `ps -L`, and `/proc/<pid>/task/<tid>/` show threads individually, and the
scheduler treats them like processes.

## 4. Thread-local storage

`__thread int x;` (or C11's `_Thread_local`, C23's `thread_local`) gives each thread its own copy of a variable. On
x86-64, the `fs` register points to the current thread's TLS block, so accessing it is a single instruction. `errno` is
thread-local, which is why multithreaded programs don't trample each other's error codes.

## 5. User-level vs kernel-level threads

| Model | Mapping | Examples | Pros | Cons |
|---|---|---|---|---|
| **1:1** (kernel threads) | Each user thread is a kernel task | Linux NPTL pthreads, Windows threads, Java platform threads | True parallelism; blocking calls block only one thread | Creation and switching cost (µs), memory per thread (stack, kernel structures) |
| **N:1** (green threads) | Many user threads on one kernel thread | Early Java, GNU Pth | Very cheap switches | No parallelism; one blocking call blocks everyone |
| **M:N** | Many user threads multiplexed over several kernel threads | Go goroutines, Erlang processes, Java virtual threads (JDK 21+), Tokio tasks | Millions of cheap tasks, parallelism | A complex runtime; blocking calls must be intercepted or offloaded |

Modern runtimes mostly use M:N: the runtime schedules lightweight tasks onto a pool of kernel threads, and turns
blocking I/O into non-blocking I/O with epoll or io_uring (topic 27). Scheduler activations (Anderson et al., 1992) was
the classic proposal for kernel support of M:N, and Linux's `sched_ext`/user-space scheduling ideas revisit it (topic 08).

## 6. Threads and performance

The practical's `psum` on a 16-CPU machine:

```text
1 thread(s): 0.155 s
2 thread(s): 0.078 s  speedup 1.99x
4 thread(s): 0.039 s  speedup 3.93x
8 thread(s): 0.036 s  speedup 4.25x
16 thread(s): 0.023 s  speedup 6.65x
```

Speedup is near-linear at first, then flattens. Reasons:

* **Amdahl's law:** the serial part (creating threads, summing results) limits speedup:
  `speedup ≤ 1 / (s + (1 − s)/N)`.
* **Shared resources:** SMT siblings (hyper-threads) share a core's execution units, all cores share memory
  bandwidth, and frequency drops when many cores are busy.
* **Contention:** locks and cache-line sharing (topics 10, 13) can make more threads *slower*.

More threads than cores helps only when threads **block** (I/O), not for CPU-bound work.

## 7. Threads and other OS features

* **fork in a threaded program** copies only the calling thread (topic 05's pitfall).
* **Signals** go to one thread (topic 06): dedicate a thread to them.
* **exec** from any thread kills all the other threads.
* **`exit`** from any thread ends the whole process. Use `pthread_exit` to end just one.
* **Stack size:** the default is usually 8 MiB of virtual memory (`ulimit -s`), allocated lazily. Thousands of threads
  use a lot of address space, and deep recursion overflows small stacks.

## 8. Pitfalls

* **Sharing data without synchronization** (data races: topics 10–14).
* **Returning a pointer to the thread's own stack** from the thread function.
* **Passing `&i` of a loop variable** to `pthread_create`: every thread sees the same, changing `i`.
* **Neither joining nor detaching** threads, which leaks their resources (zombie threads).
* **Thread-per-request servers** with 10,000 connections: memory and context-switch overhead. Use event loops or M:N
  runtimes.
* **Assuming `printf` output from threads won't interleave.** Each `printf` call is atomic in glibc, but sequences
  aren't.

## 9. Check your understanding

1. List what threads share and what each has privately.
2. Which `clone` flags make a thread rather than a process?
3. How does `pthread_join` know when a thread has finished?
4. How is thread-local storage found quickly on x86-64?
5. Compare 1:1, N:1 and M:N threading. Which do Go and Java virtual threads use?
6. Why does `psum` stop speeding up before 16 threads?

## 10. Practical

`practical/` (`make test`):

| File | Shows |
|---|---|
| `psum.c` | parallel summation with 1…2×CPUs threads and the measured speedup |
| `test_threads.c` | shared globals and heap; separate stacks, TLS and TIDs; one PID; `/proc/self/task` counts threads; return values via join; a raw `clone()` thread sharing our memory, joined by a futex wait on `CLONE_CHILD_CLEARTID` |

```bash
make -C topics/07-threads/practical test
topics/07-threads/practical/bin/psum
```

## References

* OSTEP ch. 26 "Concurrency: An Introduction" and ch. 27 "Interlude: Thread API".
* Michael Kerrisk, *The Linux Programming Interface*, ch. 29–33 (threads).
* `man 7 pthreads`, `man 2 clone`, `man 2 gettid`, `man 2 futex`.
* Ulrich Drepper & Ingo Molnar, "The Native POSIX Thread Library for Linux" (2003); Ulrich Drepper, "ELF Handling For
  Thread-Local Storage".
* Thomas Anderson et al., "Scheduler Activations: Effective Kernel Support for the User-Level Management of Parallelism"
  (SOSP 1991; TOCS 1992).
* Gene Amdahl, "Validity of the single processor approach to achieving large scale computing capabilities" (1967).
