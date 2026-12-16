# 10 · Exercises — Race conditions and locks

---

## 🟢 Basic

### B1. Find the race

```c
if (balance >= amount) {    // thread-safe?
    balance -= amount;
}
```

Two threads withdraw 80 from a balance of 100 at the same time. What can happen?

<details>
<summary>Solution</summary>

Both threads can pass the check (both read 100 ≥ 80) before either subtracts. Then both subtract, and the balance
becomes −60 (or 20, if one subtraction is lost too). This is a **check-then-act** race: the check and the action must be
in the same critical section (or done as one atomic compare-and-swap loop).
</details>

### B2. Which lock?

Choose a spinlock, a sleeping mutex, or no lock (an atomic) for: (a) incrementing a statistics counter; (b) updating a
linked list that is modified while holding the lock for ~50 ns; (c) a section that writes to a log file; (d) data shared
between the kernel's interrupt handler and process context.

<details>
<summary>Solution</summary>

(a) **An atomic** (`atomic_fetch_add`), or a per-thread counter summed on read. (b) **A sleeping mutex** in user space:
uncontended it's as cheap as a spinlock, and it doesn't waste a time slice if the holder is preempted. (A kernel
spinlock is fine in the kernel.) (c) **A sleeping mutex**, never a spinlock around I/O. (d) In the kernel, a **spinlock
with interrupts disabled** (`spin_lock_irqsave`): the interrupt handler can't sleep.
</details>

### B3. volatile

A colleague says: "I made the counter `volatile`, so it's thread-safe now." Explain why that's wrong.

<details>
<summary>Solution</summary>

`volatile` forces the compiler to perform each load and store, but `counter++` is still three separate steps (load,
add, store), with no atomicity, and no ordering guarantees relative to other variables on other CPUs. The practical's
racy counter **is** `volatile`, and still loses 77% of its updates. Use `_Atomic`/`atomic_fetch_add` or a lock.
</details>

---

## 🟡 Medium

### M1. Why does the futex check the value?

`futex(addr, FUTEX_WAIT, 2)` sleeps only if `*addr == 2`. Describe the lost wake-up that would happen if the kernel just
slept unconditionally.

<details>
<summary>Solution</summary>

1. The waiter sees state 2 (contended), and decides to sleep.
2. **Before it enters the kernel**, the holder unlocks: it sets the state to 0, and calls `FUTEX_WAKE`. Nobody is
   sleeping yet, so the wake does nothing.
3. The waiter now calls `FUTEX_WAIT` and sleeps **forever**, because the wake-up already happened.

With the value check, step 3 sees `*addr == 0 ≠ 2`, returns immediately, and the waiter retries the lock. The kernel
does the check and the enqueue atomically under its own hash-bucket lock, so no wake can slip in between.
</details>

### M2. Read the benchmark

In `lockbench`, the ticket lock is the slowest under contention, although it's the fairest. Explain why fairness costs
throughput here.

<details>
<summary>Solution</summary>

The ticket lock must hand the lock to the **next ticket holder**, a specific thread, which may be on a distant core,
or not even running (preempted, or descheduled while spinning). Every waiter also spins on the same `serving` line, so
each release invalidates all their caches.

An unfair lock (TAS, or a futex mutex) lets whichever thread is **already running, with the line in its cache**, take the
lock again immediately: the lock stays on one core for a burst of iterations, with far fewer line transfers.
Throughput goes up, but individual waiters can starve. Linux's qspinlock (MCS) keeps fairness while giving each waiter
its own line to spin on.
</details>

### M3. Fix the contention

A web server keeps request counters in a global `struct stats { long requests; long errors; pthread_mutex_t lock; }`, and
`perf` shows 30% of CPU time in the lock with 32 threads. Propose two fixes.

<details>
<summary>Solution</summary>

1. **Per-thread (or per-CPU) counters**: each thread increments its own padded slot with no synchronization, and a
   reader sums all slots when stats are requested. This removes the contention and the line bouncing completely.
2. **Atomics** instead of the mutex (`atomic_fetch_add` with relaxed ordering): much cheaper than lock + unlock, but the
   cache line still bounces between cores under heavy load. Put `requests` and `errors` on separate lines.
3. If you need consistent snapshots of several counters, use a seqlock, or accept slightly inconsistent sums.

The Linux kernel's `percpu_counter` and SNMP MIB counters use the per-CPU approach.
</details>

---

## 🔴 Advanced

### A1. Build an MCS lock

Implement an MCS queue lock: each waiter has a node `{ next, locked }`. Acquire: swap yourself into the tail; if there was
a predecessor, link in and spin on **your own** node's `locked`. Release: if there's no successor, CAS the tail back to
NULL; otherwise set the successor's `locked = 0`. Why does it scale better than a ticket lock?

<details>
<summary>Solution</summary>

```c
struct mcs_node { _Atomic(struct mcs_node *) next; atomic_int locked; };
typedef _Atomic(struct mcs_node *) mcs_lock;

void mcs_acquire(mcs_lock *l, struct mcs_node *me) {
    me->next = NULL; me->locked = 1;
    struct mcs_node *prev = atomic_exchange(l, me);        // join the queue
    if (prev) {
        atomic_store(&prev->next, me);
        while (atomic_load_explicit(&me->locked, memory_order_acquire)) cpu_relax();
    }
}
void mcs_release(mcs_lock *l, struct mcs_node *me) {
    struct mcs_node *succ = atomic_load(&me->next);
    if (!succ) {
        struct mcs_node *expect = me;
        if (atomic_compare_exchange_strong(l, &expect, NULL)) return;   // no one waiting
        while (!(succ = atomic_load(&me->next))) cpu_relax();           // a successor is linking in
    }
    atomic_store_explicit(&succ->locked, 0, memory_order_release);
}
```

**Why it scales:** each waiter spins on **its own** node (a line no one else writes), so a release touches exactly one
waiter's cache line, instead of invalidating every spinner's copy. It's FIFO-fair, like the ticket lock. Linux's
qspinlock is an MCS variant compressed into 4 bytes.
</details>

### A2. Priority inversion

On a real-time system, a high-priority thread H waits for a mutex held by low-priority L, while a medium-priority thread
M (which doesn't need the lock) runs and keeps L from running. Explain the problem, a famous real incident, and how
Linux futexes address it.

<details>
<summary>Solution</summary>

**Priority inversion:** H is effectively blocked by M, a lower-priority thread, for an unbounded time, because L never
gets CPU time to release the lock.

**Incident:** the Mars Pathfinder lander (1997) kept resetting: a high-priority bus-management task waited for a mutex
held by a low-priority meteorological task, while medium-priority communication tasks ran. A watchdog saw the
high-priority task miss its deadline, and reset the system. The fix, uploaded remotely, was to enable priority
inheritance on that VxWorks mutex.

**Linux:** **PI futexes** (`FUTEX_LOCK_PI`, used by `pthread_mutexattr_setprotocol(PTHREAD_PRIO_INHERIT)`). While H
waits, the kernel boosts L to H's priority, so M can't preempt it. When L releases the lock, its priority drops back.
The kernel's rt_mutex implements this, and PREEMPT_RT uses it for almost all kernel locks (topic 38).
</details>
