# 14 · Concurrency bugs and tools

> Concurrency bugs are the hardest bugs to find: they depend on timing, vanish under a debugger, and appear once a
> week in production. This topic closes Part 3 with what real concurrency bugs look like (the large empirical studies
> found that most are **atomicity violations** and **order violations**, plus deadlocks), and the tools that find them
> deterministically instead of by luck: **ThreadSanitizer** (happens-before race detection), Helgrind and DRD (Valgrind),
> lock-order checkers (lockdep, TSan's deadlock detector), the kernel's **KCSAN**, stress and fault-injection testing,
> and model checking.
> Practical: four classic bugs (a data race, an atomicity violation, an order violation, a lock-order inversion), each
> built with ThreadSanitizer and reported on the first run, and each fix verified to be silent.

---

## 1. What real concurrency bugs look like

Shan Lu et al. studied 105 real concurrency bugs in MySQL, Apache, Mozilla and OpenOffice (ASPLOS 2008):

| Pattern | Share of non-deadlock bugs | Shape |
|---|---|---|
| **Atomicity violation** | ~69% | Code assumes two steps happen together, but another thread runs in between (check-then-act, read-modify-write) |
| **Order violation** | ~29% | Code assumes A happens before B, but nothing enforces it (use before initialisation) |
| Other | small | — |

Plus **deadlocks**, about a third of all the bugs. Their other findings matter as much: most bugs involve only **two
threads**, and most need only **one variable** (or a few) to reproduce, which is why tools that watch pairs of accesses
work so well.

```mermaid
flowchart LR
  subgraph AV["Atomicity violation"]
    a1["T1: if (log->buf)"] --> a2["T2: log->buf = NULL"] --> a3["T1: use(log->buf) 💥"]
  end
  subgraph OV["Order violation"]
    o1["main: create(worker)"] --> o2["worker: use(config) 💥"] --> o3["main: config = init()"]
  end
```

## 2. Why testing alone fails

A race window may be nanoseconds wide, and depends on the scheduler, the number of cores, caches, interrupts and the
compiler. Adding a `printf` or a debugger changes the timing and hides it (a "Heisenbug"). Running the tests 1,000
times on a developer laptop proves little about a 96-core server.

The answer is tools that reason about **what could happen**, not just what happened in one run.

## 3. ThreadSanitizer

ThreadSanitizer (Google; in GCC and Clang with `-fsanitize=thread`) instruments every memory access and every
synchronization operation, and tracks the **happens-before** relation with vector clocks:

* Each thread has a clock. Locks, atomics with release/acquire, thread create and join, and condition variables
  transfer clocks between threads, creating happens-before edges.
* For each memory location, TSan remembers recent accesses (thread, clock, read or write).
* Two accesses to the same location from different threads, at least one a write, **not ordered by happens-before**:
  that's a data race, reported with both stack traces, **whether or not the bad interleaving actually occurred**.

So a race is caught on the first run, even when the timing was "lucky". The practical's four bugs are each reported
every time. TSan also detects lock-order inversions (potential deadlocks), use of destroyed mutexes, and signal-unsafe
calls in handlers.

**Cost:** 5–15× slower and 5–10× more memory. Run it in CI and on test environments, not in production. Every library
must be visible to it (instrumented, or it understands the synchronization). Since kernel 6.x many systems randomise
mmap more than TSan expects, so run TSan binaries with ASLR reduced (`setarch -R`) or `vm.mmap_rnd_bits` lowered, as
the practical's `test.sh` does.

```text
WARNING: ThreadSanitizer: data race (pid=421)
  Write of size 8 at 0x55555555a010 by thread T2:
    #0 worker race_counter.c:14
  Previous write of size 8 at 0x55555555a010 by thread T1:
    #0 worker race_counter.c:14
```

## 4. Other tools

| Tool | How | Strengths | Weaknesses |
|---|---|---|---|
| **Helgrind** (Valgrind) | Happens-before + lock-order tracking on uninstrumented binaries | No recompilation; finds lock-order problems and misuse of the pthreads API | 50–100× slower |
| **DRD** (Valgrind) | Happens-before | Lower memory than Helgrind | Same slowness |
| **Lockdep** (kernel) | Lock-class dependency graph (topic 12) | Catches potential deadlocks the first time an order is seen | Kernel only |
| **KCSAN** (kernel) | Watchpoints: delay an access, see whether another CPU touches the same address | Finds data races in the kernel with low overhead | Sampling: not every race on every run |
| **KTSAN, KASAN, KMSAN** | Kernel sanitizers (races, memory errors, uninitialised memory) | — | Debug kernels |
| **Static analysis** | Clang `-Wthread-safety` annotations (`GUARDED_BY(mu)`) | Catches missing locks at compile time | Needs annotations |
| **Model checkers** | Explore all interleavings (CHESS, GenMC, CDSChecker, TLA+ for designs) | Proof within bounds | Small code only, or a model of it |
| **Stress and fuzzing** | Many threads, random delays (`rr chaos mode`), CPU pinning, `stress-ng`, syzkaller (kernel) | Finds real failures | No guarantee |
| **`rr`** | Record and replay one execution deterministically | Debug a failure you captured | Single-core recording |

## 5. Preventing them by design

* **Share less:** message passing, thread confinement, immutable data, per-thread state.
* **Encapsulate** shared state behind a monitor (topic 11) so every access is locked.
* **Annotate locking** (`GUARDED_BY`), and let the compiler check it. Rust's ownership and `Send`/`Sync` make data races
  a compile error, which is one reason Rust is entering the Linux kernel (topic 40).
* **Order locks** globally, and keep critical sections small and free of callbacks.
* **Make initialisation happen-before use:** initialise, then start threads, or use `pthread_once`/`call_once`.
* **Run sanitizers in CI** on every change, with tests that actually exercise concurrency.

## 6. Pitfalls

* **"It's a benign race."** Under the C11 model, a data race is undefined behaviour; the compiler can break "benign"
  races (torn reads, hoisted loads, invented writes). Make the access atomic (relaxed if order doesn't matter).
* **Sleeping as synchronization** (`usleep(1000)` "to let it initialise"), as in the practical's order violation.
* **Suppressing TSan reports** instead of fixing them.
* **Testing only on x86 and few cores.**
* **Believing a passing stress test.** A race can survive millions of runs.

## 7. Check your understanding

1. What are atomicity and order violations? Give an example of each.
2. What did the Lu et al. study find about how many threads and variables most concurrency bugs involve?
3. How does ThreadSanitizer detect a race that didn't cause a failure in the run?
4. Why are "benign" data races still dangerous in C and C++?
5. How does KCSAN find races in the kernel with low overhead?
6. Name three design practices that prevent concurrency bugs.

## 8. Practical

`practical/` (`make test`): each program is built twice with `-fsanitize=thread`, as `_bug` and `_ok` (`-DFIXED`).

| File | Bug | Fix |
|---|---|---|
| `race_counter.c` | Two threads increment a plain `long` | An atomic increment |
| `atomicity.c` | Check-then-use of a pointer another thread clears (the MySQL pattern) | Check and use under one lock |
| `order_violation.c` | A thread reads the config before main initialises it | Initialise before `pthread_create` |
| `lock_order.c` | `transfer(a→b)` and `transfer(b→a)` lock in opposite orders (run serially: no hang) | Lock by address order |
| `test.sh` | Expects a TSan report and exit code 66 from every `_bug`, and silence and exit 0 from every `_ok` | |

```bash
make -C topics/14-concurrency-bugs-and-tools/practical test
```

## References

* Shan Lu, Soyeon Park, Eunsoo Seo & Yuanyuan Zhou, "Learning from Mistakes: A Comprehensive Study on Real World
  Concurrency Bug Characteristics" (ASPLOS 2008).
* Konstantin Serebryany & Timur Iskhodzhanov, "ThreadSanitizer: data race detection in practice" (WBIA 2009); the
  ThreadSanitizer documentation (clang.llvm.org).
* Hans Boehm, "How to miscompile programs with 'benign' data races" (HotPar 2011).
* Marco Elver, "Concurrency bugs should fear the big bad data-race detector" (LWN, 2020) and docs.kernel.org on KCSAN.
* OSTEP ch. 32 "Common Concurrency Problems".
* Valgrind manual: Helgrind and DRD; the `rr` debugger (rr-project.org).
