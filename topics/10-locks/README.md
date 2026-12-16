# 10 · Race conditions and locks

> When threads share memory, the result can depend on the exact interleaving of their instructions: a **race
> condition**. This topic starts Part 3 with the problem (why `counter++` isn't safe, what a critical section is,
> what properties a solution needs), then builds locks from the hardware up: atomic instructions, the
> test-and-set spinlock, the fair **ticket lock**, and the **futex**, which lets a mutex cost one atomic instruction
> when uncontended and sleep in the kernel when it isn't. It ends with what makes locks slow (contention, cache-line
> bouncing, false sharing) and how Linux's kernel and glibc do it.
> Practical: a counter that loses three quarters of its increments without a lock; TAS, ticket and futex locks that
> fix it; a benchmark comparing them with pthread mutexes; and false sharing costing two orders of magnitude.

---

## 1. The race

`counter++` compiles to three steps: load, add, store. Two threads can interleave them:

```mermaid
sequenceDiagram
  participant T1 as Thread 1
  participant M as counter (memory) = 41
  participant T2 as Thread 2
  T1->>M: load 41
  T2->>M: load 41
  T1->>T1: add → 42
  T2->>T2: add → 42
  T1->>M: store 42
  T2->>M: store 42
  Note over M: two increments, counter = 42: one update lost
```

The practical's 8 threads × 200,000 unprotected increments ended with 363,678 instead of 1,600,000: **77% lost**.
The result changes on every run, which is what makes races so hard to debug (topic 14).

Vocabulary:

* **Critical section:** code that accesses shared data and must not run concurrently with other critical sections on
  the same data.
* **Mutual exclusion:** at most one thread in the critical section at a time.
* **Data race** (C11 definition): two unsynchronised accesses to the same location, at least one a write. It's
  undefined behaviour in C and C++, not just "an unpredictable result".
* **Atomicity:** an operation that appears to happen all at once.

## 2. What a lock must provide

1. **Mutual exclusion** (correctness).
2. **Progress:** if nobody holds the lock, someone trying gets it (no deadlock among waiters).
3. **Bounded waiting / fairness:** a waiter eventually gets it (no starvation).
4. **Performance:** cheap when uncontended, and degrading gracefully under contention.

Disabling interrupts works on a single CPU, in the kernel, for short sections. It's useless on multiprocessors, and
not allowed in user space. Peterson's algorithm achieves mutual exclusion with plain loads and stores, but it breaks on
modern CPUs that reorder memory accesses (topic 13). Real locks use **atomic read-modify-write instructions**.

## 3. Hardware primitives

| Primitive | Semantics | x86-64 | Arm64 | C11 |
|---|---|---|---|---|
| Test-and-set / exchange | Write a new value, return the old one | `xchg` | `swp` (LSE) or LL/SC | `atomic_exchange` |
| Compare-and-swap | If the value is X, set it to Y; report success | `lock cmpxchg` | `cas` (LSE) or LL/SC | `atomic_compare_exchange_*` |
| Fetch-and-add | Add, return the old value | `lock xadd` | `ldadd` (LSE) | `atomic_fetch_add` |
| Load-linked / store-conditional | Store succeeds only if no one wrote since the load | — | `ldxr`/`stxr` | (used to implement the above) |

These instructions use the cache coherence protocol to get exclusive ownership of the cache line, which is why
contention on a lock is expensive: the line ping-pongs between cores.

## 4. Spinlocks

