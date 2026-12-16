# 15 · Address spaces

> Part 4 is about memory. Its first abstraction is the **address space**: every process gets the illusion of a large,
> private, contiguous memory that starts near zero, while physically its pages are scattered across RAM, shared with
> other processes, or not in RAM at all. This topic covers what's in an address space (code, data, heap, stacks,
> memory mappings, the kernel), how Linux lays it out on x86-64, how to read it from `/proc/<pid>/maps`, how `malloc`
> gets memory from the kernel (`brk` vs `mmap`), **address space layout randomisation** (ASLR), and why the kernel's
> half is unreachable from user mode. How the translation works is topic 16.
> Practical: a program that maps every kind of object to the region containing it, and tests that check code is
> `r-x`, data `rw-`, locals on `[stack]`, small mallocs on `[heap]`, large ones in their own mapping, ASLR moving
> things between runs (and not when disabled), and a kernel address faulting.

---

## 1. Why virtual addresses

Early systems loaded one program at physical address 0. With several programs in memory, each needs:

* **Protection:** a bug or attack in one can't read or write another's memory.
* **Relocation:** a program can run wherever it's loaded, without rewriting its addresses.
* **Size:** a program can use more memory than is free, or physically contiguous.
* **Sharing:** many processes can share one copy of libc's code.

Virtual memory gives all four: every address a program uses is **virtual**, translated by the MMU through page tables
the kernel controls (topic 16).

## 2. The layout of a Linux x86-64 process

```text
0xffffffffffffffff ┌───────────────────────────┐
                   │   kernel space (shared)   │  not accessible from user mode
0xffff800000000000 ├───────────────────────────┤
                   │  non-canonical hole        │  addresses here fault
0x00007fffffffffff ├───────────────────────────┤
                   │  stack  (grows down)      │  [stack], 8 MiB limit by default
                   │            ↓              │
                   │  memory mappings          │  shared libraries, mmap(), large mallocs, thread stacks
                   │            ↑              │
                   │  heap  (grows up, brk)    │  [heap]
                   │  .bss   zero-initialised  │
                   │  .data  initialised data  │  rw-
                   │  .rodata                  │  r--
                   │  .text  code              │  r-x
0x0000555555554000 ├───────────────────────────┤  (a PIE executable, randomised)
                   │  unmapped (incl. page 0)  │  NULL dereferences fault
0x0000000000000000 └───────────────────────────┘
```

* User space is **128 TiB** (47 bits) with 4-level paging; with 5-level paging (`la57`), up to 64 PiB, but only for
  programs that ask for high addresses.
* The kernel is mapped in the upper half of **every** process, so a system call doesn't switch page tables (KPTI
  changed this after Meltdown, topic 37). Its pages are marked supervisor-only, so user mode can't access them: the
  practical's read of `0xffffffff81000000` raises SIGSEGV.
* Page 0 (and usually the first 64 KiB, `vm.mmap_min_addr`) is never mapped, so NULL-pointer dereferences crash instead
  of reading something.

## 3. Reading /proc/pid/maps

```text
55a0b5c00000-55a0b5c01000 r--p 00000000 08:01 1310724  /usr/bin/prog       ELF header
55a0b5c01000-55a0b5c02000 r-xp 00001000 08:01 1310724  /usr/bin/prog       .text
55a0b5c02000-55a0b5c03000 r--p 00002000 08:01 1310724  /usr/bin/prog       .rodata
55a0b5c03000-55a0b5c04000 rw-p 00002000 08:01 1310724  /usr/bin/prog       .data/.bss
55a0b6b2c000-55a0b6b4d000 rw-p 00000000 00:00 0        [heap]
7f3c12000000-7f3c12400000 rw-p 00000000 00:00 0                            anonymous (a big malloc)
7f3c12a28000-7f3c12bbd000 r-xp 00028000 08:01 2228245  /usr/lib/x86_64-linux-gnu/libc.so.6
7ffd6f2c3000-7ffd6f2e4000 rw-p 00000000 00:00 0        [stack]
7ffd6f3d9000-7ffd6f3db000 r-xp 00000000 00:00 0        [vdso]
```

Each line is a **VMA** (virtual memory area, `struct vm_area_struct` in the kernel): a range with the same permissions
and backing. Columns: range, permissions (`p` private/copy-on-write or `s` shared), file offset, device, inode, and the
file or pseudo-name. `/proc/<pid>/smaps` adds per-VMA RSS, PSS (proportional share), swap and huge page usage, and
`pmap -x <pid>` formats it.

The practical's `layout` on one machine:

```text
code (main)                    0x5a79a87e91a0  r-xp  .../bin/layout
read-only data                 0x5a79a87ea160  r--p  .../bin/layout
initialised global             0x5a79a87ec010  rw-p  .../bin/layout
small malloc (64 B)            0x5a79b7631010  rw-p  [heap]
large malloc (4 MiB)           0x744d90fff010  rw-p  (anonymous)
libc code (printf)             0x744d91464080  r-xp  /usr/lib/x86_64-linux-gnu/libc.so.6
stack variable                 0x7ffeb99d9c94  rw-p  [stack]
vDSO                           0x744d916bf000  r-xp  [vdso]
```

