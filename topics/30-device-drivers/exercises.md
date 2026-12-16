# 30 · Exercises — Writing device drivers

---

## 🟢 Basic

### B1. Which return value?

What should `rb_read` return in each case: (a) 10 bytes buffered, the user asks for 100; (b) the buffer is empty and the
file was opened with `O_NONBLOCK`; (c) the user buffer pointer is invalid; (d) the process gets a signal while sleeping.

<details>
<summary>Solution</summary>

(a) **10** (a short read is normal). (b) **-EAGAIN**. (c) **-EFAULT** (from a failed `copy_to_user`). (d) **-ERESTARTSYS**:
the syscall layer then restarts the read if the handler has `SA_RESTART`, or returns `EINTR` to the user.
</details>

### B2. Spinlock or mutex?

The ring buffer is accessed from `read`/`write` (process context) only. Which lock fits? What changes if an interrupt
handler also adds data?

<details>
<summary>Solution</summary>

Process context only, with code that may sleep around it (waiting, `copy_to_user` can fault and sleep): a **mutex**, as in
the practical.

If an **interrupt handler** also writes to the buffer, it can't take a mutex (it can't sleep). Use a **spinlock** with
interrupts disabled in process context (`spin_lock_irqsave`), do the `copy_to_user` **outside** the lock (into or from a
temporary buffer, since copies can sleep), and call `wake_up` after releasing it.
</details>

### B3. ioctl numbers

Decode `_IOR('r', 1, int)`: what are the four fields, and why does the encoding matter?

<details>
<summary>Solution</summary>

**Direction** (read: the kernel writes data to user space), **size** of the argument (`sizeof(int)` = 4), **type** (the
magic `'r'` identifying the driver), and **number** (1). Encoding them avoids collisions between drivers' commands, lets
tools like `strace` decode them, and lets the kernel catch mismatched argument sizes between 32-bit and 64-bit callers
(compat ioctls).
</details>

---

## 🟡 Medium

### M1. Add mmap

Add `mmap` support so a process can map the ring buffer's memory read-only. What do you need in the driver, and what
synchronization problems appear?

<details>
<summary>Solution</summary>

- Allocate the buffer as whole pages (`vmalloc_user`, or `alloc_pages` for physically contiguous memory) instead of a
  static array, page-aligned.
- Implement `.mmap = rb_mmap`, which checks the requested size and flags (refuse `VM_WRITE` if read-only), then calls
  `remap_vmalloc_range(vma, buf, 0)` (or `remap_pfn_range` for contiguous pages, or a `vm_operations_struct` with a fault
  handler).

**Synchronization:** user space now reads the data directly, without going through `read`, so it needs to know the head
and count: export them in a shared control page (like io_uring's rings, topic 27), updated with release semantics, and
read with acquire semantics. Consumption would also have to be reported back (a write to the control page, or an ioctl).
And the driver must not free the buffer while it's mapped: the mapping holds a reference, so freeing happens in the VMA's
close callback, or only at unload once all mappings are gone.
</details>

### M2. Multiple instances

The practical has one global buffer. Make each `open()` get its own private buffer (like a socket pair per open). Which
`file_operations` change, and where do you keep the state?

<details>
<summary>Solution</summary>

- Add `.open = rb_open`: allocate a `struct rb_state { char buf[RB_SIZE]; size_t head, count; struct mutex lock;
  wait_queue_head_t readers, writers; }` with `kzalloc`, initialise its mutex and wait queues, and store the pointer in
  **`file->private_data`**.
- Add `.release = rb_release`: free it with `kfree`.
- In `read`/`write`/`poll`/`ioctl`, get the state from `file->private_data` instead of globals.

Descriptors shared through `fork` or `dup` still share one `struct file`, and therefore one buffer. Every new `open()`
gets a new buffer.
</details>

### M3. A probe that fails halfway

A PCI driver's `probe` enables the device, maps BAR 0, allocates DMA memory, then fails to request its IRQ. Show the
cleanup it needs without and with `devm_` helpers.

<details>
<summary>Solution</summary>

**Without devm:** an error-unwinding ladder:

```c
ret = request_irq(...);
if (ret) goto err_free_dma;
...
err_free_dma:  dma_free_coherent(...);
err_unmap:     pci_iounmap(pdev, regs);
err_disable:   pci_disable_device(pdev);
return ret;
```

Each step must be undone, in reverse order, on every error path and in `remove`. Getting it wrong leaks resources or
double-frees them.

**With devm/pcim:** `pcim_enable_device`, `pcim_iomap_region`, `dmam_alloc_coherent`, `devm_request_irq` register each
resource against the device. When probe returns an error (or the device is removed later), the driver core releases them
automatically in reverse order. The error path becomes `return ret;`.
</details>

---

## 🔴 Advanced

### A1. Fairness and a thundering herd

Ten processes are blocked in `read` on `/dev/ringbuf_lab`, and one write of 1 byte arrives. With `wake_up_interruptible`,
how many wake up, and how many get data? How would you change the driver?

<details>
<summary>Solution</summary>

`wake_up_interruptible` wakes **all** non-exclusive waiters on the queue: all ten wake up, take the mutex one at a time,
and nine find `count == 0` again and go back to sleep. That's wasted work (a thundering herd), and the order in which
they get the byte is arbitrary.

**Changes:**

- Use **exclusive waits** (`wait_event_interruptible_exclusive`) so that `wake_up` wakes only one exclusive waiter at a
  time, and wake one reader per chunk of data.
- Or wake **once per byte batch** with `wake_up_interruptible_nr`.
- Keep non-exclusive waiters for `poll` (all pollers must be told).

Pipes and sockets in the kernel use exclusive wake-ups for readers for exactly this reason.
</details>

### A2. Write the driver in Rust

Sketch how `ringbuf_lab` would look as a Rust kernel module using the kernel's Rust abstractions (`miscdevice`, `Mutex`,
`CondVar`, user-slice copies). What classes of bugs from the C version become compile-time errors?

<details>
<summary>Solution</summary>

**Sketch:** a `struct RingBuf { inner: Mutex<Inner>, readers: CondVar, writers: CondVar }`, with `Inner { buf: [u8; 4096],
head: usize, count: usize }`, registered through the `miscdevice` abstraction (implementing a `MiscDevice` trait with
`read_iter`/`write_iter`, `ioctl`, `open`). Reading locks `inner`, waits on `readers` with the guard (`CondVar::wait`
releases and re-acquires the lock, and returns on signals), copies into the user buffer through a `UserSliceWriter`, then
notifies `writers`.

**Bugs prevented by the type system:**

- Touching `head`/`count` **without holding the lock**: the data is only reachable through the mutex guard.
- **Forgetting to unlock** on an error path: the guard unlocks when dropped.
- **Dereferencing a user pointer directly**: user memory is only accessible through `UserSlice` types that perform checked
  copies.
- **Use-after-free** of per-open state: ownership and lifetimes tie it to the file.

Remaining logic bugs (a wrong wrap-around computation, a missing wake-up) are still possible, but whole categories of
memory and locking errors aren't.
</details>
