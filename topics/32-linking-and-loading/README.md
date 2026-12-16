# 32 · Linking and loading

> Between `gcc` and a running process stand the **linker** and the **loader**. This topic explains how compiled object
> files become an executable (symbols, relocations, sections vs segments), the **ELF** format, static vs dynamic
> linking, what happens at `execve` (the kernel maps segments and starts the **dynamic loader**), how `ld.so` finds and
> maps shared libraries and binds symbols lazily through the **PLT/GOT**, position-independent code, `dlopen`, symbol
> interposition with **`LD_PRELOAD`**, and the security features layered on top (PIE, RELRO, BIND_NOW).
> Practical: `minireadelf`, a small `readelf` that reads ELF headers, segments, sections and needed libraries, and tests
> comparing a static and a dynamic build, loading a library with `dlopen`/`dlsym`, listing every mapped object with
> `dl_iterate_phdr`, and rebinding `getpid` with `LD_PRELOAD`.

---

## 1. From source to executable

```mermaid
flowchart LR
  C1[main.c] -->|cc -c| O1[main.o]
  C2[util.c] -->|cc -c| O2[util.o]
  O1 & O2 -->|"ld: resolve symbols,<br/>apply relocations, lay out"| EXE[prog: ELF executable]
  LIB[libc.so.6] -. "recorded as NEEDED,<br/>bound at run time" .-> EXE
  EXE -->|execve| K[kernel maps segments,<br/>starts ld.so]
  K --> LD["ld.so: map libraries,<br/>relocate, call constructors"] --> MAIN["_start → __libc_start_main → main"]
```

* **Compiling** produces **object files** (`.o`, ELF type `ET_REL`): machine code with holes, plus a **symbol table**
  (what it defines, what it needs) and **relocations** (where to patch addresses once they're known).
* **Linking** (`ld`, usually invoked by `gcc`) combines objects, resolves each undefined symbol to a definition, lays out
  sections, and applies relocations. Errors here are "undefined reference" and "multiple definition".
* **Loading** turns the file into a running process at `execve`.

## 2. ELF

ELF files have two views:

| View | Unit | Used by | Examples |
|---|---|---|---|
| **Sections** (`readelf -S`) | Named regions | The linker, debuggers | `.text`, `.rodata`, `.data`, `.bss`, `.symtab`, `.dynsym`, `.rela.dyn`, `.plt`, `.got`, `.debug_*` |
| **Segments** (`readelf -l`) | Program headers | The kernel and loader | `LOAD` (map these bytes with these permissions), `INTERP`, `DYNAMIC`, `TLS`, `GNU_STACK`, `GNU_RELRO` |

The practical's `minireadelf bin/hello_dynamic` shows four `LOAD` segments (`r--` headers, `r-x` code, `r--` read-only data,
`rw-` data and BSS, where `memsz > filesz` because `.bss` is zero-filled and not stored in the file), an `INTERP` of
`/lib64/ld-linux-x86-64.so.2`, and `NEEDED libc.so.6`.

ELF types: `ET_REL` (object), `ET_EXEC` (fixed-address executable), `ET_DYN` (shared library, or **PIE** executable, the
default on modern distributions so ASLR can randomise it, topic 15), `ET_CORE` (core dump).

## 3. Static vs dynamic linking

| | Static | Dynamic |
|---|---|---|
| Library code | Copied into the executable | Loaded from `.so` files at run time |
| Size (hello world, practical) | ~800 KiB | ~17 KiB |
| Start-up | Fast (no loader work) | `ld.so` maps and relocates libraries |
| Memory | Each program has its own copy | One copy of each library's code shared by all processes (page cache) |
| Updates | Rebuild every program to fix a library bug | Update the `.so`, every program benefits |
| Deployment | One self-contained file | Needs compatible libraries on the target ("dependency hell") |

Go and Rust (with musl) often produce static binaries for easy deployment; containers make dynamic linking's sharing
less relevant, and static binaries more attractive.

## 4. execve and the dynamic loader

1. The kernel reads the ELF header and program headers, maps each `LOAD` segment (topic 19: private file mappings, with
   `.bss` as anonymous zero pages), sets up the stack (`argc`, `argv`, `envp`, and the **auxiliary vector**: `AT_PHDR`,
   `AT_ENTRY`, `AT_SYSINFO_EHDR` for the vDSO...).
2. If there's a `PT_INTERP`, the kernel also maps the interpreter (`ld-linux-x86-64.so.2`) and starts **it**, not the
   program.
3. **`ld.so`**:
   * reads the program's `DYNAMIC` segment, and for each `DT_NEEDED` library, searches `DT_RUNPATH`/`RPATH`,
     `LD_LIBRARY_PATH`, the cache (`/etc/ld.so.cache`, built by `ldconfig`) and default directories, then maps it;
   * applies **relocations** (filling in addresses of data and functions);
   * sets up thread-local storage, and runs constructors (`.init_array`);
   * jumps to the program's entry point (`_start`), which calls `__libc_start_main`, which calls `main`.

```bash
ldd /bin/ls                                  # which libraries it needs, and where they resolve
LD_DEBUG=libs /bin/true 2>&1 | head          # watch ld.so search and load
LD_DEBUG=bindings /bin/true 2>&1 | head      # watch symbol bindings
```

## 5. Position-independent code, the PLT and the GOT

A shared library is mapped at a different address in each process (and each run, with ASLR). Its code pages must stay
shared and read-only, so the code can't contain absolute addresses. **PIC** (`-fPIC`) solves this:

