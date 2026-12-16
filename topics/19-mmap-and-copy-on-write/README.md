# 19 · mmap, copy-on-write and shared memory

> `mmap` is the most powerful memory system call: it creates a new region in the address space, backed by a file or by
> anonymous memory, private or shared. Executables, shared libraries, `malloc`'s large blocks, thread stacks, shared
> memory, and memory-mapped I/O are all mmap. And **copy-on-write**, which makes `fork` cheap and private file mappings
> possible, is the trick of sharing pages read-only until someone writes. This topic covers the four kinds of mappings,
> how file mappings and the page cache are the same pages, copy-on-write and its costs, `mprotect`, `madvise`, `msync`,
> SIGBUS, `memfd` and file seals, and when mmap beats `read`/`write` (and when it doesn't).
> Practical: tests on the real kernel: shared file mappings writing through, private mappings copying on write,
> shared anonymous memory across fork, copy-on-write fault counts (0 for 1,000 reads, 1,000 for 1,000 writes),
> SIGSEGV after `mprotect`, SIGBUS past end of file, and a sealed memfd.

---

## 1. The call

```c
void *p = mmap(addr_hint, length, PROT_READ | PROT_WRITE, flags, fd, offset);
```

| | **MAP_PRIVATE** | **MAP_SHARED** |
|---|---|---|
| **File-backed** | Program code and data, shared libraries: reads come from the file, writes create private copies (COW), never written back | Memory-mapped files: writes go to the page cache, and eventually the file; visible to every process mapping it |
| **Anonymous** (`MAP_ANONYMOUS`) | Heap blocks, stacks: zero-filled, private | Shared memory between a parent and its children (after `fork`) |

Useful extra flags: `MAP_FIXED` (exactly this address; replaces whatever was there, so prefer `MAP_FIXED_NOREPLACE`),
`MAP_POPULATE` (pre-fault everything now), `MAP_HUGETLB`, `MAP_STACK`, `MAP_NORESERVE`, `MAP_LOCKED`.

## 2. File mappings and the page cache

When a file is mapped with `MAP_SHARED`, the process's page table entries point at **the page cache pages of the file
themselves** (topic 26). There's only one copy of each page in RAM:

```mermaid
flowchart LR
  P1["process A<br/>mmap(MAP_SHARED)"] --> PC[["page cache:<br/>the file's pages"]]
  P2["process B<br/>read() / write()"] -->|copy| PC
  PC <-->|writeback / readahead| D[(disk)]
```

So a store through the mapping is visible to `read()` immediately (the practical checks it), and to every other
process mapping the file. It reaches the disk at writeback time, or when you call `msync(MS_SYNC)` (or `fsync`).

**SIGBUS:** a mapping can extend past the end of the file (sizes are rounded up to pages, and files can be truncated
after mapping). Touching a page with no file data behind it raises **SIGBUS**, not SIGSEGV. The practical maps two pages
of a one-page file, and gets SIGBUS on the second. Programs that map files another process may truncate must handle
it, or use sealed memfds (§6).

## 3. Copy-on-write

**Private** pages that several address spaces can share are mapped **read-only** in all of them, even if the VMA is
writable. On the first write, the page fault handler sees "writable VMA, read-only PTE, shared page", allocates a new
frame, copies the page, maps the copy writable for the writer, and the instruction re-executes.

```mermaid
sequenceDiagram
  participant Par as Parent
  participant K as Kernel
  participant Ch as Child
  Par->>K: fork()
  K->>K: copy page tables, mark private pages read-only in BOTH
  Note over Par,Ch: 1,000 pages shared, no copies yet
  Ch->>K: read page 5 → no fault (shared read-only is fine)
  Ch->>K: write page 5 → fault (write to read-only)
  K->>K: allocate frame, copy page 5, map it writable for the child
  Note over Par,Ch: 999 pages still shared
```

Measured in the practical: after `fork`, the child reads 1,000 pages with **0** faults, and writes them with **1,000**
faults (one copy each); the parent's values are unchanged.

**Where COW matters:**

* **`fork`** is cheap even for big processes (only page tables are copied, topic 05). `fork` + `exec` copies almost
  nothing.
* **Private file mappings:** `.data` sections of executables and libraries, and program text patched by a debugger.
* **Snapshots:** Redis's `BGSAVE` forks, and the child writes a consistent snapshot while the parent keeps serving. Every
  page the parent modifies meanwhile gets copied, so memory use can nearly double under heavy writes (and with
  transparent huge pages, each copy is 2 MiB, topic 16).
* **The zero page:** reading never-written anonymous memory maps a shared zero page; the first write copies it.
* **File systems** like btrfs and ZFS use the same idea on disk (topic 25).

## 4. Changing mappings

| Call | Does |
|---|---|
| `munmap(p, len)` | Removes a range (with a TLB shootdown on multi-threaded processes, topic 16) |
| `mprotect(p, len, prot)` | Changes permissions; a write to a read-only page then raises SIGSEGV (guard pages, JIT compilers' W^X, GC write barriers) |
| `madvise(p, len, advice)` | Hints: `MADV_DONTNEED` (drop the pages now; anonymous ones refault as zeros), `MADV_FREE` (drop lazily if memory is needed), `MADV_SEQUENTIAL`/`MADV_RANDOM` (readahead), `MADV_HUGEPAGE`/`NOHUGEPAGE`, `MADV_WILLNEED` |
| `msync(p, len, MS_SYNC)` | Write dirty pages of a shared file mapping to disk |
| `mremap` | Grow, shrink or move a mapping without copying the data (realloc of large blocks) |
| `mlock`/`mlockall` | Keep pages resident (no swap, no faults after population): real-time and crypto keys |
| `mseal` (6.10) | Make a mapping's properties immutable (hardening, e.g. for glibc's own mappings) |

## 5. mmap vs read/write for file I/O

| | mmap | read/write |
|---|---|---|
| Copies | None: access the page cache directly | One copy between the kernel and the user buffer |
| Per-access cost | Page faults on first access to each page, TLB pressure, shootdowns on unmap | A system call per buffer |
| Random access to big files | Convenient and often fast | Needs seeks or `pread` |
| Error handling | I/O errors arrive as **SIGBUS** | Return codes |
| Control | The kernel decides what's resident and when it's written | The program decides; `O_DIRECT` possible |

mmap shines for read-mostly random access to files that fit in memory (code, indexes, databases like LMDB). For large
sequential streaming, `read` with big buffers is often as fast or faster. Database engines are divided: "Are You Sure
You Want to Use MMAP in Your Database Management System?" (Crotty, Leis & Pavlo, CIDR 2022) argues against using it for
a DBMS's buffer pool, because of the loss of control over eviction, I/O stalls, error handling and TLB shootdowns.

## 6. Shared memory, memfd and seals

* **POSIX shared memory** (`shm_open`) and shared anonymous mappings before `fork` (topic 09) are `MAP_SHARED` mappings
  of tmpfs files or anonymous memory.
* **`memfd_create`** creates an anonymous, unnamed file living in RAM, referenced only by a file descriptor. It can be
  passed to another process with `SCM_RIGHTS` (topic 09) and mapped there: a zero-copy shared buffer with no name to
  clean up (used by Wayland, systemd, and Chrome).
* **File seals** (`F_ADD_SEALS`: `F_SEAL_WRITE`, `F_SEAL_SHRINK`, `F_SEAL_GROW`, `F_SEAL_SEAL`) let the creator freeze the
  memfd. The receiver can then trust that the contents won't change and the file won't shrink under it (no SIGBUS
  attack). The practical seals a memfd and checks that writable mappings, writes and shrinking are all refused.

## 7. Pitfalls

* **Holding pointers into a mapping after `munmap`** (use-after-unmap → SIGSEGV, or silently another mapping reused the
  address).
* **Not handling SIGBUS** when mapping files others can truncate.
* **`MAP_FIXED` over existing mappings** (it silently replaces them).
* **Expecting writes to a `MAP_PRIVATE` file mapping to reach the file.**
* **Forgetting `msync`** before relying on durability (a crash loses dirty pages; topic 26).
* **COW surprises:** forking a process with a big, actively written heap doubles memory, and THP makes it worse.

## 8. Check your understanding

1. Describe the four combinations of private/shared and file/anonymous mappings, with a use for each.
2. Why does a store through a `MAP_SHARED` file mapping appear immediately in `read()`?
3. Walk through a copy-on-write fault. Why are COW pages mapped read-only even in a writable VMA?
4. When do you get SIGBUS instead of SIGSEGV?
5. When is mmap better than read/write for file I/O, and when not?
6. What do memfd and seals give to two cooperating processes?

## 9. Practical

`practical/` (`make test`):

| File | Shows |
|---|---|
| `test_mmap.c` | `MAP_SHARED` writes visible to `read()`, and `msync`; `MAP_PRIVATE` writes never reach the file; SIGBUS past EOF; SIGSEGV after `mprotect`; shared anonymous memory across `fork`; COW: 0 faults for reads, 1,000 for writes, the parent unchanged; a sealed memfd refusing writes, writable maps and shrinking |

```bash
make -C topics/19-mmap-and-copy-on-write/practical test
```

## References

* OSTEP ch. 23 "Complete Virtual Memory Systems" (VAX/VMS and Linux, including copy-on-write).
* Michael Kerrisk, *The Linux Programming Interface*, ch. 49 "Memory Mappings" and ch. 50 "Virtual Memory Operations".
* `man 2 mmap`, `man 2 mprotect`, `man 2 madvise`, `man 2 msync`, `man 2 memfd_create`, `man 2 fcntl` (seals),
  `man 2 mseal`.
* Andrew Crotty, Viktor Leis & Andrew Pavlo, "Are You Sure You Want to Use MMAP in Your Database Management System?"
  (CIDR 2022).
* Richard Rashid et al., "Machine-Independent Virtual Memory Management for Paged Uniprocessor and Multiprocessor
  Architectures" (ASPLOS 1987, Mach's copy-on-write design).
* LWN: "Sealed files" (2014) and "Introduce mseal()" (2024).
