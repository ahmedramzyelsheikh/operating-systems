# 13 · Memory models and lock-free programming

> Locks hide a disturbing fact: CPUs and compilers **reorder memory operations**. Code that looks obviously correct,
> such as setting a flag after writing data, can be seen in a different order by another core. This topic explains why
> (store buffers, caches, compiler optimisations), the C11/C++11 memory model that tames it (atomics, memory orders,
> fences, happens-before), how locks provide ordering for free, and how to build **lock-free** structures when locks
> are too slow: single-producer/single-consumer rings, the Treiber stack and the **ABA problem**, seqlocks, and the
> Linux kernel's **RCU**.
> Practical: a store-buffering litmus test that catches a real x86 CPU violating sequential consistency tens of
> thousands of times (and never with fences), plus an SPSC ring, a tagged Treiber stack and a seqlock, tested under
> concurrency.

---

## 1. Sequential consistency, and why hardware doesn't give it

**Sequential consistency** (Lamport, 1979): the result is as if all threads' operations were interleaved in some single
order that respects each thread's program order. It's what most people assume, and what no modern CPU provides by
default, because it's slow.

The **store-buffering** litmus test:

```text
x = y = 0
Thread 1:  x = 1;  r1 = y;        Thread 2:  y = 1;  r2 = x;
```

Under SC, at least one thread sees the other's store, so `r1 = r2 = 0` is impossible. On real hardware it happens. In
the practical, an x86 CPU produced it in **~34% of 200,000 runs**:

```text
store buffering, 200000 runs:
  relaxed (no fence):  r1 = r2 = 0 observed 69430 times
  seq_cst fence:       r1 = r2 = 0 observed 0 times
```

```mermaid
flowchart LR
  subgraph Core1
    S1["store x=1 → store buffer"] --> L1["load y: from cache → 0"]
  end
  subgraph Core2
    S2["store y=1 → store buffer"] --> L2["load x: from cache → 0"]
  end
  SB1[(store buffer 1: x=1)] -.drains later.-> MEM[(memory)]
  SB2[(store buffer 2: y=1)] -.drains later.-> MEM
```

Each store waits in its core's **store buffer**, while the next load reads the old value from the cache. A full fence
(`mfence` on x86, emitted for `atomic_thread_fence(memory_order_seq_cst)`) makes the core drain its store buffer before
the load.

## 2. Hardware memory models

| Architecture | Model | Reorderings allowed |
|---|---|---|
| x86-64 | TSO (total store order) | Only store → later load (store buffering) |
| Arm64, RISC-V (RVWMO), POWER | Weak | Almost any reordering of independent accesses |

Code that "works" on x86 can fail on Arm (phones, Apple silicon, Graviton servers). The C11 memory model lets you
write portable code, and the compiler emits the right instructions or barriers for each architecture.

**Compilers reorder too:** they keep values in registers, hoist loads out of loops, and merge or move stores, as long
as a single thread can't tell. That's why a plain `while (!flag) {}` can loop forever (the load is hoisted), and why
`volatile` isn't enough for synchronization (topic 10).

## 3. The C11 memory model

Atomic types (`_Atomic`, `atomic_int`) with an explicit **memory order** on each operation:

| Order | Guarantees | Typical use |
|---|---|---|
| `relaxed` | Atomicity only; no ordering with other variables | Counters, statistics |
| `acquire` (loads) | Later accesses can't move before it | Reading a published flag or pointer |
| `release` (stores) | Earlier accesses can't move after it | Publishing data |
| `acq_rel` (RMW) | Both | Locks, reference counts |
| `seq_cst` (the default) | A single total order of all seq_cst operations, plus acquire/release | When in doubt; SB-like patterns |

**Release/acquire is the key pattern:** if thread B's acquire load reads the value written by thread A's release store,
then **everything A did before the release happens-before everything B does after the acquire**:

```c
/* producer */                         /* consumer */
data = 42;                             while (!atomic_load_explicit(&ready, memory_order_acquire)) {}
atomic_store_explicit(&ready, 1,       assert(data == 42);   // guaranteed
                      memory_order_release);
```

Locks are built on exactly this: lock = acquire, unlock = release. That's why code inside critical sections needs no
extra fences: **a correctly used mutex gives you sequential consistency for the data it protects.**

**Data races are undefined behaviour:** if two threads access a non-atomic variable concurrently, and at least one
writes, the program's behaviour is undefined, not just "racy". Use atomics or locks for every shared access.

## 4. Lock-free and wait-free

| Progress guarantee | Meaning |
|---|---|
| Blocking (locks) | A stalled thread holding the lock stops everyone |
| **Lock-free** | Some thread always makes progress, even if others stall |
| **Wait-free** | Every thread completes in a bounded number of steps |

Lock-free structures avoid convoys, priority inversion and deadlock, and work in contexts where blocking is forbidden
(signal handlers, interrupt handlers, real-time threads). They are hard to get right, and not automatically faster:
contended CAS loops still bounce cache lines.

## 5. Single-producer/single-consumer ring

The simplest and most useful lock-free structure: one thread only writes `tail`, the other only writes `head`, and the
data slot is written **before** the index that publishes it (release), and read **after** the index is seen (acquire).
No CAS needed. The indices sit on separate cache lines to avoid false sharing. Used by io_uring's submission and
completion rings (topic 27), network drivers' descriptor rings, audio pipelines and logging.

## 6. The Treiber stack and ABA

A lock-free stack: push and pop with compare-and-swap on the head pointer.

