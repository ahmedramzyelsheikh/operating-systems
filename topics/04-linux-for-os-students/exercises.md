# 04 · Exercises — A tour of Linux for OS students

---

## 🟢 Basic

### B1. Find it in /proc

Where would you find: (a) the command line of process 1234; (b) how many file descriptors it has open; (c) its
current working directory; (d) the total RAM of the machine; (e) the load average?

<details>
<summary>Solution</summary>

(a) `/proc/1234/cmdline` (NUL-separated). (b) `ls /proc/1234/fd | wc -l`. (c) The `/proc/1234/cwd` symlink
(`readlink`). (d) `MemTotal` in `/proc/meminfo`. (e) `/proc/loadavg`.
</details>

### B2. Which man section?

Which section documents: (a) `fork`; (b) `fopen`; (c) `/etc/passwd`'s format; (d) the `kill` command; (e) the list of
signals; (f) `/dev/null`?

<details>
<summary>Solution</summary>

(a) 2. (b) 3. (c) 5 (`man 5 passwd`). (d) 1 (`man 1 kill`; `man 2 kill` is the system call). (e) 7 (`man 7 signal`).
(f) 4 (`man 4 null`).
</details>

### B3. Read the state

`ps -eo pid,stat,comm` shows a process in state `D` for a long time, and `kill -9` does nothing. What does that mean,
and where would you look next?

<details>
<summary>Solution</summary>

`D` is **uninterruptible sleep**: the task is waiting in the kernel for something it can't abandon midway, usually
I/O (a hung NFS server, a failing disk, a stuck device driver). Signals, even SIGKILL, are only acted on when the task
returns to an interruptible point, so `kill -9` waits.

**Look at:**

- `cat /proc/<pid>/stack` (root) or `echo w > /proc/sysrq-trigger` (dumps blocked tasks to `dmesg`), to see where in
  the kernel it's stuck.
- `cat /proc/<pid>/wchan`.
- `dmesg` for I/O errors or "task blocked for more than 120 seconds" (hung task) warnings.
- `iostat -x` and the storage or network mount it's using.
</details>

---

## 🟡 Medium

### M1. Extend minips

Add a `%CPU` column like `top`'s: the share of one CPU the process used over the last second. What must you measure,
and how do you compute it?

<details>
<summary>Solution</summary>

Read `utime + stime` (in clock ticks) for every process, sleep one second, and read again. Then:

```
%CPU = (Δ(utime + stime) / sysconf(_SC_CLK_TCK)) / Δwall_seconds × 100
```

A process using 2 cores fully shows 200% (top's default "Irix mode"). Divide by the number of CPUs for the share of
the whole machine. Processes that appear or disappear between samples need handling: match them by PID, and also by
start time (field 22 in `stat`), because PIDs are reused.
</details>

### M2. Spot the zombie leak

A server's process count grows by about 1,000 per hour, and `ps` shows many `<defunct>` entries with the same parent.
Explain the cause and the fix, and use `/proc` to confirm the parent.

<details>
<summary>Solution</summary>

The `<defunct>` entries are **zombies**: children that exited, but whose parent never called `wait`/`waitpid` to
collect their exit status. Each one keeps a PID and a small kernel structure. Eventually the PID limit is reached and
`fork` fails.

**Confirm:** `ps -eo pid,ppid,stat,comm | awk '$3 ~ /Z/'` shows the same PPID. `cat /proc/<ppid>/status` identifies the
parent.

**Fix in the parent:**

- Reap children: call `waitpid(-1, &st, WNOHANG)` in a loop from a SIGCHLD handler or the event loop.
- Or set `SIGCHLD` to `SIG_IGN` (or `SA_NOCLDWAIT`) if exit statuses aren't needed.
- Or use `pidfd`s with poll.

Killing the zombies does nothing (they're already dead). Killing the **parent** makes init (or a subreaper) adopt and
reap them. Topic 06 covers this in depth.
</details>

### M3. sysfs exploration

Using only `/sys`, find: (a) the I/O scheduler of your main disk; (b) the size of the L2 cache of CPU 0; (c) whether
transparent huge pages are enabled; (d) the MAC address of your network interface.

<details>
<summary>Solution</summary>

- **(a)** `cat /sys/block/<dev>/queue/scheduler`, e.g. `[none] mq-deadline` for NVMe. The active one is in brackets.
- **(b)** `cat /sys/devices/system/cpu/cpu0/cache/index2/size`. Check `index2/level` (should be 2) and `type`.
- **(c)** `cat /sys/kernel/mm/transparent_hugepage/enabled`, e.g. `always [madvise] never`.
- **(d)** `cat /sys/class/net/<iface>/address`.
</details>

---

## 🔴 Advanced

### A1. A process tree

Extend minips into `minipstree`: print the process tree with indentation, starting from PID 1, using only `/proc`.
Describe your data structure and how you handle processes that appear or disappear during the scan.

<details>
<summary>Solution</summary>

**Data structure:** one pass over `/proc` collects `(pid, ppid, comm)` into an array. Build a map from PID to a list of
children (an array of vectors, indexed by PID up to `/proc/sys/kernel/pid_max`, or a hash map). Then print with a
depth-first traversal from PID 1 (and from PID 2, `kthreadd`, for kernel threads), sorting children by PID.

**Races:**

- A process that exits during the scan is simply missing.
- A child whose parent wasn't captured (the parent exited after the child was read) is an orphan in the snapshot.
  Attach it to PID 1, or print it under an "(unknown parent)" root.
- For a consistent snapshot of one process's threads, read `/proc/<pid>/task` in the same pass.

Note that pstree prints threads in `{}`, which needs `/proc/<pid>/task`.
</details>

### A2. Why text?

`/proc` exposes kernel data as formatted text, which needs parsing (and invites bugs like the `)` in names). Argue for
and against this design, and name the alternatives Linux has added.

<details>
<summary>Solution</summary>

**For text:** universal (any language, `cat`, shell scripts), self-describing in many files (`status`), stable enough
for decades, and no special library is needed.

**Against:**

- **Parsing bugs**: names with `)`, spaces and newlines; locale-free numbers.
- **Cost**: formatting and parsing on every read (top reading `/proc` for thousands of processes uses noticeable CPU).
- **Atomicity**: reading several files for one process gives values from different moments.
- **Format evolution**: adding a field in the middle breaks positional parsers, so new fields go at the end.

**Alternatives:**

- **Netlink** sockets (a binary protocol), for networking (`ip`, `ss`) and taskstats.
- **Binary per-process APIs**, e.g. `pidfd`, plus `statx` for files (an extensible binary structure).
- **eBPF iterators** (`bpf_iter`) to dump kernel objects efficiently.
- The proposed `listmount`/`statmount` system calls (Linux 6.8) to replace parsing `/proc/self/mountinfo`.

Text stays for humans and simple tools; binary interfaces grow where performance or exactness matter.
</details>