## 4. How malloc gets memory

`malloc` is a user-space library (topic 18). It asks the kernel for big chunks, and carves them up:

| Mechanism | System call | Used for (glibc) |
|---|---|---|
| **brk** | `brk`/`sbrk`: move the end of the heap | Small allocations in the main arena |
| **mmap** | `mmap(NULL, len, PROT_READ\|PROT_WRITE, MAP_PRIVATE\|MAP_ANONYMOUS, -1, 0)` | Allocations ≥ `M_MMAP_THRESHOLD` (128 KiB initially, adaptive), and thread arenas |

The practical shows a 100-byte allocation inside `[heap]` and an 8 MiB one in its own anonymous mapping. Large
allocations as separate mappings can be returned to the kernel with `munmap` the moment they're freed. Memory in the
middle of the brk heap can only be returned if everything above it is free (or with `madvise(MADV_DONTNEED)`).

**Allocating isn't using:** `malloc(1 GiB)` reserves address space; physical pages are only allocated when first
touched (demand paging, topic 17). RSS grows as you write; VSZ grows at once.

## 5. Stacks

The main thread's stack grows down automatically (the kernel extends it on faults, up to `ulimit -s`, 8 MiB by
default), with a guard gap below it. Threads' stacks are fixed mmap regions (topic 07). Deep recursion or huge local
arrays hit the guard and cause SIGSEGV: a **stack overflow**.

## 6. ASLR

**Address space layout randomisation** places the stack, heap, mmap base, vDSO, shared libraries, and (for
**position-independent executables**, the default on modern distributions) the program itself at random offsets each
run. An attacker who finds a memory-corruption bug can no longer jump to a known address.

* `/proc/sys/kernel/randomize_va_space`: 0 = off, 1 = stack/mmap/vDSO, 2 = also the heap (default).
* `setarch $(uname -m) -R prog`, or `personality(ADDR_NO_RANDOMIZE)`, disables it for one process (debuggers do this,
  which is why addresses are stable in gdb). The practical uses it to show two runs agreeing exactly, and two
  randomised runs differing.
* **KASLR** randomises the kernel's own location at boot.
* ASLR is defeated by information leaks (one leaked pointer reveals an offset), so it's one layer of defence among
  several (topic 37).

## 7. Inside the kernel

* `struct mm_struct` describes an address space: the VMA tree (a maple tree since Linux 6.1), the page-table root
  (`pgd`), counters, and `mmap_lock`.
* Threads share one `mm_struct` (topic 07). `fork` copies it, with copy-on-write (topic 19). `exec` replaces it.
* Kernel threads have no user address space of their own: they borrow the previous task's page tables (lazy TLB).

## 8. Pitfalls

* **Confusing virtual size with memory use.** VSZ counts reserved space (thread stacks, big reservations by runtimes
  like the JVM or Go); RSS and PSS measure what's resident.
* **Storing raw pointers in shared memory or files**: addresses differ between processes and between runs.
* **Assuming fixed addresses** in exploit-free code (debug output, hashing pointers for determinism).
* **Large stack arrays** (`char buf[10 << 20]`) instead of the heap.
* **Thinking `free` returns memory to the OS.** Usually it returns it to the allocator.

## 9. Check your understanding

1. Name the regions of a process's address space, from low to high addresses, and their permissions.
2. What does each column of `/proc/pid/maps` mean? What's a VMA?
3. When does glibc's `malloc` use `brk`, and when `mmap`? Why does it matter for returning memory?
4. Why is the kernel mapped into every process, and why can't user code read it?
5. What does ASLR randomise, how do you disable it for one process, and what defeats it?
6. Why can a process's VSZ be many gigabytes while its RSS is a few megabytes?

## 10. Practical

`practical/` (`make test`):

| File | Shows |
|---|---|
| `maps.h` | find the `/proc/self/maps` line containing an address |
| `layout.c` | where code, rodata, data, bss, small and large mallocs, libc, the stack and the vDSO live |
| `test_layout.c` | code `r-x` from our file; data `rw-`; locals on `[stack]`; small malloc on `[heap]`, 8 MiB in its own mapping; two runs agree with `ADDR_NO_RANDOMIZE` and differ with ASLR; a kernel address faults |

```bash
make -C topics/15-address-spaces/practical test
topics/15-address-spaces/practical/bin/layout
```

## References

* OSTEP ch. 13 "The Abstraction: Address Spaces", ch. 14 "Interlude: Memory API", ch. 15 "Address Translation".
* `man 5 proc` (maps, smaps), `man 2 brk`, `man 2 mmap`, `man 2 personality`, `man 1 pmap`.
* Michael Kerrisk, *The Linux Programming Interface*, ch. 6 "Processes" (memory layout) and ch. 7 "Memory Allocation".
* docs.kernel.org, "Memory Management" (`x86_64/mm.rst`: the virtual memory map).
* Gustavo Duarte, "Anatomy of a Program in Memory" (2009; 32-bit diagrams, still the clearest picture of the idea).
* Hovav Shacham et al., "On the Effectiveness of Address-Space Randomization" (CCS 2004).