**The ABA problem:** thread 1 reads head = A (next = B), and is preempted. Thread 2 pops A, pops B, and pushes A back
(head = A again, but now A's next is something else). Thread 1's CAS(head: A → B) **succeeds**, because the head still
equals A, and installs B, a node that's no longer on the stack.

**Fixes:**

* **Tagged pointers:** pair the pointer with a counter that changes on every update, so A-with-tag-5 ≠ A-with-tag-7
  (the practical packs a 32-bit tag and a 32-bit node index into one 64-bit word; with real pointers you need a
  double-width CAS (`cmpxchg16b`) or spare pointer bits).
* **Safe memory reclamation:** hazard pointers, epoch-based reclamation, or RCU make sure a node isn't reused while some
  thread might still hold a reference to it.
* **LL/SC** architectures (Arm, RISC-V) detect any write to the location, but not ABA through memory reuse.

## 7. Seqlocks

For data that's read often and written rarely by a single writer: the writer increments a sequence counter (odd = in
progress), writes, and increments it again. Readers read the counter, the data, and the counter again, and retry if it
was odd or changed. Readers never block the writer, and never write shared memory. The kernel uses seqlocks for the
time of day (`jiffies`/`timekeeper`), which is why `clock_gettime` in the vDSO is so fast (topic 03). The practical's
readers never see a torn pair across 2 million reads.

## 8. RCU: read-copy-update

Linux's signature synchronization mechanism (Paul McKenney et al.), used thousands of times in the kernel:

* **Readers** take no lock and execute no atomic instructions: `rcu_read_lock()`, then `rcu_dereference(p)`.
* **Writers** make a **copy**, modify it, then publish it with one pointer store (`rcu_assign_pointer`, a release).
* The old version is freed only after a **grace period**: once every CPU has passed through a quiescent state (a
  context switch, idle, user mode), no reader can still hold a reference. `synchronize_rcu()` waits for it, and
  `call_rcu()` schedules the free asynchronously.

```mermaid
sequenceDiagram
  participant R as Readers (no locks)
  participant W as Writer
  W->>W: copy old → new, modify new
  W->>R: rcu_assign_pointer(p, new) — readers now see new
  Note over R: readers already inside still use old
  W->>W: synchronize_rcu() — wait for all pre-existing readers
  W->>W: kfree(old)
```

Read-mostly data (routing tables, the module list, file-descriptor tables, dentry caches) scales perfectly with RCU.
Writers pay with copying and delayed reclamation. User-space RCU exists as **liburcu**.

## 9. Kernel memory barriers

The kernel predates C11, and has its own model (the Linux-Kernel Memory Model, LKMM, formalised with herd7):
`READ_ONCE`/`WRITE_ONCE` (stop the compiler from tearing or fusing accesses), `smp_mb()`/`smp_rmb()`/`smp_wmb()` (fences),
`smp_store_release`/`smp_load_acquire`, and the `atomic_t` API. The kernel's `tools/memory-model` directory lets you run
litmus tests against the model.

## 10. Pitfalls

* **Using `relaxed` for a flag that publishes data.** Use release/acquire.
* **Plain (non-atomic) accesses to shared data**: undefined behaviour, and the compiler will exploit it.
* **Freeing nodes in lock-free structures** while another thread may still read them (use-after-free) — reclamation is
  the hard part.
* **Assuming x86 behaviour is portable.**
* **Lock-free code without a model checker or stress tests on weak hardware** (use CDSChecker/GenMC, herd7, TSan,
  and run on Arm).
* **Writing lock-free code when a mutex would do.** Measure first.

## 11. Check your understanding

1. Explain the store-buffering result r1 = r2 = 0. Which hardware structure causes it?
2. What do acquire and release guarantee? Why don't critical sections need extra fences?
3. What's the difference between lock-free and wait-free?
4. Why does an SPSC ring need no compare-and-swap?
5. Describe the ABA problem, and two fixes.
6. How do RCU readers avoid locks, and when can a writer free the old version?

## 12. Practical

`practical/` (`make test`):

| File | Shows |
|---|---|
| `lockfree.h` | an SPSC ring (release/acquire, padded indices); a Treiber stack with tagged indices; a seqlock |
| `litmus.c` | the store-buffering litmus test, with and without a seq_cst fence |
| `test_lockfree.c` | 5M values in order through the SPSC ring; 4 threads churning the stack with nothing lost or duplicated; no torn seqlock reads; zero SB violations with fences |

```bash
make -C topics/13-memory-models-and-lock-free/practical test
topics/13-memory-models-and-lock-free/practical/bin/litmus
```

## References

* Jeff Preshing's blog (preshing.com): "Memory Reordering Caught in the Act", "Acquire and Release Semantics", "An
  Introduction to Lock-Free Programming".
* Paul McKenney, *Is Parallel Programming Hard, And, If So, What Can You Do About It?* (free; RCU and memory ordering);
  docs.kernel.org, "What is RCU?" and `tools/memory-model`.
* Maurice Herlihy & Nir Shavit, *The Art of Multiprocessor Programming*, 2nd ed.; Herlihy, "Wait-Free Synchronization"
  (TOPLAS 1991).
* R. Kent Treiber, "Systems Programming: Coping with Parallelism" (IBM, 1986).
* Leslie Lamport, "How to Make a Multiprocessor Computer That Correctly Executes Multiprocess Programs" (1979).
* Hans Boehm & Sarita Adve, "Foundations of the C++ Concurrency Memory Model" (PLDI 2008); Russ Cox, "Memory Models"
  (research.swtch.com, 2021).
* Jade Alglave et al., "Frightening Small Children and Disconcerting Grown-ups: Concurrency in the Linux Kernel"
  (ASPLOS 2018, the LKMM).
