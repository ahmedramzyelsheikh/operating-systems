# 37 · OS security

> The operating system is the reference monitor between every program and every resource. This topic covers the goals
> and principles (confidentiality, integrity, availability; least privilege; complete mediation), access control
> (DAC with users and permissions, capabilities, MAC with SELinux and AppArmor), process sandboxing (seccomp-bpf,
> Landlock, namespaces), memory-safety attacks and the mitigations layered against them (NX, ASLR, stack canaries,
> CFI, shadow stacks), kernel hardening, side channels (Spectre, Meltdown), secure boot and integrity measurement, and
> why Rust is entering the kernel.
> Practical: watch each mechanism work. seccomp's strict mode and BPF filters (ERRNO, KILL, TRAP), Landlock confining
> an unprivileged process, NX stopping code on a data page, ASLR moving the stack, and a buffer overflow caught by a
> canary but hijacking the return without one. Plus a `sandbox` tool built from Landlock and seccomp.

---

## 1. Principles

**Goals:** **confidentiality** (no unauthorised reading), **integrity** (no unauthorised modification), **availability**
(no denial of service).

**Saltzer and Schroeder's design principles (1975),** still the checklist:

| Principle | Meaning | OS example |
|---|---|---|
| **Least privilege** | Every component gets only the rights it needs | dropping capabilities, seccomp filters |
| **Complete mediation** | Check every access, not just the first | permission checks on each `open` (but not each `read`: a known trade-off) |
| **Fail-safe defaults** | Deny unless explicitly allowed | allowlist filters, default-deny MAC policies |
| **Economy of mechanism** | Keep the trusted code small | microkernels, small hypervisors |
| **Separation of privilege** | Require multiple conditions | `sudo` plus authentication |
| **Least common mechanism** | Minimise shared state between users | per-user namespaces; shared caches leak (side channels) |
| **Open design** | Don't rely on secrecy of the design | public crypto, open kernels |
| **Psychological acceptability** | Usable, or people work around it | sensible defaults |

The **trusted computing base** (TCB) is everything that must be correct for security to hold: the kernel, the boot chain,
privileged daemons. A monolithic kernel puts ~30 million lines of code in the TCB, mostly drivers.

## 2. Access control

```mermaid
flowchart LR
  S["subject (process: uid, gid, capabilities, LSM label)"] -->|"open('/etc/shadow', O_RDONLY)"| RM{"reference monitor (kernel)"}
  RM -->|"1. DAC: mode bits, ACLs"| D[allow / EACCES]
  RM -->|"2. capabilities: CAP_DAC_OVERRIDE?"| D
  RM -->|"3. LSM hooks: SELinux, AppArmor, Landlock, BPF-LSM"| D
  O["object (file, socket, process)"] --- RM
```

* **DAC (discretionary):** owners set permissions (`rwx` for user, group and other; POSIX ACLs). The **setuid** bit runs
  a program with its owner's UID: how `passwd` writes `/etc/shadow`, and a classic source of privilege escalation.
* **Capabilities** split root's power into ~41 units (`CAP_NET_BIND_SERVICE`, `CAP_SYS_ADMIN`, `CAP_CHOWN`...), so a
  program can hold only the ones it needs (`setcap cap_net_bind_service+ep ./server`). `CAP_SYS_ADMIN` is the
  overloaded "new root". (These are POSIX/Linux capabilities, distinct from **object capabilities**: unforgeable
  references, as in seL4, Capsicum and CHERI.)
* **MAC (mandatory):** a system-wide policy that even owners can't override. **SELinux** (labels and type enforcement,
  used by Android and RHEL) and **AppArmor** (path-based profiles, used by Ubuntu and SUSE) plug into the **LSM** hooks
  placed at every security-relevant kernel operation. **BPF-LSM** lets eBPF programs implement policy (topic 33).

## 3. Sandboxing a process

* **seccomp-bpf:** a classic-BPF program runs on every system call. It sees the number, the architecture and the
  arguments (but not memory they point to), and returns `ALLOW`, `ERRNO(e)`, `TRAP` (SIGSYS to a handler),
  `USER_NOTIF` (ask a supervisor process), `LOG` or `KILL_PROCESS`. Filters are inherited across `fork` and `execve`,
  and they can only be added, never removed. Unprivileged use requires **no_new_privs** (otherwise a filter could
  confuse a setuid program into misbehaving). Used by Chrome, Firefox, Docker (default profile), systemd
  (`SystemCallFilter=`), OpenSSH, Android (every app), and Flatpak.
