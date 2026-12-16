# 32 · Exercises — Linking and loading

---

## 🟢 Basic

### B1. Where does it go?

In which section does each end up: (a) a function body; (b) `const char msg[] = "hi";`; (c) `int counter = 5;`;
(d) `static int buffer[1000];`; (e) the address of `printf` that the PLT jumps through?

<details>
<summary>Solution</summary>

(a) `.text`. (b) `.rodata`. (c) `.data`. (d) `.bss` (zero-initialised: takes no space in the file, only `memsz`).
(e) The **GOT** (`.got.plt` or `.got`), filled in by `ld.so`.
</details>

### B2. Fix the link error

```text
$ gcc -lm main.c -o main
/usr/bin/ld: main.o: in function `main': undefined reference to `sqrt'
```

<details>
<summary>Solution</summary>

The linker processes arguments left to right, and only pulls definitions from a library for symbols that are undefined
**at that point**. `-lm` came before `main.c`, when nothing needed `sqrt` yet. Put libraries after the objects that use
them: `gcc main.c -o main -lm`. (Shared libraries are more forgiving with some linkers, but the rule holds.)
</details>

### B3. Missing library at run time

`./app` fails with `error while loading shared libraries: libfoo.so.1: cannot open shared object file`. Give three fixes.

<details>
<summary>Solution</summary>

1. Install the library to a standard directory (`/usr/local/lib`) and run `ldconfig` to update the cache.
2. Embed a search path in the executable at link time: `-Wl,-rpath,'$ORIGIN/../lib'` (relative to the executable's own
   location).
3. For testing: `LD_LIBRARY_PATH=/path/to/lib ./app`.

`ldd ./app` shows which libraries resolve and which are "not found".
</details>

---

## 🟡 Medium

### M1. Lazy binding, observed

How would you show that `puts` is resolved lazily at its first call, using `LD_DEBUG` or gdb? What changes with `-z now`?

<details>
<summary>Solution</summary>

- `LD_DEBUG=bindings ./hello_dynamic` prints a "binding file ... to libc.so.6: normal symbol `puts'" line. With lazy
  binding it appears **when `puts` is first called** (after other start-up output). With `LD_BIND_NOW=1` or a `-z now`
  build, all bindings appear before `main` runs.
- In gdb: break at `main`, inspect the GOT entry for `puts` (`x/gx` at the address shown by `objdump -R`): it points back
  into the PLT. After stepping over the first `puts` call, it holds libc's `puts` address.
- With `-z now -z relro` (full RELRO), the GOT is filled at start-up and then made read-only (`mprotect`), visible as a
  `GNU_RELRO` segment covering it.
</details>

### M2. Interpose malloc

Write (in outline) an `LD_PRELOAD` library that counts `malloc` calls and prints the total at exit. What pitfalls are
specific to interposing `malloc`?

<details>
<summary>Solution</summary>

```c
static void *(*real_malloc)(size_t);
static unsigned long count;
void *malloc(size_t n) {
    if (!real_malloc) real_malloc = dlsym(RTLD_NEXT, "malloc");
    count++;
    return real_malloc(n);
}
__attribute__((destructor)) static void report(void) { fprintf(stderr, "malloc calls: %lu\n", count); }
```

**Pitfalls:**

- **`dlsym` itself may call `malloc`** (or `calloc`) before `real_malloc` is set, causing infinite recursion. Serve
  those early calls from a small static buffer.
- **Overriding `malloc` but not `free`/`realloc`/`calloc`/`memalign`/`posix_memalign`** consistently can mix allocators.
- **`fprintf` allocates**: avoid calling `malloc`-using functions inside the hook (or use a recursion guard), and keep the
  counter thread-safe (atomic).
- **Statically linked programs** can't be interposed.
</details>

### M3. soname and ABI

Explain sonames (`libfoo.so.1`), the symlinks `libfoo.so`/`libfoo.so.1`/`libfoo.so.1.2.3`, and when a library must bump
its soname.

