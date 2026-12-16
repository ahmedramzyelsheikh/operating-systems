# 11 · Condition variables, semaphores and monitors

> Locks give mutual exclusion, but threads also need to **wait for something**: a buffer to have space, a result to
> be ready, all workers to reach a point. Busy-waiting wastes CPU; the right tools are **condition variables** (wait
> until some state is true, inside a lock), **semaphores** (Dijkstra's counter that can be waited on), and the
> **monitor** pattern that combines shared state, a lock and conditions. This topic covers their semantics (Mesa vs
> Hoare, and why you always wait in a `while` loop), and the classic problems that every OS and concurrent program
> keeps meeting: producer–consumer, readers–writers, barriers, and the dining philosophers (topic 12).
> Practical: a bounded buffer with 4 producers and 4 consumers that delivers 200,000 items exactly once, a semaphore
> built from a mutex and a condition variable, a writer-preferring readers–writer lock, and a reusable barrier, each
> tested under real concurrency.

---

## 1. Condition variables

A condition variable is a queue of threads waiting for a condition **on shared state protected by a mutex**:

```c
pthread_mutex_lock(&m);
while (!condition)                 // ALWAYS a while loop, never if
    pthread_cond_wait(&cv, &m);    // atomically: unlock m, sleep; on wake-up, re-lock m
/* condition is true and we hold m */
pthread_mutex_unlock(&m);

/* the other side */
pthread_mutex_lock(&m);
make_condition_true();
pthread_cond_signal(&cv);          // wake one waiter (broadcast: wake all)
pthread_mutex_unlock(&m);
```

`pthread_cond_wait` releasing the mutex **atomically** with going to sleep is the key: it closes the window in which a
signal could arrive between checking the condition and sleeping (the lost wake-up of topic 06's `pause()` example).

### Mesa vs Hoare semantics

| | Hoare (1974) | Mesa (Lampson & Redell, 1980) |
|---|---|---|
| On signal | The waiter runs **immediately**, with the lock handed over | The waiter is just made runnable, and competes for the lock later |
| Condition when the waiter runs | Guaranteed true | **May be false again**: another thread may have run first |
| Waiting code | `if (!cond) wait` would be enough | **`while (!cond) wait`** is required |

Almost every real system (pthreads, Java, C#, the Linux kernel's wait queues) uses **Mesa** semantics, and also allows
**spurious wake-ups**. Hence the rule: always re-check the condition in a loop.

### signal or broadcast?

`signal` wakes one waiter, and is right when any single waiter can make progress (a new item in a buffer). Use
`broadcast` when the change may let **several** waiters proceed (a writer finishing lets all readers in), or when waiters
wait for **different** conditions on the same CV. If in doubt, broadcast is correct but may be slower (a thundering herd).

## 2. Semaphores

Dijkstra (1965): an integer with two atomic operations, **P** (*proberen*, `sem_wait`: decrement, block while it would go
negative) and **V** (*verhogen*, `sem_post`: increment, wake a waiter).

| Initial value | Use |
|---|---|
| 1 | A binary semaphore: a lock (but any thread may post, unlike a mutex) |
| 0 | Ordering: "B runs after A" (A posts, B waits) |
| N | Counting: at most N threads in a section, or N free slots in a buffer |

```c
sem_t s;
sem_init(&s, 0, N);    // pshared = 0: threads; 1: processes (in shared memory, as topic 09's ring)
sem_wait(&s);  /* ... */  sem_post(&s);
```

Semaphores and condition variables are equally powerful: the practical builds a semaphore from a mutex and a
condition variable (`csem`), and topic 09 builds a bounded buffer from three semaphores. Condition variables are
usually clearer for complex conditions; semaphores fit counting problems and post-from-anywhere signalling (`sem_post`
is even async-signal-safe).

## 3. Monitors

A **monitor** (Brinch Hansen and Hoare, 1973–74) is a module whose shared data can only be accessed through procedures
that automatically run under the module's lock, with condition variables for waiting. Java's `synchronized` methods
with `wait`/`notify`, and C#'s `lock` with `Monitor.Wait`/`Pulse`, are monitors built into the language. In C, every
struct in `sync.h` is a hand-written monitor: state + one mutex + conditions.

## 4. Producer–consumer (the bounded buffer)

```mermaid
flowchart LR
  P1[producer] & P2[producer] -->|put: wait while full| B[["ring buffer<br/>capacity 16"]]
  B -->|get: wait while empty| C1[consumer] & C2[consumer]
```

Two conditions, **not full** and **not empty**, under one mutex. Producers wait on `not_full`, consumers on `not_empty`,
and each side signals the other. Using a **single** condition variable for both with `signal` can deadlock: a consumer
might wake another consumer instead of a producer. The practical runs 4 producers and 4 consumers, checks that all
200,000 items arrive exactly once, and shuts the consumers down with **poison pills** (one sentinel per consumer).

The same structure appears everywhere: pipes (topic 09), the kernel's block request queues, thread pools' work queues,
and Go channels.

## 5. Readers–writers

Many threads may read concurrently, but a writer needs exclusive access. The policy question is **who waits**:

| Policy | Rule | Risk |
|---|---|---|
| Reader-preferring | A new reader may enter while other readers hold the lock | Writers starve under a steady stream of readers |
| Writer-preferring | Once a writer waits, new readers queue behind it | Readers can starve under frequent writes |
| Fair (FIFO) | Arrival order | More complex, less concurrency |

The practical's lock is writer-preferring. With six readers continuously re-acquiring it, the writer still gets in
quickly. glibc's `pthread_rwlock_t` defaults to reader preference (configurable with
`pthread_rwlockattr_setkind_np`). The kernel uses `rw_semaphore`, and for read-mostly data, **seqlocks** and **RCU**,
where readers take no lock at all (topic 13).

## 6. Barriers

All N threads wait until every one arrives, then all continue: phases of parallel algorithms. A reusable barrier needs
a **generation counter**, or a fast thread could pass through round r+1's wait using round r's wake-up. The practical
checks 6 threads over 200 rounds, and `pthread_barrier_t` exists for this.

## 7. In the kernel

Kernel code waits with **wait queues**:

```c
wait_event_interruptible(wq, condition);   /* sleeps until condition is true (re-checked in a loop) */
wake_up_interruptible(&wq);
```

`wait_event` is exactly the `while (!cond) sleep` pattern, as a macro. `struct completion` is a semaphore-like "event
happened" primitive (`complete`/`wait_for_completion`), and kernel semaphores (`struct semaphore`) still exist but are
discouraged in favour of mutexes and completions. Topic 30's driver uses a wait queue for blocking reads.

## 8. Pitfalls

* **`if` instead of `while`** around `cond_wait`.
* **Signalling without holding the lock, before changing the state**, so a waiter checks the old state and sleeps forever.
  (Signalling after unlocking is allowed, but change the state under the lock.)
* **Waiting on the condition variable with the wrong mutex**, or with no mutex at all.
* **One CV for different conditions with `signal`** → the wrong thread wakes, and the right one sleeps forever.
* **Forgetting shutdown**: blocked consumers never exit without poison pills or a "closed" flag checked in the loop.
* **Semaphores used as mutexes**, losing ownership (anyone can post), which hides bugs and prevents priority inheritance.

## 9. Check your understanding

1. Why must `pthread_cond_wait` release the mutex atomically with sleeping?
2. What's the difference between Mesa and Hoare semantics, and why does it require a `while` loop?
3. When do you need `broadcast` instead of `signal`?
4. Implement a semaphore with a mutex and a condition variable (then compare with `sync.h`).
5. Why does a bounded buffer need two condition variables (or `broadcast`)?
6. Compare reader-preferring and writer-preferring RW locks.

## 10. Practical

`practical/` (`make test`):

| File | Shows |
|---|---|
| `sync.h` | monitor-style bounded buffer; a counting semaphore from a mutex + CV; a writer-preferring RW lock; a reusable barrier with a generation counter |
| `test_sync.c` | 4×4 producer–consumer, 200,000 items exactly once; semaphore(3) never admits more than 3; readers overlap, writers exclusive, writer not starved; 6 threads × 200 barrier rounds with no early starters |

```bash
make -C topics/11-condition-variables-and-semaphores/practical test
```

## References

* OSTEP ch. 30 "Condition Variables" and ch. 31 "Semaphores".
* Butler Lampson & David Redell, "Experience with Processes and Monitors in Mesa" (*CACM*, 1980).
* C.A.R. Hoare, "Monitors: An Operating System Structuring Concept" (*CACM*, 1974); Edsger Dijkstra, "Cooperating
  Sequential Processes" (1965).
* Allen Downey, *The Little Book of Semaphores* (free; dozens of classic synchronisation puzzles).
* Andrew Birrell, "An Introduction to Programming with Threads" (DEC SRC report 35, 1989).
* `man 3 pthread_cond_wait`, `man 7 sem_overview`; docs.kernel.org on wait queues and completions.
