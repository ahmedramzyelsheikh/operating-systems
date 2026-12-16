# 19 · Exercises — mmap, copy-on-write and shared memory

---

## 🟢 Basic

### B1. Which mapping?

Which kind of mapping (private/shared, file/anonymous) does each use? (a) The code of `/bin/bash`; (b) a 10 MiB
`malloc`; (c) a database memory-mapping its data file to update it in place; (d) a parent and child sharing a counter
after `fork`; (e) the `.data` section of libc.

<details>
<summary>Solution</summary>

(a) Private file mapping (read-only and executable, so it's shared in practice). (b) Private anonymous. (c) Shared file
mapping. (d) Shared anonymous (created before `fork`). (e) Private file mapping, copy-on-write when written.
</details>

### B2. What does the child see?

```c
int *x = mmap(NULL, 4096, PROT_READ|PROT_WRITE, MAP_PRIVATE|MAP_ANONYMOUS, -1, 0);
*x = 1;
if (fork() == 0) { *x = 2; _exit(0); }
wait(NULL); printf("%d\n", *x);
```

And with `MAP_SHARED`?

<details>
<summary>Solution</summary>

With `MAP_PRIVATE`: prints **1**. The child's write triggers a copy-on-write fault, so it modifies its own copy. With
`MAP_SHARED`: prints **2**. Both processes map the same physical page.
</details>

### B3. SIGBUS or SIGSEGV?

Classify the signal: (a) writing to a page after `mprotect(PROT_READ)`; (b) reading a mapped file page after another
process truncated the file to 0 bytes; (c) dereferencing an address that's not mapped at all; (d) an I/O error while
faulting in a page of a mapped file.

<details>
<summary>Solution</summary>

(a) SIGSEGV (permission violation). (b) **SIGBUS** (the mapping exists, but there's no file data behind it). (c) SIGSEGV.
(d) **SIGBUS** (that's how mmap reports I/O errors, since there's no return value).
</details>

---

## 🟡 Medium

### M1. Redis BGSAVE memory

Redis uses 20 GB of RAM and calls `fork` to write a snapshot. During the 60-second save, clients modify 30% of the pages.
How much extra memory is needed (with 4 KiB pages, and with THP enabled)? How would you reduce it?

<details>
<summary>Solution</summary>

With 4 KiB pages, each modified page is copied once: about **30% × 20 GB = 6 GB** extra, plus the page-table copy at
`fork` time (~40 MB for 20 GB of 4 KiB pages).

With THP, a write to any byte of a 2 MiB huge page copies all 2 MiB. If the modified 4 KiB pages are spread out, nearly
**every** huge page gets copied: up to ~20 GB extra, doubling memory use (and long latency spikes during the copies).

**Reduce it:** disable THP for Redis (its documentation says so); schedule saves when write traffic is low; use a
replica for persistence; or use Redis's fork-less persistence options where available.
</details>

### M2. mmap or read?

You need to compute a checksum of a 100 GB file once, on a machine with 16 GB of RAM. Compare mmap with large `read`
calls, and pick one.

<details>
<summary>Solution</summary>

- **mmap:** no copy, but a page fault for every 4 KiB page (or readahead-sized batches), TLB misses, and a huge
  mapping. Pages stay in the page cache until reclaimed, evicting other useful data, unless you `madvise(MADV_SEQUENTIAL)`
  and drop them behind you.
- **read with 1 MiB buffers:** one system call per MiB (~100,000 calls in total, trivial), one copy per byte (memory
  bandwidth is far above disk bandwidth), and you can call `posix_fadvise(POSIX_FADV_DONTNEED)` behind you, or use
  `O_DIRECT` to bypass the cache.

**Pick `read`** (or io_uring) with big buffers: the job is disk-bound, the copy costs almost nothing in comparison, and
you control caching and handle errors as return values instead of SIGBUS.
</details>

### M3. A JIT and W^X

A JIT compiler generates machine code at run time. Security policy requires that no page is ever both writable and
executable (W^X). Describe two ways to implement the JIT under that rule.

<details>
<summary>Solution</summary>

1. **Flip permissions:** map the code buffer `PROT_READ|PROT_WRITE`, emit the code, then
   `mprotect(PROT_READ|PROT_EXEC)` before running it. To patch it, flip it back. Simple, but `mprotect` costs a system
   call and TLB shootdowns in multithreaded programs.
2. **Dual mapping:** create a memfd (or shared memory object), map it **twice**: once `PROT_READ|PROT_WRITE` at one
   address (for the compiler), and once `PROT_READ|PROT_EXEC` at another address (to run it). There's no
   writable+executable mapping, but writes through the first are visible through the second. Keep the writable view's
   address secret (randomised), and flush the instruction cache on architectures that need it (Arm).

Platforms enforce this differently: Apple silicon uses per-thread `pthread_jit_write_protect_np` toggles, and SELinux
`execmem` policies forbid writable+executable mappings outright.
</details>

---

## 🔴 Advanced

### A1. A zero-copy ring buffer with mmap tricks

Map the same memfd **twice, back to back** in virtual memory (pages [0, N) then [N, 2N) both mapping the same N pages).
Why does that make a ring buffer whose reads and writes never need to wrap around? Sketch the code.

<details>
<summary>Solution</summary>

With the "magic ring buffer", any contiguous range of up to N bytes starting anywhere in [0, N) is valid virtual
memory: bytes past the end of the first copy are the start of the buffer again, seen through the second mapping. So a
message that would wrap around the end can be read or written with one `memcpy` (or parsed in place), with no split.

```c
int fd = memfd_create("ring", 0); ftruncate(fd, N);                 // N is a multiple of the page size
char *base = mmap(NULL, 2 * N, PROT_NONE, MAP_PRIVATE | MAP_ANONYMOUS, -1, 0);   // reserve 2N of address space
mmap(base,     N, PROT_READ | PROT_WRITE, MAP_SHARED | MAP_FIXED, fd, 0);
mmap(base + N, N, PROT_READ | PROT_WRITE, MAP_SHARED | MAP_FIXED, fd, 0);
// write at base + (tail % N), up to N bytes, never wrapping by hand
```

Reserving 2N with `PROT_NONE` first guarantees both halves land contiguously. Used in audio libraries, logging and
network buffers.
</details>

### A2. userfaultfd

Linux's `userfaultfd` lets a user-space thread handle page faults for a region. Explain how live migration of VMs
("post-copy") and some garbage collectors use it.

<details>
<summary>Solution</summary>

**Mechanism:** register a memory range with a userfaultfd. When a thread touches a missing page in the range, the
kernel suspends it and sends a message on the fd. A user-space handler thread obtains the data from anywhere, installs
the page with `UFFDIO_COPY` (or `UFFDIO_ZEROPAGE`), and the faulting thread resumes. Write-protect mode
(`UFFDIO_WRITEPROTECT`) does the same for writes.

- **Post-copy live migration (QEMU/KVM):** start the VM on the destination host **before** its memory has been copied.
  Each guest access to a not-yet-copied page faults into QEMU's handler, which fetches the page over the network from the
  source host. The VM moves in seconds, whatever its memory size, at the cost of slow first accesses.
- **Garbage collectors** (e.g. Android ART's concurrent compaction): the collector moves objects concurrently, and
  registers the to-space with userfaultfd. When the application touches a page that isn't compacted yet, the fault lets
  the collector compact that page first ("read barrier by page fault"), with no barrier code in the application.
- **Checkpoint/restore (CRIU)** uses it for lazy restore of process memory.

It's mmap's demand paging, with the "pager" in user space.
</details>
