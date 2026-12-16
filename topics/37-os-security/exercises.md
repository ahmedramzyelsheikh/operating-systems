# 37 · Exercises — OS security

---

## 🟢 Basic

### B1. Read the permissions

`ls -l` shows `-rwsr-xr-x 1 root root /usr/bin/passwd` and `-rw-r----- 1 root shadow /etc/shadow`. Explain how an
ordinary user can change their password.

<details>
<summary>Solution</summary>

`/etc/shadow` is readable only by root and the `shadow` group, and writable only by root. `passwd` has the **setuid**
bit (`s` in the owner's execute position): when anyone runs it, the process's effective UID becomes the file's owner,
root. So `passwd` can update `/etc/shadow`, and it's trusted to only change the invoking user's own entry, after checking
their current password. Any bug in a setuid-root program is a privilege escalation, which is why distributions
minimise them (or use capabilities, or a privileged daemon reached over IPC instead).
</details>

### B2. Which mitigation?

For each, name the mitigation that stops it: (a) shellcode injected into a stack buffer is executed; (b) a ROP chain uses
hard-coded addresses from the distribution's libc; (c) a linear overflow overwrites the return address; (d) the kernel
dereferences a user-supplied pointer to user memory containing fake kernel structures.

<details>
<summary>Solution</summary>

(a) **NX / W^X:** the stack isn't executable. (b) **ASLR:** libc's base address is randomised per run (PIE does the
same for the executable). (c) **Stack canaries** detect it before `ret` (and a **shadow stack** would catch the mismatch
at `ret` even without a canary). (d) **SMAP:** the kernel faults when accessing user pages outside explicit
`copy_from_user` windows (SMEP stops it executing user pages).
</details>

### B3. Strict mode

What can a process do after `prctl(PR_SET_SECCOMP, SECCOMP_MODE_STRICT)`? Why was this mode useful, and why was
seccomp-bpf needed?

<details>
<summary>Solution</summary>

Only `read`, `write`, `_exit` (not even `exit_group`) and `sigreturn`, on descriptors it already has. Anything else
kills it. That suits pure computation on untrusted data: open the input and output pipes, enter strict mode, then
parse or decode (it was designed for CPU-sharing grids, and Chrome used it early on). Real programs need more: `mmap`
for memory, `futex` for threads, `clock_gettime`. seccomp-bpf (2012) allows a per-program policy, including argument
checks.
</details>

---

## 🟡 Medium

### M1. Design an allowlist

Write the policy (as a list of decisions) for a seccomp allowlist for an image-decoding worker that receives data on fd 0
and writes the result on fd 1. What goes wrong with an overly tight list, and how do you find what's needed?

<details>
<summary>Solution</summary>

**Policy:**

- Check the architecture, then **kill** on mismatch.
- **Allow:** `read` and `write` (optionally only for fds 0, 1 and 2, by checking `args[0]`), `exit_group`,
  `rt_sigreturn`.
- **Memory:** allow `mmap` without `PROT_EXEC` (check `args[2]`), `munmap`, `brk`, `mremap`, `madvise`.
- **Threads, if any:** allow `futex`, `sched_yield`, and `clone` with thread flags only. Allow `clock_gettime` (usually
  the vDSO, so it may never reach the kernel), and `getrandom`.
- **Default action:** `KILL_PROCESS`, or `ERRNO(ENOSYS)` while developing.

**Too tight** means crashes on rare paths: allocator growth, locale loading, error reporting, a newer glibc using
`clone3` or `rseq`.

**Finding what's needed:**

- Run the test corpus under `strace -f -c`, or with `SECCOMP_RET_LOG` to log without blocking.
- Fuzz.
- Keep the worker minimal, and do all setup (opening files, loading libraries) **before** installing the filter.
- libseccomp generates the BPF from a list and handles architecture details.
</details>

### M2. Landlock vs seccomp

A tool must only read files under `/data/in` and write under `/data/out`. Can seccomp enforce that? Why or why not, and
how does Landlock?

<details>
<summary>Solution</summary>

**Not reliably with seccomp.** It sees system call arguments as integers. For `openat(dirfd, path, ...)`, `path` is a
**pointer** into user memory, and BPF can't dereference it. Even if it could, the memory can change after the check
(TOCTOU from another thread), and paths can be relative, contain `..`, or go through symlinks. seccomp can only block
`open*` entirely, or use `USER_NOTIF` to ask a supervisor (which has the same TOCTOU care points).

**Landlock** is an LSM: it checks at the moment the kernel resolves the path to an inode, against rules attached to
directory hierarchies. So it handles relative paths, `..` and symlinks (the practical's `..` escape attempt fails). The
two combine well: Landlock for files, seccomp to reduce the reachable kernel surface.
</details>

### M3. Why no_new_privs?

Explain an attack that would be possible if an unprivileged process could install a seccomp filter and then exec a
setuid-root program.

<details>
<summary>Solution</summary>

**The attack:** the attacker installs a filter that makes a specific system call **fail** with a chosen error, then
execs a setuid-root program. Examples:

- `setuid()` returns EPERM. A program that drops privileges and ignores the error carries on as root.
- `write` to the audit log fails, or opening a config file fails, so a default permissive configuration applies.

The setuid program runs as root under a policy the attacker chose. That's the old "sendmail capabilities bug" (2000)
pattern.

**The fix:** `no_new_privs` means execve can't grant privileges (setuid bits and file capabilities are ignored), so a
filtered process can't become privileged. Privileged processes (`CAP_SYS_ADMIN`) may install filters without it.
</details>

---

## 🔴 Advanced

### A1. From overflow to shell

Without a canary, NX or ASLR, outline how an attacker turns `smash_nocanary` into a shell. Then explain, step by step,
what each mitigation forces the attacker to do instead.

<details>
<summary>Solution</summary>

**No mitigations:** send input = shellcode (`execve("/bin/sh")`) + padding + the address of `buf` (which is predictable)
over the return address. `greet` returns into the shellcode.

**+ NX:** the stack isn't executable, so reuse existing code. **ret2libc:** overwrite the return address with
`system`'s address, with a pointer to `"/bin/sh"` (found in libc) as the argument. On x86-64 arguments go in registers,
so first chain a `pop rdi; ret` gadget: **ROP**.

**+ ASLR:** libc's and the stack's addresses are unknown. The attacker needs an **info leak** (a format-string bug, an
out-of-bounds read) to learn libc's base, then computes the gadget addresses: a two-stage exploit. (On 32-bit systems,
brute force was feasible.)

**+ Canary:** the overflow must not change the canary, so leak it first (it's the same for the whole process, and fork
servers share it), or overwrite a different target (a function pointer, data) without crossing the canary.

**+ CFI / shadow stack:** a `ret` to an address that doesn't match the shadow stack faults, and indirect calls must land
on `endbr64` instructions. Attackers turn to data-only attacks (changing variables such as "is_admin"), or to
memory-safety bugs that a memory-safe language removes entirely.

Each layer turns a one-step exploit into a chain of bugs.
</details>

### A2. Threat-model a sandbox

Chrome's renderer runs untrusted web content. Describe the layers of its Linux sandbox and what each defends against.

<details>
<summary>Solution</summary>

**Process separation:** each site's renderer is a separate process (site isolation). A compromised renderer has only
its own site's data; the privileged **browser process** holds cookies and files and mediates all access over IPC (Mojo),
validating every message.

**Layer 1 (namespaces):** user, PID and network namespaces. The renderer can't see other processes or use the network
directly, and it's in an empty file-system view (chroot or empty mount namespace).

**Layer 2 (seccomp-bpf):** a tight allowlist with argument checks:

- Blocks most of the kernel attack surface (no `open`, `socket`, `ptrace`; restricted `ioctl`, `clone` and `mmap`
  flags).
- Some calls are trapped (SIGSYS) and **brokered**: forwarded to a trusted broker process that applies a policy (e.g.
  font files).

**Defends against:**

- Renderer exploits reading the user's files or talking to the network (namespaces plus the broker).
- Kernel exploits from the renderer (seccomp shrinks the reachable code).
- Attacks on other tabs (process and site isolation).

**What remains:**

- Bugs in the allowed system calls (kernel exploits through, e.g., futex have happened).
- Bugs in the browser process's IPC handling (the most common sandbox escape).
- GPU process bugs (the GPU driver is a big attack surface).
- Side channels (site isolation was accelerated by Spectre).

Chrome counters these with exploit-chain bug bounties, MiraclePtr/BackupRefPtr against use-after-free, and moving
components to Rust.
</details>
