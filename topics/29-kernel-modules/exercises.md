# 29 · Exercises — Kernel architecture and modules

---

## 🟢 Basic

### B1. Where in the tree?

In which top-level kernel directory would you find: (a) the EEVDF scheduler; (b) the ext4 file system; (c) the NVMe
driver; (d) x86 page-fault handling; (e) the TCP implementation; (f) the definition of `struct stat` that user space sees?

<details>
<summary>Solution</summary>

(a) `kernel/sched/` (`fair.c`). (b) `fs/ext4/`. (c) `drivers/nvme/`. (d) `arch/x86/mm/fault.c`. (e) `net/ipv4/tcp*.c`.
(f) `include/uapi/asm-generic/stat.h` (and arch-specific uapi headers): `uapi` is the user-space ABI.
</details>

### B2. Module or built-in?

Why are most drivers built as modules in distribution kernels, while some code must be built in?

<details>
<summary>Solution</summary>

**Modules:** one kernel image must support thousands of possible devices, but each machine needs a few. Modules keep
memory use small, and load only what's present (udev loads them by modalias).

**Built in:** code needed **before** modules can be loaded (core scheduling and memory management, and whatever is
needed to reach the root file system if there's no initramfs), and features that can't be modular (some architecture
code, core security hooks). With an initramfs, even storage drivers can be modules (topic 28).
</details>

### B3. Read an oops

`dmesg` shows `BUG: kernel NULL pointer dereference, address: 0000000000000008` and `RIP: 0010:my_read+0x1c/0x60 [mydrv]`.
What does it tell you, and what happens next?

<details>
<summary>Solution</summary>

The kernel dereferenced address 8, likely a field at offset 8 of a NULL struct pointer, inside the function `my_read`, 28
bytes into a 96-byte function, in the module `mydrv`. The stack trace below it shows how it got there (e.g. from `vfs_read`).

Next: the kernel kills the current task (an oops), marks itself **tainted**, and continues, possibly in an inconsistent
state (with `panic_on_oops=1`, it panics instead). Resolve the location with `gdb mydrv.ko` → `list *(my_read+0x1c)`, or
`scripts/faddr2line`.
</details>

---

## 🟡 Medium

### M1. Extend hello_lab with a writable parameter

Make `name` writable at run time (`echo alice | sudo tee /sys/module/hello_lab/parameters/name`). What changes in the code,
and what concurrency issue appears?

<details>
<summary>Solution</summary>

Change the permission to `0644` in `module_param(name, charp, 0644)`. The kernel's parameter code then accepts writes,
replacing the string.

**Concurrency issue:** `hello_show` may be reading `name` while a write replaces it (and frees the old string). Protect it:
use a custom `kernel_param_ops` with a setter that takes a mutex (or `kernel_param_lock`), copy the string into a buffer
owned by the module, and take the same lock (or RCU) in `hello_show`. That's the general rule: anything user space can
change at run time needs synchronization with everything that reads it.
</details>

### M2. Invalid module format

`insmod hello_lab.ko` fails with "Invalid module format", and `dmesg` says "version magic '6.12.0' should be
'6.12.8-generic'". Explain and fix.

<details>
<summary>Solution</summary>

The module was built against different kernel headers than the running kernel. The **vermagic** string (kernel version,
SMP, preemption model, module-versioning settings) is embedded in each module and must match. Because there's no stable
in-kernel ABI, a mismatched module could call functions with different signatures or structs with different layouts.

**Fix:** install `linux-headers-$(uname -r)`, and rebuild against `/lib/modules/$(uname -r)/build` (as the practical's
Makefile does). For drivers that must survive kernel upgrades, package them with DKMS, which rebuilds them automatically.
</details>

### M3. Atomic context

A driver's interrupt handler calls `kmalloc(size, GFP_KERNEL)`, and another function takes a mutex while holding a
spinlock. With `CONFIG_DEBUG_ATOMIC_SLEEP`, both print "BUG: sleeping function called from invalid context". Explain, and
fix both.

<details>
<summary>Solution</summary>

`GFP_KERNEL` allocations may **sleep** (to reclaim memory), and so may `mutex_lock`. An interrupt handler, or code holding a
spinlock (with preemption disabled), runs in **atomic context**, where the scheduler can't switch away. Sleeping there
can deadlock (the spinlock holder sleeps, and another CPU spins forever) or corrupt state.

**Fixes:** in the interrupt handler, use `GFP_ATOMIC` (may fail, so handle NULL), or better, preallocate buffers, or
move the work to a threaded IRQ or workqueue (topic 21). For the second case, restructure: take the mutex **before** the
spinlock, or replace the spinlock with a mutex if the section can sleep, or the mutex with a spinlock if it can't.
</details>

---

## 🔴 Advanced

### A1. A module with a timer and a kthread

Extend `hello_lab` with (a) a timer (`timer_setup`, `mod_timer`) that increments a counter every second, and (b) a kernel
thread (`kthread_run`) that wakes when the counter reaches multiples of 10 and logs a message. Describe the cleanup
needed in `exit`, and the context each callback runs in.

<details>
<summary>Solution</summary>

- **Timer callback:** runs in **softirq context** (atomic: no sleeping). It increments an atomic counter, wakes the thread
  with `wake_up_process` or a wait queue if `counter % 10 == 0`, and re-arms itself with `mod_timer(&t, jiffies + HZ)`.
- **Kernel thread:** a normal schedulable task (`kthread_run(fn, data, "hello_lab")`) that can sleep. Its loop:
  `while (!kthread_should_stop()) { wait_event_interruptible(wq, multiple_ready || kthread_should_stop()); pr_info(...); }`.
- **`exit` must undo, in order:**
  1. Stop the timer from re-arming, and wait for a running callback to finish: `timer_shutdown_sync()` (or
     `del_timer_sync`).
  2. Stop the thread: `kthread_stop()`, which sets the stop flag, wakes it, and waits for it to exit.
  3. Remove the `/proc` entry.

If the timer fires after the module's code is unloaded, the kernel jumps into freed memory and crashes. That's the
classic module-unload bug.
</details>

### A2. Contribute a patch

Describe the process of getting a one-line fix (a typo in a driver's error message) into the mainline kernel, from
finding the right people to seeing it in a release.

<details>
<summary>Solution</summary>

1. Clone the relevant subsystem tree (or mainline), and make the change on a branch.
2. Commit with a proper message: a subject `subsystem: driver: fix typo in error message`, a short explanation, and a
   **`Signed-off-by:`** line (the Developer's Certificate of Origin, `git commit -s`).
3. Check it: `scripts/checkpatch.pl`, and build the affected file.
4. Find the recipients: `scripts/get_maintainer.pl` lists the maintainers and mailing lists for the touched files.
5. Send it as plain-text email: `git format-patch -1` then `git send-email --to=<maintainer> --cc=<list>` (no attachments,
   no HTML).
6. Respond to review; resend as v2 with changes noted below the `---` line if asked.
7. The maintainer applies it to their tree. It flows to linux-next, then to Linus during the next **merge window**, and
   appears in the next mainline release; if it's a bug fix, it may also be backported to stable kernels (a
   `Cc: stable@vger.kernel.org` tag).

The kernelnewbies "FirstKernelPatch" page and the "Submitting patches" document describe the details.
</details>
