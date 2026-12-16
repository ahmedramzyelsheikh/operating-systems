# 29 · Kernel architecture and modules

> This topic opens the kernel itself: how the Linux source tree is organised, how the kernel is built (Kconfig, kbuild),
> what kernel code can and can't do compared with user code (no libc, no floating point, a small fixed stack, no
> sleeping in atomic context, every pointer from user space distrusted), and **loadable kernel modules**, the way
> drivers and file systems are added to a running kernel. It covers the module lifecycle (`insmod`/`modprobe`,
> init and exit functions, parameters, dependencies, symbol exports and the GPL boundary), interfaces to user space
> (procfs, sysfs, debugfs, character devices), the kernel log, module signing, and how kernel development works.
> Practical: `hello_lab`, a real module with parameters and a `/proc` file built with `seq_file`. Its `test.sh` builds it
> with kbuild against your kernel's headers and, with root, loads it, reads it, checks sysfs and the kernel log, refuses
> a bad parameter, and unloads it (fully exercised in CI).

---

## 1. A map of the source tree

| Directory | Contents |
|---|---|
| `kernel/` | Core: scheduler (`kernel/sched/`), signals, fork/exit, timers, locking, RCU, BPF (`kernel/bpf/`) |
| `mm/` | Memory management: page allocator, slab, page cache, reclaim, mmap |
| `fs/` | The VFS and file systems (ext4, btrfs, xfs, proc, fuse ...) |
| `net/` | Networking: sockets, TCP/IP, netfilter, XDP |
| `drivers/` | Device drivers: the majority of the code (≈ 70% of lines) |
| `arch/` | Architecture-specific code (x86, arm64, riscv ...): boot, entry, paging, interrupts |
| `block/` | The block layer (blk-mq, I/O schedulers) |
| `include/` | Headers (`include/linux/`, and `include/uapi/` for the user-space ABI) |
| `security/` | LSMs: SELinux, AppArmor, Landlock |
| `rust/` | Rust support and abstractions (no longer experimental since Linux 7.0) |
| `Documentation/` | The documentation published at docs.kernel.org |

Browse it online with **Elixir** (elixir.bootlin.com), which cross-references every identifier across versions.

## 2. Building the kernel

```bash
make defconfig            # or: cp /boot/config-$(uname -r) .config && make olddefconfig
make menuconfig           # Kconfig: choose features as built-in (y), module (m) or absent (n)
make -j$(nproc)           # kbuild: vmlinux, bzImage, and all modules
sudo make modules_install install
```

Kconfig options (`CONFIG_...`) select features; **kbuild** compiles them. A feature can be **built in** (always present)
or a **module** (a `.ko` file loaded on demand). Distribution kernels build most drivers as modules.

## 3. Kernel code is different

| User space | Kernel |
|---|---|
| libc (`printf`, `malloc`) | Kernel APIs: `printk`/`pr_info`, `kmalloc`/`kfree`, `vmalloc`, `kzalloc` |
| A crash kills the process | A bug can crash or corrupt the whole system (an oops or panic) |
| 8 MiB stack, growable | A fixed **16 KiB** stack per thread on x86-64: no big local arrays, no deep recursion |
| Floating point anywhere | No FPU use, except inside `kernel_fpu_begin/end` |
| Memory is virtual and swappable | Kernel memory is never swapped; allocation can fail and must be checked |
| Pointers are yours | User pointers must be accessed with `copy_from_user`/`copy_to_user`/`get_user`: they may be invalid or malicious |
| Sleep whenever | **Atomic context** (interrupt handlers, while holding a spinlock, with preemption off) must never sleep: no `kmalloc(GFP_KERNEL)`, no mutexes |
| Concurrency is optional | Every piece of code may run on several CPUs at once, and be interrupted |

Mistakes produce an **oops** (a kernel fault with a register dump and stack trace in `dmesg`), and the kernel is then
**tainted**. Debug kernels add KASAN (memory errors), lockdep (topic 12), KCSAN (topic 14), and `CONFIG_DEBUG_ATOMIC_SLEEP`.

## 4. Loadable modules

```mermaid
sequenceDiagram
  participant U as admin
  participant K as kernel
  participant M as hello_lab.ko
  U->>K: insmod hello_lab.ko name=student (finit_module)
  K->>K: verify signature (if required), relocate, resolve symbols
  K->>M: hello_init()
  M->>K: proc_create("hello_lab"), pr_info(...)
  Note over U,K: cat /proc/hello_lab → hello_show() runs in the kernel
  U->>K: rmmod hello_lab (delete_module)
  K->>M: hello_exit(): proc_remove, pr_info
```

* **`insmod file.ko`** loads one file; **`modprobe name`** also loads dependencies (from `modules.dep`) and applies
  configuration from `/etc/modprobe.d/`. `rmmod`/`modprobe -r` unload, `lsmod` lists, `modinfo` describes.
* **Init and exit:** `module_init(fn)` runs at load (returning an error refuses the load: the practical's `times=0` gets
  `-EINVAL`), and `module_exit(fn)` must undo everything init did.
* **Parameters:** `module_param(name, type, perm)`, settable at load time, visible in `/sys/module/<mod>/parameters/`.
* **Symbols:** modules can only call functions the kernel (or other modules) export with `EXPORT_SYMBOL` or
  `EXPORT_SYMBOL_GPL`. GPL-only symbols are available only to modules declaring a GPL-compatible `MODULE_LICENSE`. The
  kernel has **no stable in-kernel ABI**: modules must be rebuilt for each kernel version (unlike the stable user-space
  syscall ABI). Out-of-tree drivers are maintained with **DKMS** for this reason.
