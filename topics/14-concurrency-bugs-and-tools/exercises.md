# 14 · Exercises — Concurrency bugs and tools

---

## 🟢 Basic

### B1. Classify the bug

(a) A cache returns an entry, another thread evicts and frees it, then the first thread reads it. (b) A thread signals
"done" before writing the result. (c) Two threads each `lock(a); lock(b)` and `lock(b); lock(a)`. (d) `if (!map.contains(k))
map.put(k, v);` from two threads.

<details>
<summary>Solution</summary>

(a) An **atomicity violation** (lookup-then-use isn't atomic with respect to eviction), causing a use-after-free.
(b) An **order violation** (the result must be written before "done" is published). (c) A **deadlock** (lock-order
inversion). (d) An **atomicity violation** (check-then-act); the fix is an atomic `putIfAbsent` or a lock around both.
</details>

### B2. Will TSan report it?

Thread A writes `x = 1`, then unlocks mutex M. Later, thread B locks M and reads `x`. Is that a race? What if B reads
`x` **without** locking M, but only after A has finished (B started a second later)?

<details>
<summary>Solution</summary>

**First case:** no race. Unlock → lock on the same mutex creates a happens-before edge from A's write to B's read.

**Second case:** TSan **reports a race** (unless something else creates happens-before, such as a join or a
release/acquire flag). A second of wall-clock time is not synchronization: the compiler and the CPU give no guarantee
that B sees A's write. TSan is right, even though the program "worked".
</details>

### B3. Benign?

A statistics counter `long requests` is incremented without synchronization by many threads, and occasionally read for
a dashboard. "Losing a few counts is fine." Why is this still worth fixing, and what's the cheapest fix?

<details>
<summary>Solution</summary>

It's undefined behaviour in C/C++: the compiler may assume no other thread touches `requests`, so it can keep it in a
register, combine increments, or (on 32-bit systems for 64-bit values) produce torn reads. TSan reports it, burying real
races in noise.

**Cheapest fix:** `atomic_fetch_add_explicit(&requests, 1, memory_order_relaxed)`. That's the same instruction cost as
a plain locked increment, with defined behaviour. For high contention, use per-thread counters (topic 10).
</details>

---

## 🟡 Medium

### M1. Find the bug in this lazy initialisation

```c
static struct table *t;
struct table *get(void) {
    if (!t) {
        pthread_mutex_lock(&m);
        if (!t) t = build_table();
        pthread_mutex_unlock(&m);
    }
    return t;
}
```

<details>
<summary>Solution</summary>

This is **double-checked locking**, broken without atomics. The first `if (!t)` reads `t` without synchronization:

- It's a data race with the write inside the lock.
- A thread can see `t` non-NULL **before** the stores that built the table are visible (the compiler or CPU can make
  the pointer store visible before the table contents). It then uses a half-built table.

**Fixes:** make `t` atomic, with an acquire load on the fast path and a release store when publishing; or use
`pthread_once`/`call_once`; or a C++ function-local static (thread-safe since C++11).
</details>

### M2. Reproduce a rare crash

A service crashes about once a day with a corrupted linked list. You suspect a race. Describe a plan to find it within
a day, not a month.

<details>
<summary>Solution</summary>

1. **Build with ThreadSanitizer**, and run the integration tests and a load test against it. TSan reports races that
   didn't crash, so one run that exercises the code path is usually enough.
2. **Build with AddressSanitizer** separately: list corruption often shows up as a use-after-free or out-of-bounds write
   first.
3. **Increase interleavings:** many threads, more cores, `rr record --chaos` (randomises scheduling, and records a
   failing run for deterministic replay), or random small delays injected around the list operations.
4. **Narrow it down:** add assertions on list invariants (prev/next consistency) after each operation, so the crash
   happens at the corruption, not later.
5. **Review the code paths** that touch the list for missing locks, lock-free shortcuts, and callbacks that run without
   the lock.

Once found, add a regression test that runs under TSan in CI.
</details>

### M3. KCSAN

How does KCSAN find data races in the kernel without instrumenting every access with vector clocks, and why does that
make it probabilistic?

<details>
<summary>Solution</summary>

KCSAN uses **soft watchpoints**: occasionally (sampled), an instrumented access sets up a watchpoint on its address,
then **delays** for a few microseconds. If another CPU accesses the same address during the delay (detected through the
watchpoint check in its own instrumentation), and at least one access is a plain write, that's a race. KCSAN also
compares the value before and after the delay, to catch writes from uninstrumented code.

**Probabilistic** because it only watches a sample of accesses, for a short time window: a race whose accesses are far
apart in time, or rare, may not be caught on a given run. In exchange, the overhead is low enough to run on syzkaller
fuzzing farms continuously, which has found thousands of kernel races.
</details>

---

## 🔴 Advanced

### A1. Thread-safety annotations

Annotate a small C++ (or Clang C) bank account class with Clang's thread-safety attributes (`GUARDED_BY`, `REQUIRES`,
`ACQUIRE`/`RELEASE`), and show which mistakes the compiler now catches. What can't it catch?

<details>
<summary>Solution</summary>

```cpp
class Account {
  Mutex mu;
  long balance GUARDED_BY(mu);
public:
  void deposit(long n) { MutexLock l(&mu); balance += n; }      // OK
  long peek() { return balance; }                                // warning: reading 'balance' requires holding 'mu'
  void add_locked(long n) REQUIRES(mu) { balance += n; }
  void bad() { add_locked(1); }                                  // warning: calling 'add_locked' requires holding 'mu'
};
```

Compile with `-Wthread-safety` (Clang). **Caught at compile time:** accessing guarded data without the lock, calling
functions without their required locks, double acquisition, releasing a lock you don't hold, and (with `ACQUIRED_BEFORE`
annotations) some lock-order violations.

**Not caught:** races on unannotated data, atomics used with the wrong memory order, races through pointer aliasing
the analysis can't follow, and dynamic lock choice (locking `accounts[i].mu` by index). It's a complement to TSan, not a
replacement. Rust takes the idea further, making unsynchronised sharing a type error by default.
</details>

### A2. Design a concurrency test strategy

For a team shipping a multithreaded C++ storage engine, design the concurrency testing strategy: which tools run
where (per commit, nightly, release), and what each catches.

<details>
<summary>Solution</summary>

- **Compile time (every build):** `-Wthread-safety` annotations on all lock-protected state; lints banning raw
  `std::thread` without an owner, and sleeps in tests.
- **Per commit (CI):** unit and integration tests under **TSan** and **ASan** (separate builds), with tests designed to
  run operations concurrently (many threads hammering the same keys). Fail the build on any report; no blanket
  suppressions.
- **Nightly:** long stress runs (hours) with random operation mixes, on many-core machines **and Arm** (weaker memory
  model); fault injection (crashes, disk errors) combined with concurrency; `rr --chaos` runs that save recordings of any
  failure.
- **Model checking:** lock-free components (queues, epoch reclamation) verified with GenMC/CDSChecker at small sizes;
  the protocol design (replication, recovery) modelled in TLA+.
- **Release:** a soak test at production-like load, with invariant checkers (checksums, cross-checks of indexes).
- **In production:** assertions on invariants (cheap ones left on), crash dumps with all thread stacks, and lock-hold
  time metrics to spot contention and deadlock risk.

Each layer catches what the previous one can't: annotations catch missing locks cheaply, TSan catches races in exercised
paths, stress catches what's rare, and model checking covers the interleavings nobody would think to test.
</details>
