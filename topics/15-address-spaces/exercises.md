# 15 · Exercises — Address spaces

---

## 🟢 Basic

### B1. Where does it live?

In which region is each: (a) a string literal `"hello"`; (b) `static int counter;` inside a function; (c) a local
`int x[10]`; (d) `malloc(16)`; (e) `malloc(1 << 30)`; (f) the code of `strlen`; (g) `int g = 5;` at file scope?

<details>
<summary>Solution</summary>

(a) `.rodata` (`r--`). (b) `.bss` (zero-initialised static storage). (c) The stack. (d) The brk heap (glibc main arena).
(e) Its own anonymous `mmap` region. (f) libc's text mapping (`r-x`). (g) `.data` (`rw-`).
</details>

### B2. Read a maps line

`7f1c3a400000-7f1c3a600000 rw-s 00000000 00:01 43  /dev/shm/cache (deleted)`. What can you say about it?

<details>
<summary>Solution</summary>

A 2 MiB **shared** (`s`), readable and writable mapping of a POSIX shared memory object (`/dev/shm/cache`, topic 09),
mapped from offset 0. "(deleted)" means the name was unlinked, but the memory lives on as long as some process maps it.
Writes are visible to every process mapping the same object.
</details>

### B3. VSZ vs RSS

`ps` shows a Java process with VSZ 12 GB and RSS 900 MB on a machine with 8 GB of RAM. Is that a problem?

<details>
<summary>Solution</summary>

Not by itself. **VSZ** counts all reserved virtual address space: the JVM reserves the maximum heap, code cache,
thread stacks (each with a large reservation) and mapped files up front, without using them. **RSS** (900 MB) is what's
actually in RAM. Look at RSS/PSS, and the system's memory pressure (`free`, PSI), not VSZ.
</details>

---

## 🟡 Medium

### M1. Watch malloc

Write a program that calls `malloc` with sizes 1 KiB, 100 KiB, 200 KiB and 10 MiB, and run it under
`strace -e trace=brk,mmap,munmap`. Predict which calls you'll see, and what happens when you free the 10 MiB block.

<details>
<summary>Solution</summary>

- **1 KiB and 100 KiB** (below the 128 KiB `M_MMAP_THRESHOLD`): served from the brk heap. You'll see one or two `brk`
  calls extending the heap (glibc grows it in chunks, typically 132 KiB or more).
- **200 KiB and 10 MiB:** each gets its own `mmap(NULL, size + header, PROT_READ|PROT_WRITE, MAP_PRIVATE|MAP_ANONYMOUS, …)`.
- **Freeing the 10 MiB block:** an immediate `munmap`, so the memory goes back to the kernel at once. glibc also raises
  its mmap threshold dynamically after freeing an mmapped chunk (up to 32 MiB on 64-bit), so a later 200 KiB
  allocation may come from the heap instead.
</details>

### M2. Stack overflow

A recursive function with a 64 KiB local array crashes after about 120 calls in the main thread. Compute why, and give
two fixes.

<details>
<summary>Solution</summary>

120 × 64 KiB ≈ 7.5 MiB, plus frames: that reaches the default **8 MiB** stack limit (`ulimit -s 8192`). The next call
touches the guard gap below the stack, and gets SIGSEGV.

**Fixes:** allocate the array on the heap (`malloc`, freed before returning); make the recursion iterative; or raise the
limit (`ulimit -s unlimited`, `setrlimit(RLIMIT_STACK)` before exec, or a larger thread stack with
`pthread_attr_setstacksize`). Fixing the design is better than raising limits.
</details>

### M3. Defeating ASLR

An attacker can read one pointer value from a process (an information leak), for example the address of `printf`
in libc. Explain why that defeats ASLR for the whole of libc, and what further mitigations remain.

<details>
<summary>Solution</summary>

ASLR randomises the **base address** of each mapping, not the layout inside it. libc's internal offsets are fixed for a
given build, so one leaked libc address minus `printf`'s known offset gives libc's base, and therefore the address of
every function and gadget in it (`system`, ROP gadgets). The same applies to the executable, the stack and so on.

**Remaining mitigations:** non-executable memory (NX: injected code can't run), stack canaries, control-flow integrity
(Intel CET shadow stacks and IBT, Arm PAC and BTI), RELRO (read-only GOT), seccomp limiting what a compromised process
can do, and fine-grained randomisation research (function-level shuffling). See topic 37.
</details>

---

## 🔴 Advanced

### A1. A 5-level address space

x86-64 with 5-level paging (`la57`) extends user space from 128 TiB to 64 PiB. Why doesn't Linux give every process the
larger space by default, and how does a program opt in?

<details>
<summary>Solution</summary>

**Compatibility:** some programs store tags in the "unused" high bits of pointers (JavaScript engines, LuaJIT,
Objective-C runtimes, some garbage collectors) and assume addresses fit in 47 bits. Returning addresses above 2⁴⁷ would
break them. So by default `mmap` only returns addresses below 128 TiB even on a 5-level kernel.

**Opting in:** pass a **hint address above 128 TiB** to `mmap`. The kernel then may return addresses in the larger range
for that mapping. Only programs that need enormous address spaces (in-memory databases, some HPC applications) ask.

A related trade-off is cost: a 5-level page walk is one more level on every TLB miss (topic 16), which is why the
kernel only enables it on hardware with more than 64 TiB of physical memory, or when configured.
</details>

### A2. Measure the real memory of a process

You must report how much memory each of 50 worker processes (forked from one parent, sharing libraries and much of the
parent's heap through copy-on-write) really uses. Explain why summing RSS overcounts, and how PSS and USS help. Where
do you read them?

<details>
<summary>Solution</summary>

**RSS** counts every resident page mapped by the process, including pages **shared** with the 49 others (libc's code,
copy-on-write heap pages the workers haven't written). Summing RSS counts those pages 50 times.

- **USS** (unique set size): pages mapped only by this process. That's what you'd get back if you killed it.
- **PSS** (proportional set size): each page's size divided by the number of processes sharing it. **Summing PSS over
  all processes gives the true total**.

**Where:** `/proc/<pid>/smaps_rollup` (`Pss:`, `Pss_Anon:`, `Pss_File:`, `Private_Clean`/`Private_Dirty` for USS), or the
`smem` tool. For a whole service in a cgroup, `memory.current` and `memory.stat` (topic 20) count pages charged to the
cgroup, each page once.
</details>
