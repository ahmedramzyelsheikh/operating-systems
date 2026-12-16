# 11 · Exercises — Condition variables, semaphores and monitors

---

## 🟢 Basic

### B1. while, not if

```c
pthread_mutex_lock(&m);
if (count == 0) pthread_cond_wait(&not_empty, &m);
item = buf[--count];
pthread_mutex_unlock(&m);
```

Give an interleaving with two consumers and one producer where this reads `buf[-1]`.

<details>
<summary>Solution</summary>

1. Consumer C1 finds `count == 0` and waits.
2. The producer adds an item (`count = 1`) and signals: C1 becomes runnable, but doesn't run yet.
3. Consumer C2 arrives, takes the lock, sees `count == 1`, takes the item: `count = 0`.
4. C1 finally re-acquires the lock and continues **after the `if`** without re-checking: `buf[--count]` reads `buf[-1]`.

With `while`, C1 re-checks, sees 0, and waits again. Spurious wake-ups cause the same bug even without C2.
</details>

### B2. Semaphore initial values

What initial value gives each behaviour? (a) mutual exclusion; (b) thread B must not start until thread A finishes its
setup; (c) at most 5 concurrent database connections; (d) a buffer with 10 slots (two semaphores).

<details>
<summary>Solution</summary>

(a) 1. (b) 0: A posts after setup, B waits. (c) 5. (d) `empty = 10` (free slots) and `full = 0` (filled slots), plus a
mutex (or a binary semaphore) for the indices.
</details>

### B3. Ordering with semaphores

Three threads print "A", "B" and "C" respectively. Use semaphores so the output is always "ABC".

<details>
<summary>Solution</summary>

`sem_t ab = 0, bc = 0;`

- Thread A: `print("A"); sem_post(&ab);`
- Thread B: `sem_wait(&ab); print("B"); sem_post(&bc);`
- Thread C: `sem_wait(&bc); print("C");`

Each 0-initialised semaphore is a "happens-before" edge.
</details>

---

## 🟡 Medium

### M1. One condition variable

Rewrite the bounded buffer with a **single** condition variable for both "not full" and "not empty", using
`pthread_cond_signal`. Show how it can deadlock with 1 producer and 2 consumers, and how `broadcast` fixes it.

<details>
<summary>Solution</summary>

With one CV, a `signal` may wake a thread of the **wrong kind**:

1. The buffer is empty. Consumers C1 and C2 both wait on `cv`.
2. The producer puts one item (the buffer has capacity 1), signals (waking C1), then tries to put another: the buffer
   is full, so it waits on `cv`.
3. C1 takes the item and signals, intending to wake the producer, but the signal wakes **C2**.
4. C2 finds the buffer empty and waits. Now the producer, C1 (looping back) and C2 are all waiting: **deadlock**.

**Fix:** `pthread_cond_broadcast` (everyone wakes and re-checks their own condition), or, better, two condition
variables so each signal targets the right kind of waiter.
</details>

### M2. Writer starvation

With glibc's default reader-preferring `pthread_rwlock_t`, a configuration-reload writer never gets in on a busy
server. Explain why, and give two fixes.

<details>
<summary>Solution</summary>

Reader preference lets a new reader acquire the lock whenever **any** reader holds it. With overlapping readers there's
never a moment with zero readers, so the writer waits forever.

**Fixes:**

1. `pthread_rwlockattr_setkind_np(&attr, PTHREAD_RWLOCK_PREFER_WRITER_NONRECURSIVE_NP)`, or a writer-preferring lock like
   the practical's.
2. **Avoid the lock for read-mostly configuration:** build the new config, then publish it with an atomic pointer swap
   (RCU-style), so readers take a reference to the current version. Old versions are freed when no reader uses them
   (reference counting, or a grace period) (topic 13).
</details>

### M3. The sleeping barber

A barbershop has one barber chair and N waiting chairs. Customers arrive; if all chairs are full, they leave. The barber
sleeps when there are no customers. Write the solution with semaphores or a monitor.

<details>
<summary>Solution</summary>

**Monitor version:**

```c
mutex m; cond customer_ready, barber_ready, haircut_done;
int waiting = 0, barber_free = 0, done = 0;

customer():
  lock(m);
  if (waiting == N) { unlock(m); return; }            // shop full: leave
  waiting++; signal(customer_ready);
  while (!barber_free) wait(barber_ready, m);
  barber_free = 0; waiting--;
  while (!done) wait(haircut_done, m);
  done = 0;
  unlock(m);

barber():
  loop:
    lock(m);
    while (waiting == 0) wait(customer_ready, m);     // sleep when there are no customers
    barber_free = 1; signal(barber_ready);
    unlock(m);
    cut_hair();
    lock(m); done = 1; signal(haircut_done); unlock(m);
```

(Hand-over flags like `barber_free` and `done` make the handshake explicit. With multiple barbers you'd use counters.)
The classic semaphore version uses `customers` (0), `barber` (0) and a mutex protecting `waiting` (Downey's book,
§5.2).
</details>

---

## 🔴 Advanced

### A1. A thread pool

Design a fixed-size thread pool with `submit(task)`, `shutdown()` (finish queued tasks, then stop) and
`shutdown_now()` (drop queued tasks). Which conditions do you need, and how do you avoid lost wake-ups and stuck workers?

<details>
<summary>Solution</summary>

**State under one mutex:** a task queue, a `state` (RUNNING, SHUTDOWN, STOP), and an active-worker count.

- **Workers:** `while (queue empty && state == RUNNING) wait(not_empty);`. Then: if `state == STOP`, or the queue is empty
  and `state == SHUTDOWN`, exit. Otherwise pop a task, unlock, run it, and loop.
- **`submit`:** reject if not RUNNING; push, `signal(not_empty)`. With a bounded queue, also
  `while (full) wait(not_full);`.
- **`shutdown`:** set SHUTDOWN, `broadcast(not_empty)` (wake **all** idle workers, so they see the new state), then join
  the workers.
- **`shutdown_now`:** set STOP, clear the queue, broadcast, join.

**Pitfalls avoided:**

- State is always changed under the mutex before signalling: no lost wake-ups.
- Broadcast on state changes: every waiter re-checks.
- Tasks run outside the lock, so a slow task doesn't block `submit`.
- A task that throws or exits must not kill its worker silently.
</details>

### A2. Futex-based condition variable

How does glibc implement `pthread_cond_wait` on top of futexes, and why was the original implementation's design
replaced in glibc 2.25 (the "new condvar")?

<details>
<summary>Solution</summary>

**Basic idea:** the condition variable holds a sequence counter. A waiter reads the counter, releases the mutex, then
`futex_wait(&seq, value_read)`. A signaller increments the counter and calls `futex_wake(&seq, 1)`. If the signal came
between the unlock and the futex wait, the counter changed, so `futex_wait` returns immediately (no lost wake-up).

**Why glibc replaced it (2.25, 2017):** the old design could let a waiter that arrived **after** a signal consume that
signal, instead of a waiter that was already blocked. That violated POSIX's requirement that a signal wakes a thread
blocked **at the time** of the signal, and caused hard-to-reproduce bugs. The new algorithm (by Torvald Riegel) groups
waiters into two alternating groups (G1/G2) with 64-bit sequence counters, so signals are only consumed by waiters
that were already eligible. It also removed an internal lock on the signal path.

The lesson: even with Mesa semantics and `while` loops, **which** waiter a signal wakes can matter for correctness
guarantees and for fairness.
</details>