**Test-and-set:** `while (exchange(&held, 1)) ;`. Correct, but every spin is a write, which bounces the cache line
between waiting cores. **Test-and-test-and-set** (the practical's `tas_lock`) spins reading a cached copy, and only
tries the exchange when the lock looks free. Add `pause` (x86) or `yield` (Arm) in the spin loop.

**Ticket lock:** `my = fetch_add(&next, 1); while (serving != my) ;` and release with `serving++`. It's **FIFO-fair**:
no starvation. But every waiter watches the same line, so each release invalidates all of them. Linux used ticket
locks until it moved to **queued spinlocks** (qspinlock, based on MCS locks), where each waiter spins on its own
cache line.

**When to spin:** only when the critical section is very short, and the holder is running on another CPU. Spinning
while the holder is preempted wastes a whole time slice. With **more spinning threads than CPUs**, it gets
catastrophic, and worst for the fair ticket lock: the lock must go to the *next* ticket, and if that thread is
preempted, every other thread spins until the scheduler runs it again. (This repository's CI hit exactly this: 8
spinning threads on a 4-vCPU runner turned a millisecond test into a hang. The test now uses one spinner per CPU.) In
user space, pure spinlocks are rarely the right answer.

## 5. Sleeping locks and the futex

A mutex should **block** waiters instead of spinning. Blocking needs the kernel, but going into the kernel on every
lock and unlock would make even uncontended locks cost a system call. The **futex** (fast user-space mutex, Linux 2.6)
solves this:

* The lock state is an ordinary integer in user memory, changed with atomic instructions.
* **Uncontended path:** one CAS to lock and one atomic to unlock. No system call.
* **Contended path:** `futex(addr, FUTEX_WAIT, expected)` sleeps **only if `*addr` still equals `expected`**. That check
  inside the kernel prevents the lost wake-up race. `futex(addr, FUTEX_WAKE, n)` wakes n sleepers.

The practical's `futex_mutex` follows Ulrich Drepper's "Futexes Are Tricky": state 0 = unlocked, 1 = locked with no
waiters, 2 = locked and maybe contended. Unlock only calls `FUTEX_WAKE` when the state was 2. A million uncontended
lock/unlock pairs cause **zero** sleeps; under 8-thread contention it slept ~58,000 times.

glibc's `pthread_mutex_t` is built the same way. It spins briefly for adaptive mutexes, and supports
priority-inheritance futexes (`FUTEX_LOCK_PI`) for real-time use and robust futexes for crash recovery. Linux 6.7 added
`futex2` system calls (`futex_waitv` came in 5.16, for waiting on several futexes, used by Wine/Proton).

## 6. Measured

The practical's `lockbench` (one 16-CPU machine, ns per lock/unlock pair):

```text
                  1 thr    2 thr    4 thr    8 thr
TAS spinlock        1.9     18.7     41.5     83.7
ticket lock         3.8     58.8     99.4    146.9
futex mutex         3.6     11.7     11.2     14.3
pthread mutex       6.4     18.4     19.2     22.6
```

* **Uncontended**, every lock costs a few nanoseconds: one or two atomic instructions.
* **Contended spinlocks get worse with more threads**: the cache line bounces between cores, and the fair ticket lock
  is worst, because it hands the lock to a specific waiter, who may not be ready.
* **Sleeping locks stay flat:** waiters go to sleep and stop fighting over the line, and the lock is passed around in
  bursts on one core.

Under contention the real fix is rarely a better lock. It's **less sharing**: finer-grained locks, per-CPU or
per-thread data, batching, or lock-free structures (topic 13).

## 7. False sharing

```text
false sharing, 4 threads × 50M increments of their OWN counter:
  counters in one cache line:        1730 ms
  each counter on its own line:        16 ms
```

No data is shared, but the four counters sit in **one 64-byte cache line**, so every write steals the line from the
other cores. Padding each counter to its own line (`_Alignas(64)`, the kernel's `____cacheline_aligned_in_smp`) makes
it **100× faster**. Look for it in arrays of per-thread structures, and in locks placed next to hot data.

## 8. Locks in the Linux kernel

| Primitive | Sleeps? | Use |
|---|---|---|
| `spinlock_t` | No (preemption off; `_irqsave` variants disable interrupts) | Short sections, interrupt context |
| `rwlock_t` | No | Many readers, rare writers (largely replaced by RCU) |
| `struct mutex` | Yes | Longer sections in process context |
| `rw_semaphore` | Yes | Read-mostly, sleeping (e.g. `mmap_lock`) |
| `seqlock_t` | Readers retry | Rarely written data read often (time keeping) |
| RCU | Readers don't lock at all | Read-mostly data structures (topic 13) |
| atomics, `refcount_t` | — | Counters, reference counts |

With PREEMPT_RT (topic 38), most spinlocks become sleeping, priority-inheriting locks. **lockdep** validates lock
ordering at run time (topic 12).

## 9. Pitfalls

* **Forgetting a lock on one access path** (even a "harmless" read of a multi-word value).
* **Holding a lock while doing I/O or calling unknown code**, which multiplies contention and invites deadlock.
* **Spinlocks in user space**: a preempted holder makes everyone spin for a whole time slice.
* **Using `volatile` as synchronization.** It prevents some compiler optimisations, but gives no atomicity and no
  ordering between threads. Use atomics or locks.
* **Locks next to hot data** (false sharing).
* **Coarse global locks** that serialise everything ("the big kernel lock", removed from Linux in 2.6.39).

## 10. Check your understanding

1. Explain, step by step, how two `counter++`s can produce a single increment.
2. What four properties should a lock have?
3. Why is test-and-test-and-set better than plain test-and-set? Why is a ticket lock fair?
4. How does a futex avoid a system call when uncontended? What check prevents a lost wake-up?
5. Why do sleeping mutexes beat spinlocks under heavy contention in the benchmark?
6. What is false sharing, and how do you fix it?

## 11. Practical

`practical/` (`make test`):

| File | Shows |
|---|---|
| `locks.h` | a test-and-test-and-set spinlock, a ticket lock, and a futex-based mutex (Drepper's 0/1/2 design) |
| `test_locks.c` | lost updates without a lock; exact totals with each lock and with pthread mutexes; zero futex sleeps when uncontended; ticket order |
| `lockbench.c` | ns per lock/unlock with 1–8 threads for each lock; false sharing vs padded counters |

```bash
make -C topics/10-locks/practical test
topics/10-locks/practical/bin/lockbench
```

## References

* OSTEP ch. 28 "Locks" and ch. 29 "Lock-based Concurrent Data Structures".
* Ulrich Drepper, "Futexes Are Tricky" (2011 revision); Hubertus Franke, Rusty Russell & Matthew Kirkwood,
  "Fuss, Futexes and Furwocks: Fast Userlevel Locking in Linux" (OLS 2002).
* John Mellor-Crummey & Michael Scott, "Algorithms for Scalable Synchronization on Shared-Memory Multiprocessors"
  (TOCS 1991): MCS locks.
* Maurice Herlihy & Nir Shavit, *The Art of Multiprocessor Programming*, 2nd ed., ch. 7 "Spin Locks and Contention".
* Paul McKenney, *Is Parallel Programming Hard, And, If So, What Can You Do About It?* (free).
* `man 2 futex`, `man 7 futex`; docs.kernel.org, "Lock types and their rules" and "Kernel locking".