<details>
<summary>Solution</summary>

- **`libfoo.so.1.2.3`**: the real file (full version).
- **`libfoo.so.1`** (the **soname**, embedded in the library with `-Wl,-soname,libfoo.so.1`): a symlink created by
  `ldconfig`. Programs linked against the library record this name in `DT_NEEDED`, so at run time they load whatever
  `libfoo.so.1` currently points to.
- **`libfoo.so`**: a symlink used only at **build time** (`-lfoo`), provided by the `-dev` package.

**Bump the soname** (to `libfoo.so.2`) for any incompatible ABI change: removing or changing a function's signature,
changing a public struct's layout or size, changing semantics. Compatible additions (new functions) only bump the minor
version. Then old programs keep loading `.so.1`, and new ones `.so.2`, side by side. glibc avoids soname bumps altogether
with **symbol versioning** (several versions of a symbol in one library).
</details>

---

## 🔴 Advanced

### A1. Load an ELF by hand

Outline a user-space program that loads and runs a **static, position-dependent** ELF executable without `execve`: what it
must map, how it sets up the stack, and how it transfers control. What extra work would a PIE or a dynamic executable
need?

<details>
<summary>Solution</summary>

**Static, fixed-address (ET_EXEC):**

1. Parse the ELF header and program headers (like `elf.h`).
2. For each `PT_LOAD`: `mmap` at `p_vaddr` (page-aligned down), length covering `p_memsz`, with protections from
   `p_flags` (map writable first to copy, then `mprotect`). Copy `p_filesz` bytes from the file, and zero the rest
   (`.bss`).
3. Allocate a new stack, and build what the kernel would: `argc`, the `argv` pointers, `NULL`, the `envp` pointers, `NULL`,
   and an **auxiliary vector** (`AT_PHDR`, `AT_PHNUM`, `AT_PAGESZ`, `AT_ENTRY`, `AT_RANDOM`, `AT_NULL`), 16-byte aligned.
4. Set the stack pointer to it and jump to `e_entry` (a few lines of assembly), with the registers the ABI expects (e.g.
   `rdx` = 0 for the `atexit` function pointer on x86-64).

**A PIE (ET_DYN):** choose a base address, and add it to every `p_vaddr` and to `e_entry`; apply its relative relocations,
or let its start code do it (static-pie). **A dynamic executable:** load its `PT_INTERP` (ld.so) too, and jump to ld.so's
entry instead, passing `AT_BASE` and the program's headers in the auxiliary vector, so ld.so does the rest. This is
essentially what the kernel's `binfmt_elf` and "userland exec" libraries do.
</details>

### A2. Supply-chain risk in dynamic linking

List three ways dynamic linking can be abused by an attacker, and the mitigations for each.

<details>
<summary>Solution</summary>

1. **Library search path hijacking:** an `RPATH`/`RUNPATH` or `LD_LIBRARY_PATH` that includes a writable directory (or the
   current directory) lets an attacker drop a malicious `libfoo.so` that gets loaded instead. **Mitigation:** no
   world-writable directories in search paths, `$ORIGIN`-relative RUNPATHs only within the package, and `ld.so`'s secure
   mode for setuid binaries (which ignores the environment).
2. **`LD_PRELOAD` and `/etc/ld.so.preload` persistence:** malware adds itself to `/etc/ld.so.preload` to inject into
   every process (rootkits like Jynx). **Mitigation:** file integrity monitoring, immutable system files, and
   statically linked or verified security tools.
3. **GOT overwrite after a memory corruption bug:** an attacker overwrites a GOT entry to redirect a libc call to their
   code. **Mitigation:** full RELRO (`-z relro -z now`), plus control-flow integrity (CET/IBT, topic 37).
4. **Malicious or compromised library updates:** a poisoned dependency is loaded by every program. **Mitigation:** signed
   packages, reproducible builds, SBOMs, and pinning.
</details>