* **Automatic loading:** udev loads drivers for detected hardware by matching the device's `modalias` against modules'
  ID tables (topic 21).

## 5. Talking to user space

| Interface | Use | Example |
|---|---|---|
| **procfs** (`/proc`) | Process info and (historically) assorted kernel state | The practical's `/proc/hello_lab`, with `seq_file` |
| **sysfs** (`/sys`) | One value per file, tied to the device model | Module parameters, device attributes |
| **debugfs** (`/sys/kernel/debug`) | Anything, for debugging only (no ABI promise) | Driver internals |
| **Character device** (`/dev/x`) | Read, write, ioctl, mmap, poll | Topic 30 |
| **Netlink** | Structured messages (networking, uevents) | `ip`, udev |
| **System calls** | New core functionality (a high bar to add) | — |

`seq_file` builds the output in a buffer on each read, handling partial reads and offsets correctly, which is why the
practical's read counter increases with every `cat`.

## 6. The kernel log

`printk` (or `pr_info`, `pr_warn`, `pr_err`, `dev_info` for devices) writes to the kernel's ring buffer, with levels 0
(emergency) to 7 (debug). Read it with `dmesg` (often requires root: `kernel.dmesg_restrict`) or `journalctl -k`. Dynamic
debug lets you enable `pr_debug` messages at run time (`/sys/kernel/debug/dynamic_debug/control`).

## 7. Module signing and lockdown

With `CONFIG_MODULE_SIG_FORCE`, or under Secure Boot **lockdown**, the kernel refuses unsigned modules. Sign your own with
a key enrolled as a Machine Owner Key (`mokutil --import`), using `scripts/sign-file`. The practical's `test.sh` reports a
clear skip if the kernel refuses to load it. Loading any out-of-tree or unsigned module taints the kernel
(`/proc/sys/kernel/tainted`).

## 8. How kernel development works

* Linus Torvalds releases a new mainline version roughly every **9–10 weeks**: a 2-week **merge window**, then weekly
  release candidates (-rc1 … -rc7/8).
* **Stable** releases (Greg Kroah-Hartman) backport fixes; **long-term** (LTS) kernels are maintained for years (6.12 and
  6.18 until Dec 2028 at the time of writing). Version numbers are just counters: 6.19 was followed by 7.0 in 2026.
* Changes are patches sent by email to subsystem maintainers and mailing lists (`scripts/get_maintainer.pl`,
  `git send-email`, lore.kernel.org), reviewed, then pulled up a tree of maintainer branches.
* **Rust for Linux:** new drivers can be written in Rust, with safe abstractions over kernel APIs (topic 40).
* Start with LWN's kernel coverage, kernelnewbies.org, the Linux Foundation's free LFD103 course, and the Linux Kernel
  Module Programming Guide.

## 9. Pitfalls

* **Forgetting to undo something in `exit`** (a `/proc` entry or timer left behind, then a crash after unloading).
* **Sleeping in atomic context**, and big arrays on the 16 KiB stack.
* **Trusting user pointers**, or copying without `copy_from_user`.
* **Not checking `kmalloc`'s return value.**
* **Building against headers that don't match the running kernel** ("Invalid module format").
* **Testing modules on your main machine.** Use a VM, so an oops costs a reboot of the VM.

## 10. Check your understanding

1. Name five top-level directories of the kernel source and what they hold.
2. List four ways kernel code differs from user code.
3. What happens during `insmod`, and what if `module_init` returns an error?
4. What's the difference between `EXPORT_SYMBOL` and `EXPORT_SYMBOL_GPL`? Why must modules be rebuilt for each kernel?
5. Compare procfs, sysfs and debugfs as interfaces.
6. What do module signing and lockdown prevent?

## 11. Practical

`practical/` (`make test`):

| File | Shows |
|---|---|
| `hello_lab.c` | `module_param`, `module_init`/`module_exit`, `pr_info`, a `/proc` file with `seq_file` and `proc_ops`, an atomic counter, `current` and `jiffies` |
| `Kbuild` | the one line kbuild needs (`obj-m := hello_lab.o`) |
| `Makefile` | `make module` builds against `/lib/modules/$(uname -r)/build` |
| `test.sh` | build; `modinfo` parameters; with root: `times=0` refused, load, two greetings, persistent counter, sysfs parameter, lsmod, unload removes `/proc` entry, exit message in `dmesg` (skips clearly without headers or root) |

```bash
sudo apt install linux-headers-$(uname -r)
make -C topics/29-kernel-modules/practical test
cd topics/29-kernel-modules/practical && make module && sudo insmod hello_lab.ko name=you && cat /proc/hello_lab && sudo rmmod hello_lab
```

## References

* Peter Jay Salzman, Michael Burian, Ori Pomerantz, Bob Mottram & Jim Huang, *The Linux Kernel Module Programming Guide*
  (sysprog21, continuously updated for 6.x).
* docs.kernel.org: "Building External Modules", "The kernel's command-line parameters", "seq_file", "Kernel module
  signing facility"; "A guide to the Kernel Development Process".
* Kaiwan Billimoria, *Linux Kernel Programming*, 2nd ed. (Packt, 2024; kernel 6.1 LTS).
* Linux Foundation, LFD103 "A Beginner's Guide to Linux Kernel Development" (free); Bootlin's free training slides.
* Robert Love, *Linux Kernel Development*, 3rd ed. (2010; old APIs, still a readable overview of the core).
* Elixir cross-referencer (elixir.bootlin.com); LWN.net kernel index; kernelnewbies.org.
