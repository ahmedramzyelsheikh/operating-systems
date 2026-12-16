# 04 · A tour of Linux for OS students

> Linux is the laboratory for this whole repository, and it's unusually transparent: almost everything the kernel
> knows is readable as text under `/proc` and `/sys`, every interface is documented in `man` pages, and a small set
> of tools shows what processes, memory, files and the network are doing. This topic is a guided tour of that
> toolbox: the shell essentials, the file system layout, `/proc` and `/sys`, the man-page sections, and the commands
> later topics rely on. It also shows how to set up a safe practice environment (WSL 2, a VM, or a container).
> Practical: `minips`, a `ps` written from scratch by parsing `/proc`, tested against processes in known states
> (running, sleeping, zombie) and a deliberately nasty process name.

---

## 1. Setting up

* **WSL 2** on Windows runs a real Linux kernel in a lightweight VM. It's enough for everything except some kernel
  module and KVM work.
* **A VM** (QEMU/KVM, VirtualBox, UTM on macOS, multipass) is best for kernel modules and anything that might crash.
* **Containers** share the host kernel, so they can't load modules or change kernel settings.
* **A cloud VM** works for everything, including real hardware counters with `perf`.

```bash
sudo apt install build-essential gdb strace ltrace linux-tools-common linux-tools-$(uname -r) \
                 linux-headers-$(uname -r) bpftrace sysstat manpages-dev manpages-posix-dev
```

## 2. The file system layout

| Path | Contains | Topic |
|---|---|---|
| `/bin`, `/usr/bin` | Programs (on modern distributions, `/bin` → `/usr/bin`) | 32 |
| `/lib`, `/usr/lib` | Shared libraries, kernel modules (`/lib/modules/$(uname -r)`) | 29, 32 |
| `/etc` | Configuration | — |
| `/home`, `/root` | User files | 23 |
| `/var` | Variable data: logs, caches, spools | — |
| `/tmp` | Temporary files (often a `tmpfs` in RAM) | 23 |
| `/dev` | Device nodes (`/dev/sda`, `/dev/null`, `/dev/kvm`) | 21, 30 |
| `/proc` | Processes and kernel state (procfs) | here |
| `/sys` | Devices, drivers, kernel objects (sysfs) | 21, 30 |
| `/boot` | Kernel images, initramfs, bootloader config | 28 |
| `/run` | Runtime state since boot (PID files, sockets) | — |

`mount`, `findmnt` and `df -hT` show what's mounted where, and which file system type each mount uses.

## 3. /proc: the kernel as text files

`/proc` isn't on disk: every read calls a kernel function that formats the current state.

| File | Shows |
|---|---|
| `/proc/<pid>/stat`, `status` | State, parent, CPU time, memory, threads |
| `/proc/<pid>/maps`, `smaps` | The address space (topic 15) |
| `/proc/<pid>/fd/` | Open file descriptors, as symlinks |
| `/proc/<pid>/cmdline`, `environ` | Arguments and environment |
| `/proc/<pid>/task/<tid>/` | Each thread |
| `/proc/<pid>/sched`, `schedstat` | Scheduler statistics (topic 08) |
| `/proc/cpuinfo`, `meminfo`, `loadavg`, `stat` | CPUs, memory, load, global counters (topic 34) |
| `/proc/interrupts`, `softirqs` | Interrupt counts per CPU (topic 21) |
| `/proc/sys/` | Tunable kernel parameters (`sysctl`) |

```bash
cat /proc/self/status             # "self" is whichever process opens it
ls -l /proc/$$/fd                 # your shell's open files
cat /proc/$$/stat                 # the single-line format minips parses
sysctl vm.swappiness              # same as cat /proc/sys/vm/swappiness
```

**Process states** in `/proc/<pid>/stat` and in `ps`:

```mermaid
stateDiagram-v2
  [*] --> R: fork/clone
  R --> S: wait for event (interruptible)
  R --> D: wait for I/O (uninterruptible)
  S --> R: event / signal
  D --> R: I/O done
  R --> T: SIGSTOP / ptrace
  T --> R: SIGCONT
  R --> Z: exit
  Z --> [*]: parent wait()s
```

