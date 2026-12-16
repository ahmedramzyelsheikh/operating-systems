# 12 · Deadlock

> A deadlock is a set of threads (or processes) each waiting for something another one in the set holds, so none
> can ever proceed. It's the price of using locks and finite resources. This topic covers the four necessary
> conditions (Coffman, 1971), how to describe deadlocks with resource-allocation and wait-for graphs, and the four
> strategies: **prevention** (break a condition, usually by ordering locks), **avoidance** (the banker's algorithm),
> **detection and recovery**, and **ignoring it** (what most OSes do for user programs). It also covers livelock,
> starvation, and how Linux finds lock-ordering bugs before they bite with **lockdep**.
> Practical: the banker's algorithm reproducing the textbook example, a detection algorithm finding a circular wait, a
> mini lockdep that reports an ABBA and a three-lock cycle from runs that never actually deadlock, and dining
> philosophers that always finish thanks to lock ordering.

---

## 1. The classic example

```c
/* thread 1 */                   /* thread 2 */
lock(A);                         lock(B);
lock(B);   // waits for T2       lock(A);   // waits for T1
```

If each thread gets its first lock before either gets its second, both wait forever. The bug may appear once in a
million runs, which is why it's dangerous: tests pass, production hangs.

## 2. The four necessary conditions

| Condition | Meaning | Break it by |
|---|---|---|
| **Mutual exclusion** | A resource can be held by only one thread | Lock-free structures, sharing read-only data |
| **Hold and wait** | Threads hold resources while waiting for more | Acquire everything at once (or release all and retry) |
| **No preemption** | Resources can't be taken away | `trylock` and back off; transactions that can be aborted |
| **Circular wait** | A cycle of threads each waiting for the next | **A global order** on resources: always acquire in that order |

All four must hold for a deadlock, so breaking any one prevents it. In practice, **ordering** (breaking circular wait)
is by far the most common technique.

## 3. Graphs

```mermaid
flowchart LR
  T1((T1)) -- holds --> A[(A)]
  T1 -. waits for .-> B[(B)]
  T2((T2)) -- holds --> B
  T2 -. waits for .-> A
```

In a **resource-allocation graph**, a cycle means deadlock when each resource has a single instance. With several
instances, a cycle is necessary but not sufficient, and the detection algorithm (§5) is needed. Collapsing the
resources gives a **wait-for graph** between threads: deadlock = a cycle.

## 4. Prevention by lock ordering

Assign every lock a rank, and always acquire locks in increasing rank. Then no cycle can form: a cycle would need some
thread to take a lower-ranked lock while holding a higher one.

* **Dining philosophers:** five philosophers, five forks. If each grabs the left fork, then the right, all five can
  hold a left fork and wait forever. Having every philosopher take the **lower-numbered** fork first breaks the cycle.
  The practical runs 5 × 20,000 meals with no deadlock.
* **Ordering by address** for locks of the same kind (`if (&a < &b) lock(a), lock(b) else ...`), as when transferring
  between two bank accounts.
* **Documented hierarchies:** the Linux kernel documents lock order in comments, e.g. `mm/rmap.c`'s
  "Lock ordering in mm" list (`inode->i_rwsem` → `mapping->invalidate_lock` → `mm->mmap_lock` → ...).

**Other prevention techniques:** take a single coarse lock (no hold-and-wait across locks, but less concurrency);
`trylock` the second lock, and on failure release the first and retry with backoff (breaks no-preemption, but risks
**livelock**: both threads repeatedly back off in lockstep, so add randomised backoff).

## 5. Avoidance: the banker's algorithm

Dijkstra's banker's algorithm requires each process to declare its **maximum claim** in advance. On each request, it
pretends to grant it, and checks whether the resulting state is **safe**: whether some order exists in which every
process can obtain its remaining maximum, finish, and release everything. If not, the request waits, even if the
resources are free.

The practical reproduces *Operating System Concepts*' example (5 processes; A=10, B=5, C=7):

* The initial state is safe, with the sequence P1, P3, P4, P0, P2.
* P1 requests (1, 0, 2): granted, and the state is still safe.
* P4 requests (3, 3, 0): refused, not enough available.
* P0 requests (0, 2, 0): **refused although available**, because granting it would make the state unsafe.

It's elegant, and rarely used in general-purpose OSes: processes don't know their maximum needs, the number of
processes changes, and the check costs O(n²·m) per request. Its ideas survive in admission control (refuse a VM or a job
that might overcommit), and in some embedded and database systems.

## 6. Detection and recovery

Let deadlocks happen, find them, and break them:

* **Detection:** like the safety algorithm, but using current **requests** instead of maximum claims. Processes that can
  never be satisfied are deadlocked (the practical finds P0→P1→P2→P0).
* **Recovery:** abort one or more victims (databases abort a transaction and roll it back: PostgreSQL's deadlock detector
  runs after `deadlock_timeout`), preempt resources, or roll back to a checkpoint.
* **Timeouts** are the poor man's detector: `pthread_mutex_timedlock`, lock-wait timeouts, and watchdogs. The kernel's
  **hung task detector** warns when a task sits in state `D` for more than 120 seconds.

## 7. Ignoring it

General-purpose OSes mostly ignore deadlocks between user programs (the "ostrich algorithm"): they're the programs'
responsibility, and prevention would cost too much. The kernel, though, must not deadlock itself, so it invests in
ordering rules and validation.

## 8. lockdep: catching it before it happens

Linux's **lockdep** (Ingo Molnar, 2006; `CONFIG_PROVE_LOCKING`) records, for every lock class, which classes were held
when it was acquired, and builds a graph of "taken before" edges. When a new edge would close a cycle, it prints a
"possible circular locking dependency detected" splat, **the first time the bad order is observed**, even though no
deadlock happened in that run. It also checks interrupt-safety (a lock taken in an interrupt handler must never be
taken with interrupts enabled elsewhere).

The practical's `lockdep.h` does the core of this in ~60 lines: running A→B, then (later, never concurrently) B→A,
reports the ABBA cycle; B→C followed by C→A reports the three-lock cycle A→B→C→A. That's the power of the approach:
**it turns a rare timing-dependent hang into a deterministic report**. User-space equivalents include ThreadSanitizer's
deadlock detector, Helgrind's lock-order checks, and Abseil's `Mutex` deadlock detection.

## 9. Related problems

* **Livelock:** threads keep running but make no progress (two polite people stepping aside in a corridor forever).
  Randomised backoff fixes it.
* **Starvation:** one thread never gets the resource, while others do (unfair locks, reader-preferring RW locks,
  priority scheduling).
* **Priority inversion** (topic 10): a high-priority thread effectively blocked by a medium one.
* **Deadlocks without locks:** two processes each waiting to read from a pipe the other should write to; a thread
  joining itself; waiting on a condition that only you could signal; a full pipe in both directions.

## 10. Pitfalls

* **Calling unknown code (callbacks, virtual functions, logging) while holding a lock**: you can't know what it locks.
* **Inconsistent order hidden in helpers** that take locks internally.
* **Taking the same non-recursive mutex twice** in one thread (self-deadlock).
* **Fixing a deadlock with a sleep or a retry loop** that only makes it rarer.
* **Lock ordering across modules** that nobody documented.

## 11. Check your understanding

1. State the four Coffman conditions, and one way to break each.
2. Why does a global lock order prevent deadlock?
3. What does "safe state" mean in the banker's algorithm? Why can a request be refused when the resources are free?
4. Why do general-purpose OSes rarely use the banker's algorithm?
5. How does lockdep report a deadlock that never happened?
6. What's the difference between deadlock, livelock and starvation?

## 12. Practical

`practical/` (`make test`):

| File | Shows |
|---|---|
| `banker.c`, `banker.h` | the safety algorithm, request granting, and deadlock detection with current requests |
| `lockdep.h` | per-thread held locks, a global "taken before" graph, cycle detection on every new edge |
| `test_deadlock.c` | Silberschatz's example (safe sequence P1 P3 P4 P0 P2; three requests); a detected 3-process circular wait; lockdep catching ABBA and a 3-lock cycle; dining philosophers with ordering; `timedlock`/`trylock` |

```bash
make -C topics/12-deadlock/practical test
```

## References

* OSTEP ch. 32 "Common Concurrency Problems".
* Abraham Silberschatz, Peter Galvin & Greg Gagne, *Operating System Concepts*, 10th ed., ch. 8 "Deadlocks".
* E. G. Coffman, M. Elphick & A. Shoshani, "System Deadlocks" (*Computing Surveys*, 1971).
* Edsger Dijkstra, "Een algorithme ter voorkoming van de dodelijke omarming" (EWD 108, the banker's algorithm).
* docs.kernel.org, "Runtime locking correctness validator" (lockdep) and "Lock types and their rules".
* Shan Lu et al., "Learning from Mistakes: A Comprehensive Study on Real World Concurrency Bug Characteristics"
  (ASPLOS 2008).