* Code refers to its own data **relative to the instruction pointer** (`rip`-relative addressing on x86-64).
* References to **other** objects' symbols go through the **Global Offset Table (GOT)**, a table of addresses in a
  writable data page that `ld.so` fills in per process.
* Calls to external functions go through the **Procedure Linkage Table (PLT)**: a small stub that jumps through the
  function's GOT entry.

```mermaid
sequenceDiagram
  participant M as main (program)
  participant PLT as puts@plt
  participant GOT as GOT[puts]
  participant LD as ld.so resolver
  participant L as puts in libc
  M->>PLT: call puts@plt
  PLT->>GOT: jmp *GOT[puts]
  Note over GOT: first call (lazy binding): GOT points back into the PLT
  GOT->>LD: _dl_runtime_resolve: look up "puts"
  LD->>GOT: write the real address of puts
  LD->>L: jump to puts
  M->>PLT: later calls
  PLT->>L: jmp *GOT[puts] — now goes straight to libc
```

**Lazy binding** resolves each function on its first call. **`-z now`** (BIND_NOW) resolves everything at start-up, and
**full RELRO** (`-z relro -z now`) then makes the GOT read-only, so an attacker can't overwrite GOT entries to hijack
calls. Many distributions build with full RELRO by default.

## 6. Run-time loading: dlopen

```c
void *h = dlopen("./libgreet.so", RTLD_NOW);         // map it (and its dependencies), run its constructors
int (*greet)(const char *, char *, int) = dlsym(h, "greet");
greet("student", buf, sizeof buf);
dlclose(h);                                          // unmap when no longer referenced
```

Plugins (Python extension modules, database drivers, GStreamer elements, Apache modules) work this way. The practical
loads `libgreet.so`, calls it, reads a variable defined in it, and uses `dl_iterate_phdr` to list every loaded object
(the executable, the vDSO, libc, ld.so, and libgreet).

## 7. Interposition: LD_PRELOAD

Symbols are resolved in **search order**: the executable, then preloaded libraries, then `DT_NEEDED` libraries in
breadth-first order. So a library listed in `LD_PRELOAD` can **override** any dynamically linked function:

```c
pid_t getpid(void) {                                  // in libfakepid.so
    pid_t (*real)(void) = dlsym(RTLD_NEXT, "getpid"); // the next definition in search order: libc's
    return 4242;
}
```

`LD_PRELOAD=./bin/libfakepid.so ./bin/whoami` prints 4242 (the practical checks it). This is how `faketime`,
memory-allocator swaps (jemalloc, tcmalloc), `libtsocks`/`proxychains`, and many debugging and tracing tools work.
`ld.so` ignores `LD_PRELOAD` for setuid programs (otherwise it would be a privilege escalation), and statically linked
programs can't be interposed this way.

## 8. Pitfalls

* **"Undefined reference"** from link order: with static libraries, `-lfoo` must come **after** the objects that use it.
* **"cannot open shared object file"** at run time: the library isn't on the search path (`ldconfig`, `RUNPATH`, or
  `LD_LIBRARY_PATH` for testing).
* **Symbol clashes** between libraries defining the same global name (use `static`, visibility attributes, symbol
  versioning).
* **ABI breaks**: changing a struct layout or function signature in a `.so` without changing its **soname** (`libfoo.so.2`)
  breaks existing programs. glibc uses **symbol versioning** to keep old programs working.
* **Assuming static binaries are fully portable**: glibc's NSS (user and host lookups) and `dlopen` still want shared
  libraries; musl is better suited to static linking.

## 9. Check your understanding

1. What's in an object file, and what does the linker do with it?
2. What's the difference between ELF sections and segments, and who uses each?
3. What happens between `execve` and `main` for a dynamically linked program?
4. Why does shared-library code need to be position-independent? What are the PLT and the GOT?
5. What is lazy binding, and why does full RELRO disable it?
6. How does `LD_PRELOAD` work, and why is it ignored for setuid programs?

## 10. Practical

`practical/` (`make test`):

| File | Shows |
|---|---|
| `elf.h`, `minireadelf.c` | parsing the ELF header, program headers (segments), section headers (with names), `PT_INTERP`, and `DT_NEEDED` |
| `greet.c` | a shared library (built `-fPIC -shared`) with a function and a global variable |
| `fakepid.c`, `whoami.c` | `LD_PRELOAD` interposition of `getpid`, calling the real one with `dlsym(RTLD_NEXT, ...)` |
| `hello.c` | built static and dynamic for comparison |
| `test_elf.c` | our binary is a PIE with an interpreter, NEEDED libc and a PLT; the static build has no interpreter and is 10×+ bigger; `dlopen`/`dlsym`; `dl_iterate_phdr` sees libc; `LD_PRELOAD` gives 4242 |

```bash
make -C topics/32-linking-and-loading/practical test
cd topics/32-linking-and-loading/practical && bin/minireadelf bin/hello_dynamic && bin/minireadelf bin/hello_static
```

## References

* John Levine, *Linkers and Loaders* (Morgan Kaufmann, 1999; free drafts online).
* Randal Bryant & David O'Hallaron, *Computer Systems: A Programmer's Perspective*, 3rd ed., ch. 7 "Linking".
* Ian Lance Taylor, "Linkers" (a 20-part blog series, 2007, airs.com).
* Eli Bendersky, "Position Independent Code (PIC) in shared libraries" and "Load-time relocation of shared libraries"
  (eli.thegreenplace.net).
* Ulrich Drepper, "How To Write Shared Libraries" (2011).
* The System V ABI and its x86-64 psABI supplement (gitlab.com/x86-psABIs); `man 5 elf`, `man 8 ld.so`, `man 3 dlopen`.