* **Check the architecture first** in every filter: a 64-bit process can make 32-bit system calls (`int 0x80` on
  x86), where numbers mean different calls.
* **Landlock** (Linux 5.13+): **unprivileged** file-system (and since ABI 4, TCP bind/connect) access control. A process
  builds a ruleset ("read beneath /usr, read-write beneath /tmp/work") and restricts itself; the rules then apply to it
  and all its descendants, and can only be tightened. Rules attach to file hierarchies (inodes), so `..` and symlinks
  can't escape.
* **Namespaces** (topic 36) restrict what a process can see; **capabilities** dropping and **user namespaces** restrict
  what it can do.
* Other systems: OpenBSD's `pledge` ("I'll only use stdio and inet") and `unveil` (path allowlists); FreeBSD's Capsicum
  (capability mode: no global namespaces, only the descriptors you hold); macOS Seatbelt profiles.

## 4. Memory-safety attacks and mitigations

```mermaid
flowchart TB
  subgraph Stack["stack frame of greet() (grows down)"]
    RA["return address ← the target"]
    FP[saved frame pointer]
    C["canary (random, checked before ret)"]
    B["char buf[16] ← strcpy writes upward from here"]
  end
  B --> C --> FP --> RA
```

About 70% of serious vulnerabilities in large C/C++ code bases (Microsoft and Chrome's figures) are memory-safety bugs:
overflows, use-after-free, out-of-bounds reads. The arms race:

| Attack | Mitigation | Bypass → next mitigation |
|---|---|---|
| Overflow a stack buffer, overwrite the return address, jump to injected code | **NX / W^X** (no page writable and executable) | Reuse existing code: return-to-libc, **ROP** chains |
| ROP needs to know where code is | **ASLR** (randomise stack, heap, libraries, PIE executables; **KASLR** for the kernel) | Info leaks reveal addresses |
| Overwrite the return address | **Stack canaries** (`-fstack-protector-strong`) | Leak the canary; overwrite other pointers |
| Corrupt function pointers or vtables | **CFI**: forward-edge (Intel IBT `endbr64`, Arm BTI, Clang CFI), backward-edge (**shadow stacks**: Intel CET, Arm GCS) | Data-only attacks |
| Unsafe language | **Memory-safe languages** (Rust), **memory tagging** (Arm MTE), **CHERI** capabilities | — |

Compiler hardening: `-D_FORTIFY_SOURCE=3` (bounds-checked libc calls), `-fstack-clash-protection`, `-fPIE -pie`,
`-Wl,-z,relro,-z,now` (read-only GOT), `-ftrivial-auto-var-init=zero`. Check a binary with `checksec`.

The practical shows three layers working: the canary build aborts with "stack smashing detected"; the build without
canaries crashes on `ret` into `0x4141414141414141` (with chosen bytes instead of `A`s, that's a hijack); and a data
page isn't executable until `mprotect(PROT_EXEC)`.

## 5. Kernel hardening

* **SMEP/SMAP** (x86; PXN/PAN on Arm): the kernel can't execute, or (without explicit `stac`) access, user-space pages,
  which stops "ret2usr" attacks that point kernel pointers at user memory.
* **KASLR**, **KPTI** (unmap the kernel from user page tables, Meltdown), stack protector, `CONFIG_HARDENED_USERCOPY`,
  `CONFIG_INIT_ON_ALLOC`, randomised struct layout, `CONFIG_STATIC_USERMODEHELPER`, read-only data after init,
  `kernel.kptr_restrict`, `dmesg_restrict`, lockdown mode (even root can't modify the running kernel).
* **Rust in the kernel** (merged in 6.1, no longer experimental as of 7.0): new drivers (Apple GPU, NVMe, the Nova GPU
  driver, binder) in a memory-safe language, eliminating whole bug classes in new code.
* **Verified kernels:** seL4's functional-correctness proof (topic 40).

## 6. Side channels

Isolation can leak through **shared hardware state**:

* **Meltdown** (2018): out-of-order execution read kernel memory from user mode before the permission check retired; the
  value left traces in the cache. Fix: KPTI, then fixed CPUs.
* **Spectre:** train branch predictors so the victim speculatively executes a gadget that leaks secrets through the
  cache. Variants keep appearing (Retbleed, Inception, BHI). Mitigations: retpolines, IBRS/eIBRS, `lfence`, array index
  masking, and core scheduling (don't share a core's SMT siblings between trust domains).
* **Rowhammer:** repeatedly accessing DRAM rows flips bits in neighbouring rows, even in page tables.
* **Timing and power:** constant-time crypto; cache-partitioning research.

## 7. Boot and integrity

**Secure Boot** (UEFI, topic 28) verifies signatures from firmware to bootloader to kernel; with **kernel lockdown** and
**module signing**, unsigned code can't enter the kernel. **Measured boot** records hashes in the **TPM** for remote
attestation. **IMA/EVM** measure and appraise files at runtime, and **dm-verity** verifies a read-only root file system
block by block (Android, ChromeOS). **fs-verity** does the same per file.

## 8. Pitfalls

* **Denylist filters:** new system calls (`openat2`, `io_uring_setup`) bypass a denylist that only names old ones. Use
  allowlists, and default-deny.
* **Not checking the architecture** in seccomp filters.
* **Path-based checks with races** (TOCTOU, topic 23): check-then-open races with symlink swaps. Use `openat2` with
  `RESOLVE_BENEATH`, or Landlock, which checks at use time.
* **setuid programs that trust their environment** (`PATH`, `LD_PRELOAD`, which the loader ignores for setuid, but
  scripts don't).
* **Treating ASLR or canaries as complete defences:** they raise the cost; an info leak defeats them.
* **Running services as root** when a capability or two would do.

## 9. Check your understanding

1. State three of Saltzer and Schroeder's principles with an OS example of each.
2. Compare DAC, capabilities and MAC.
3. Why does seccomp require no_new_privs for unprivileged processes, and why check the architecture?
4. How does Landlock differ from seccomp in what it can express?
5. Walk through a stack overflow exploit and the mitigation that stops each step.
6. What do SMEP and SMAP prevent?

## 10. Practical

`practical/` (`make test`):

| File | Shows |
|---|---|
| `sandbox.h` | a seccomp-bpf filter builder (architecture check, then a rule per system call), and Landlock: ABI probe, ruleset, path-beneath rules, `restrict_self` |
| `test_security.c` | strict mode kills `getpid`; ERRNO makes `mkdir` fail with EPERM (and nothing is created); KILL_PROCESS gives SIGSYS; TRAP delivers SIGSYS with `si_syscall`; the filter survives `execve`; no filter without no_new_privs; no capabilities means `chown` to root fails; Landlock denies `/etc/passwd`, allows the sandbox directory, and blocks a `..` escape; NX faults until `mprotect`; ASLR gives each exec a different stack |
| `smash.c` | a `strcpy` stack overflow, built with and without `-fstack-protector-all` |
| `sandbox.c` | `sandbox -r PATH -w PATH -n -- cmd`: Landlock file rules plus a seccomp rule that makes `socket()` fail |
| `test.sh` | canary → SIGABRT "stack smashing detected"; no canary → SIGSEGV returning into `AAAAAAAA`; the sandbox allows `/etc` only when granted, and blocks a TCP connection |

```bash
make -C topics/37-os-security/practical test
topics/37-os-security/practical/bin/sandbox -r /usr -r /etc -w /tmp -n -- /bin/bash
```

## References

* Saltzer and Schroeder, "The Protection of Information in Computer Systems" (Proc. IEEE, 1975); Lampson, "Protection"
  (1971).
* OSTEP "Security" chapters; Anderson, *Security Engineering*, 3rd ed. (2020, free online).
* `man 2 seccomp`, `man 7 landlock`, `man 7 capabilities`; docs.kernel.org: "Seccomp BPF", "Landlock: unprivileged
  access control", "Linux Security Module Development", "Kernel Self-Protection".
* Aleph One, "Smashing the Stack for Fun and Profit" (Phrack 49, 1996); Shacham, "The Geometry of Innocent Flesh on the
  Bone: Return-into-libc without Function Calls" (CCS 2007).
* Kocher et al., "Spectre Attacks" and Lipp et al., "Meltdown" (IEEE S&P / USENIX Security 2019); Kim et al., "Flipping
  Bits in Memory Without Accessing Them" (ISCA 2014).
* Watson et al., "Capsicum: Practical Capabilities for UNIX" (USENIX Security 2010); Woodruff et al., "The CHERI
  capability model" (ISCA 2014).
