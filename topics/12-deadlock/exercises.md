# 12 · Exercises — Deadlock

---

## 🟢 Basic

### B1. Which condition?

Which Coffman condition does each technique break? (a) Always lock accounts in increasing account-number order;
(b) acquire all the locks you need with one `lock_all()` call, or none; (c) if the second `trylock` fails, release the
first and retry; (d) use an atomic compare-and-swap instead of a lock.

<details>
<summary>Solution</summary>

(a) Circular wait. (b) Hold and wait. (c) No preemption (you voluntarily give up what you hold). (d) Mutual exclusion
(no exclusive resource is held).
</details>

### B2. Safe or unsafe?

One resource type with 12 instances. Processes: P0 (max 10, holds 5), P1 (max 4, holds 2), P2 (max 9, holds 2).
Available: 3. Is the state safe? What if P2 requests 1 more?

<details>
<summary>Solution</summary>

**Currently:** P1 needs 2 ≤ 3, finishes and releases → 5 available. P0 needs 5 ≤ 5, finishes → 10 available. P2 needs
7 ≤ 10, finishes. **Safe** (P1, P0, P2).

**If P2 gets 1 more:** available 2, P2 holds 3. P1 needs 2 ≤ 2 → finishes, available 4. P0 needs 5 > 4, and P2 needs
6 > 4. Nobody else can finish: **unsafe**. The banker refuses P2's request (it waits), even though an instance is free.
</details>

### B3. Spot the deadlock

```c
void transfer(account *from, account *to, int amt) {
    lock(&from->m); lock(&to->m);
    from->bal -= amt; to->bal += amt;
    unlock(&to->m); unlock(&from->m);
}
```

When can this deadlock? Fix it.

<details>
<summary>Solution</summary>

`transfer(a, b)` and `transfer(b, a)` running at the same time: each takes its `from` lock, then waits for the other's.

