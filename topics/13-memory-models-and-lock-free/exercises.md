# 13 · Exercises — Memory models and lock-free programming

---

## 🟢 Basic

### B1. Which order?

Choose the weakest correct memory order: (a) a global request counter read only for statistics; (b) a `ready` flag set
after filling a buffer; (c) the consumer's read of that flag; (d) incrementing a reference count; (e) decrementing it,
when the thread reaching zero frees the object.

<details>
<summary>Solution</summary>

(a) `relaxed`. (b) `release` on the store. (c) `acquire` on the load. (d) `relaxed` (taking an extra reference
doesn't publish anything). (e) `release` on the decrement, plus an `acquire` fence (or `acq_rel`) by the thread that
reaches zero, so it sees every other thread's writes to the object before freeing it. That's how `std::shared_ptr` and
the kernel's `refcount_t` work.
</details>

### B2. The broken flag

```c
int data; int ready = 0;               // plain variables
/* T1 */ data = 42; ready = 1;
/* T2 */ while (!ready) {} printf("%d", data);
```

List two distinct things that can go wrong.

<details>
<summary>Solution</summary>

1. **The compiler** can hoist `ready`'s load out of the loop (it sees no writes in T2), so T2 loops forever. It can also
   reorder `data = 42` after `ready = 1` in T1.
2. **The CPU** (on Arm, POWER or RISC-V) can make the store to `ready` visible before the store to `data`, so T2 prints
   0 or garbage.

Also, formally, it's a data race: undefined behaviour. **Fix:** `atomic_int ready`, with a release store and an
acquire load.
</details>

### B3. x86 vs Arm

Which reorderings can you observe on x86 (TSO) between: (a) store then store; (b) load then load; (c) load then store;
(d) store then load (different addresses)?

<details>
<summary>Solution</summary>

On x86, only **(d)**: a store followed by a load from a different address can appear reordered (store buffering),
exactly what the litmus test shows. (a), (b) and (c) keep program order. On Arm and RISC-V, all four can be reordered
unless dependencies or barriers prevent it.
</details>

---

## 🟡 Medium

### M1. Message passing litmus

The **message passing** (MP) litmus test: T1: `x = 1; y = 1;` and T2: `r1 = y; r2 = x;`. Is `r1 = 1, r2 = 0` possible on
x86? On Arm? Which orders on which accesses forbid it portably?

<details>
<summary>Solution</summary>

**x86:** no. TSO keeps store→store and load→load order, so if T2 sees `y = 1`, it also sees `x = 1`.

**Arm/RISC-V/POWER:** yes. The two stores can become visible out of order, or the two loads can be satisfied out of
order.

**Portable fix:** a **release** store to `y` in T1, and an **acquire** load of `y` in T2 (`x` can stay relaxed, or even a
plain variable). This is exactly the SPSC ring's slot-then-index pattern. Modify `litmus.c` to try it: on x86 you'll
never see the outcome either way, which is why testing only on x86 proves nothing.
</details>

### M2. ABA, step by step

Show an interleaving in which an **untagged** Treiber stack loses a node, and explain how the tag prevents it.

<details>
<summary>Solution</summary>

The stack is A → B → C (head = A).

1. T1 starts `pop`: reads head = A, next = B. It's preempted before the CAS.
2. T2 pops A (head = B), pops B (head = C), then pushes A back (A.next = C, head = A).
3. T1 resumes: CAS(head, expected A, new B) **succeeds**, because head is A again. Now head = B, but B was popped and
   is owned by T2 (maybe already freed or reused). C is lost from the stack, and B is in two places.

**With tags:** T1 read (A, tag 5). T2's three operations moved the head through tags 6, 7 and 8. T1's CAS expects
(A, 5) but finds (A, 8): it **fails**, re-reads, and retries correctly.
</details>

### M3. RCU in user space

Using liburcu (or by reasoning), design a read-mostly configuration object for a multithreaded server: readers on every
request, a writer on reload. What happens to readers during a reload, and when is the old config freed?

<details>
<summary>Solution</summary>

**Design:** a global `struct config *cfg` (an `_Atomic` pointer).

- **Readers:** `rcu_read_lock(); struct config *c = rcu_dereference(cfg); use(c); rcu_read_unlock();`. They don't block,
  don't write shared cache lines, and scale perfectly with cores.
- **Writer (reload):** build `new` completely, then `old = rcu_xchg_pointer(&cfg, new)` (a release). Then either
  `synchronize_rcu()` (wait until every reader that might have seen `old` has left its read-side critical section) and
  `free(old)`, or `call_rcu(&old->rcu_head, free_cb)` to free it asynchronously.

**During the reload:** readers that started before the swap keep using `old` consistently. New readers see `new`.
Nobody ever sees a half-updated config. **Constraints:** readers must not keep `c` after `rcu_read_unlock()`, and
must not block for long inside the read section (it delays reclamation and grows memory use).
</details>

---

## 🔴 Advanced

### A1. A multi-producer queue

Extend the SPSC ring to multiple producers and one consumer (MPSC) without locks. Where does it need a CAS (or a
fetch-and-add), and what new problem appears when a producer is preempted halfway?

<details>
<summary>Solution</summary>

**Reserving a slot:** producers race for `tail`, so each reserves a slot with `fetch_add(&tail, 1)`, or a CAS loop if it
must check for a full ring first. Then it writes the slot.

**The new problem:** the slot is reserved but not yet written. The consumer, seeing `tail` past that slot, would read
garbage. **Fix:** a per-slot **sequence/ready flag** (as in Dmitry Vyukov's bounded MPMC queue). The producer writes
the data, then stores `slot.seq = pos + 1` (release). The consumer waits (acquire) until the slot's sequence says it's
filled, instead of trusting `tail` alone.

**Consequence:** a producer preempted between reserving and publishing **blocks the consumer** at that slot, even
though later slots may be ready. The queue is no longer strictly lock-free from the consumer's point of view (it's
"obstruction-free" in practice). Real implementations accept this, or let the consumer skip ahead.
</details>

### A2. Prove it with a model checker

Pick the practical's seqlock and describe how you'd verify it with a model checker (GenMC, CDSChecker or herd7) instead
of a stress test. What property would you check, and which memory-order weakenings should the checker reject?

<details>
<summary>Solution</summary>

**Model:** one writer thread doing two `seq_write`s, and one or two reader threads doing `seq_read`, with all
operations at the memory orders in `lockfree.h`.

**Property:** every pair a reader returns satisfies the invariant (`b == 2a`), i.e. it equals some complete write. Also
check termination: readers eventually exit their retry loop if the writer stops.

**What the checker explores:** every execution allowed by the C11 (or LKMM) model, not just those your hardware happens
to produce, so it finds bugs that only appear on weaker hardware.

**Weakenings that must fail:**

- Removing the release fence after making the sequence odd: the data stores could become visible before the odd
  counter, and a reader could see new data with an old, even counter.
- Removing the reader's acquire fence before the second sequence load: the data loads could be satisfied after the
  second counter load, so a torn read would pass the check.
- Making the first sequence load relaxed: the data loads could move before it.

Each weakening produces a counterexample trace showing a torn read: concrete proof that the fence is necessary.
</details>