`R` means running or runnable, `S` sleeping, `D` uninterruptible sleep (usually I/O; can't be killed), `T` stopped,
`Z` zombie (exited, not yet reaped), and `I` an idle kernel thread.

## 4. /sys: devices and drivers

sysfs mirrors the kernel's device model: `/sys/class/net/eth0/`, `/sys/block/nvme0n1/queue/scheduler`,
`/sys/devices/system/cpu/cpu0/cache/`, `/sys/kernel/mm/transparent_hugepage/enabled`. The rule is one value per file,
and many files are writable by root to change behaviour.

## 5. man pages

| Section | Contents | Example |
|---|---|---|
| 1 | Commands | `man 1 ls` |
| 2 | System calls | `man 2 fork` |
| 3 | Library functions | `man 3 printf` |
| 4 | Devices | `man 4 null` |
| 5 | File formats | `man 5 proc` |
| 7 | Overviews and conventions | `man 7 signal`, `man 7 namespaces` |
| 8 | Administration commands | `man 8 mount` |

`man -k keyword` searches. The Linux man-pages project's pages are also at man7.org, and the POSIX versions (`man 3p`)
show what's portable versus Linux-specific.

## 6. The toolbox

| Question | Tools | Topics |
|---|---|---|
| Which processes are there? | `ps`, `top`/`htop`, `pstree`, `pgrep` | 05 |
| What is a process doing? | `strace`, `ltrace`, `gdb`, `/proc/<pid>/stack` (root), `perf trace` | 03, 33 |
| What files and sockets are open? | `lsof`, `ss`, `ls -l /proc/<pid>/fd` | 23, 31 |
| Memory? | `free -h`, `vmstat 1`, `pmap`, `smem`, `/proc/meminfo` | 15–20 |
| CPU and scheduling? | `mpstat`, `pidstat`, `uptime`, `chrt`, `taskset`, `nice` | 08 |
| Disks and I/O? | `iostat -x`, `lsblk`, `blktrace`, `fio` | 22, 26 |
| Kernel messages? | `dmesg`, `journalctl -k` | 28, 29 |
| Performance profiles? | `perf stat`, `perf record`, `bpftrace`, flame graphs | 33, 34 |

## 7. How ps works

`ps` and `top` have no special access: they `readdir("/proc")`, open `stat` and `status` for every numeric
directory, and format what they read. The practical's `minips` does the same in about 100 lines. Two subtleties:

* **Races:** a process can exit between listing `/proc` and opening its files, so failures must be expected and
  skipped.
* **Parsing:** the name field is in parentheses and can contain anything, including `)` and spaces. The only safe
  parse is from the first `(` to the **last** `)`, which the test checks with the name `x) y (z`.

## 8. Pitfalls

* **Running experiments on your main machine as root.** Use a VM for kernel work.
* **Trusting the output format of human-oriented tools in scripts.** Use `ps -o`, `--json` flags, or read `/proc`.
* **Confusing `top`'s VIRT with memory use.** Virtual size includes reserved-but-unused mappings; RSS is what's
  resident (topic 20).
* **Forgetting that `/proc` shows the view of the reader's namespaces** (topic 36): inside a container, you see the
  container's processes.

## 9. Check your understanding

1. Why does reading `/proc/meminfo` cost no disk I/O?
2. What do the states R, S, D, T and Z mean? Which can't be killed with SIGKILL, and why?
3. How do `ps` and `top` get their information?
4. Where do you look up a system call versus a library function versus a file format?
5. Why must a tool that lists processes tolerate errors when opening `/proc/<pid>/stat`?

## 10. Practical

`practical/` (`make test`):

| File | Shows |
|---|---|
| `proc.c`, `proc.h` | parsing `/proc/<pid>/stat` safely (first `(` to last `)`), reading `VmRSS`, iterating `/proc` |
| `minips.c` | a `ps -eo pid,ppid,stat,nlwp,rss,time,comm` clone |
| `test_proc.c` | our own pid/ppid/name/state; a thread raises the thread count; a sleeping child is `S`, an exited one `Z` until `wait()`; the name `x) y (z` parses |

```bash
make -C topics/04-linux-for-os-students/practical test
topics/04-linux-for-os-students/practical/bin/minips | head
```

## References

* `man 5 proc`, `man 7 hier`, `man 1 ps`, `man 7 man-pages` (man7.org).
* Brian Ward, *How Linux Works*, 3rd ed. (No Starch, 2021).
* William Shotts, *The Linux Command Line* (free at linuxcommand.org).
* Julia Evans, wizard zines and jvns.ca (/proc, strace, debugging tools).
* The kernel's own documentation: docs.kernel.org, "The /proc Filesystem" (admin-guide).
* Brendan Gregg, "Linux Performance" tool maps (brendangregg.com/linuxperf.html).