**Fix:** a global order, e.g. by account id (or address): lock the lower id first, whichever direction the money goes.
Also handle `from == to` (don't lock the same mutex twice).
</details>

---

## 🟡 Medium

### M1. Five philosophers, other fixes

Besides lock ordering, give two other deadlock-free solutions to the dining philosophers, and their downsides.

<details>
<summary>Solution</summary>

1. **A waiter (semaphore of 4):** at most 4 philosophers may try to eat at once (`sem_wait(&seats)` before taking
   forks). With 5 forks and 4 contenders, at least one can get both forks. Downside: an extra global synchronisation
   point.
2. **Pick up both or none:** under a global mutex, check that both forks are free and take them together; otherwise
   wait on a condition variable (Dijkstra's/Tanenbaum's state-based solution). Downside: a central lock, and individual
   philosophers can starve unless you add fairness.
3. **Asymmetric philosophers:** odd ones take left-then-right, even ones right-then-left. That's a form of ordering, and
   it breaks the cycle.
4. **Chandy–Misra** (for distributed settings): forks are dirty or clean and passed on request, which guarantees fairness.
</details>

### M2. Read a lockdep splat

A kernel log shows:

```text
WARNING: possible circular locking dependency detected
kworker/2:1 is trying to acquire lock: (&dev->lock) at: foo_work+0x20
but task is already holding lock: (&q->mutex) at: process_queue+0x44
which lock already depends on the new lock.
the existing dependency chain (in reverse order) is:
-> #1 (&q->mutex): foo_ioctl+0x90 ... 
-> #0 (&dev->lock): foo_ioctl+0x50 ...
```

What does it mean, and how do you fix it?

<details>
<summary>Solution</summary>

At some point, `foo_ioctl` took `dev->lock` and then `q->mutex` (the existing chain: dev → q). Now a work item holds
`q->mutex`, and is trying to take `dev->lock` (the new edge: q → dev). Together that's a cycle: if `foo_ioctl` and the
worker run at the same time, they can deadlock, although this particular run didn't.

**Fixes:**

- Pick one order (dev → q), and make the worker follow it: take `dev->lock` before `q->mutex`, or restructure the work
  so `dev->lock` isn't needed under `q->mutex`.
- Or move the work that needs `dev->lock` outside the `q->mutex` critical section (collect what to do under q, release
  it, then act).
- Document the order in a comment, so the next change doesn't reintroduce it.
</details>

### M3. Deadlock without locks

Give two examples of deadlock that involve no mutexes at all, in user-space programs.

<details>
<summary>Solution</summary>

1. **Pipes:** a parent writes a large input to a child's stdin pipe, then reads the child's stdout. The child reads a
   little, writes a lot of output, and blocks when the stdout pipe (64 KiB) fills, because the parent isn't reading yet.
   The parent blocks when the stdin pipe fills, because the child isn't reading. Both are blocked forever. (Fix: use
   `poll` on both pipes, or a thread per direction; Python's `communicate()` exists for this.)
2. **Waiting for yourself:** a thread calls `pthread_join(pthread_self())`, or a thread-pool task submits a subtask to
   the same, full pool and waits for its result. If every worker does this, no worker is free to run the subtasks.
3. **Database row locks:** two transactions update rows in opposite orders (the database detects it and aborts one).
</details>

---

## 🔴 Advanced

### A1. Extend the mini lockdep

Add two features of the real lockdep to `lockdep.h`: (a) report recursive locking of the same non-recursive mutex;
(b) **lock classes**: treat all `struct account` locks as one class, so an A→B order between two accounts and B→A between
two other accounts is reported. Discuss the false positives that classes introduce, and how the kernel handles them.

<details>
<summary>Solution</summary>

**(a) Recursive locking:** before locking, scan `ld_held` for the same lock **instance**. If found, report "recursive
locking", because a non-recursive mutex would self-deadlock.

**(b) Lock classes:** give each lock a `class_id` (one per "kind" of lock, e.g. per static initialisation site), and
build the graph between classes instead of instances. Then a thread locking two accounts creates the edge
`account → account`, a **self-loop**, which looks like a cycle even when the code orders the instances correctly (by id).

**The kernel's answer:** **nesting annotations**: `mutex_lock_nested(&b->m, SINGLE_DEPTH_NESTING)` tells lockdep that the
second lock of the same class is taken deliberately, in a known order, so it gets a subclass. Other tools: `lockdep_set_class`
to split a class, and `lock_class_key` per instance group. The trade-off: classes make lockdep generalise from a few runs
to all instances (catching bugs in code paths with different objects), at the cost of needing annotations where the
ordering is by instance.
</details>

### A2. Design a deadlock-free lock manager

You're building a lock manager for a key-value store's transactions, where a transaction may lock any set of keys in
any order, chosen at run time. Compare (a) wait-for-graph detection with victim abort, (b) wound-wait / wait-die
timestamp schemes, and (c) acquiring all keys in sorted order up front.

<details>
<summary>Solution</summary>

- **(a) Detection:** keep a wait-for graph, and check for cycles periodically (or on each wait). Abort a victim (the
  youngest, or the one with the least work) and retry it. **Pros:** maximum concurrency, and aborts only when a deadlock
  actually happens. **Cons:** the detection cost; and in distributed stores, a global wait-for graph is hard (timeouts are
  often used instead).
- **(b) Timestamp schemes** (no detection needed): each transaction gets a start timestamp. **Wait-die:** an older
  transaction may wait for a younger one; a younger one requesting a lock held by an older one is aborted ("dies") and
  retried with the same timestamp. **Wound-wait:** an older transaction "wounds" (aborts) the younger holder; a younger
  one waits. No cycle can form, because waits only go in one direction of age, and keeping the original timestamp on
  restart prevents starvation. **Cons:** some aborts that a detector would not have needed. Used by Spanner (wound-wait).
- **(c) Sorted up-front locking:** deadlock-free by ordering, with no aborts at all. **But** it requires knowing the full
  key set before starting (fine for single-shot transactions; Calvin-style deterministic databases do this). It can't
  handle read-then-decide transactions without a reconnaissance phase.

**Recommendation:** (c) when the key set is known, otherwise (b) in a distributed setting, or (a) on a single node.
</details>
