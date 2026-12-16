# 30 · Writing device drivers

> A driver is the code that makes a device usable through standard kernel interfaces. This topic writes one: a
> **character device** registered as a **misc device**, with `read`/`write` that block on **wait queues**, non-blocking
> mode, `poll` support (so it works with select/poll/epoll), and `ioctl` commands. Around it, the topic covers the
> driver model (buses, devices, drivers, `probe`), how real drivers talk to hardware (MMIO, interrupts, DMA, topic 21),
> platform devices and the **device tree** on embedded systems, the `devm_` managed-resource helpers, user-space
> drivers (VFIO, UIO), and Rust drivers.
> Practical: `ringbuf_lab`, a 4 KiB pipe-like device at `/dev/ringbuf_lab`, and a user-space test suite covering
> wrap-around, partial writes, `EAGAIN`, `poll`, a reader blocked in the driver until another process writes, and
> ioctls (built and exercised in CI with root).

---

## 1. Kinds of drivers

| Class | Interface | Examples |
|---|---|---|
| **Character** | `/dev/x` with `file_operations` (read, write, ioctl, mmap, poll) | Serial ports, input devices, GPUs, `/dev/kvm`, most custom hardware |
| **Block** | Block devices through the block layer (blk-mq, topic 22) | NVMe, SCSI, virtio-blk |
| **Network** | Network interfaces (`net_device`), not files | Ethernet, Wi-Fi, virtio-net |
| **Subsystem drivers** | Plug into a framework | DRM (graphics), ALSA (sound), V4L2 (video), IIO (sensors), input, hwmon |

Most real drivers plug into a **subsystem framework** instead of exposing raw character devices: the framework provides
the user-space interface, and the driver provides the hardware specifics.

## 2. The character device interface

User space calls `open`, `read`, `write`, `ioctl`, `poll` and `mmap` on `/dev/x`. The VFS routes them through the device's
major and minor numbers to the driver's `struct file_operations`:

```c
static const struct file_operations rb_fops = {
    .owner          = THIS_MODULE,
    .read           = rb_read,          // ssize_t (*)(struct file *, char __user *, size_t, loff_t *)
    .write          = rb_write,
    .poll           = rb_poll,
    .unlocked_ioctl = rb_ioctl,
    .llseek         = noop_llseek,
};
```

**Registering:** the classic way is `alloc_chrdev_region` + `cdev_add` + `device_create` (to get a `/dev` node through
udev). For a single simple device, a **misc device** (`misc_register`) does all three: major 10, a dynamic minor, and the
node created automatically, which is what the practical uses.

## 3. Blocking I/O with wait queues

```mermaid
sequenceDiagram
  participant R as reader process
  participant D as driver
  participant W as writer process
  R->>D: read() — buffer empty
  D->>D: wait_event_interruptible(readers, count > 0) — R sleeps
  W->>D: write("wake")
  D->>D: copy_from_user, count += 4
  D->>R: wake_up_interruptible(&readers)
  D->>D: R re-checks count > 0, copies to user
  D->>R: read() returns 4
```

The rules:

* **Never sleep holding a spinlock.** The practical uses a **mutex** (which may sleep) for the buffer, and releases it
  before waiting.
* **Re-check the condition after waking** (`wait_event` does it in a loop): another reader may have taken the data first,
  exactly like condition variables (topic 11).
* **Interruptible waits** return `-ERESTARTSYS` when a signal arrives, so the user can Ctrl-C a blocked read; the syscall
  layer restarts or returns `EINTR` (topic 06).
* **`O_NONBLOCK`:** return `-EAGAIN` instead of sleeping (the practical checks it on full and empty buffers).
* **Partial transfers:** `read`/`write` return how many bytes they moved; a write to a nearly full buffer moves what fits
  (the practical writes 8,192 bytes and gets 4,096).

## 4. poll

`poll`, `select` and `epoll` (topic 27) ask each file "are you ready?". The driver's `poll` method registers the caller on
its wait queues with `poll_wait` (which doesn't sleep), then returns the current readiness (`EPOLLIN`, `EPOLLOUT`). When
the driver later calls `wake_up` on those queues, the kernel re-polls and wakes the waiting process. That's all it takes
for a device to work in an event loop.

## 5. ioctl

`ioctl(fd, cmd, arg)` carries device-specific commands that don't fit read/write. Command numbers are built with
`_IO`, `_IOR`, `_IOW`, `_IOWR` (type, number, direction and argument size), so commands of different drivers don't
collide. Unknown commands must return **`-ENOTTY`**. Arguments are user pointers: use `get_user`/`put_user`/`copy_from_user`.
Prefer read/write, sysfs or a proper subsystem over growing a large ioctl interface, which is hard to keep compatible.

## 6. The driver model and probe

Real hardware drivers don't create devices in `module_init`: they register a **driver** with a bus, and the bus calls
their **`probe`** when a matching device appears:

```c
static const struct pci_device_id ids[] = { { PCI_DEVICE(0x1234, 0x5678) }, { } };
MODULE_DEVICE_TABLE(pci, ids);          // lets udev autoload the module (topic 21)

static int my_probe(struct pci_dev *pdev, const struct pci_device_id *id)
{
    void __iomem *regs;
    pcim_enable_device(pdev);                                   // devm/pcim: undone automatically on remove
    regs = pcim_iomap_region(pdev, 0, "mydrv");                 // map BAR 0 (MMIO registers)
    dma_set_mask_and_coherent(&pdev->dev, DMA_BIT_MASK(64));    // DMA (topic 21)
    devm_request_irq(&pdev->dev, pci_irq_vector(pdev, 0), my_irq, 0, "mydrv", priv);
    return 0;                                                   // then register with a subsystem (net, block, misc...)
}
static struct pci_driver my_driver = { .name = "mydrv", .id_table = ids, .probe = my_probe, .remove = my_remove };
module_pci_driver(my_driver);
```

**`devm_` helpers** (device-managed resources) release memory, IRQs and mappings automatically when the device is
removed or probe fails, which eliminates a whole class of cleanup bugs.

## 7. Platform devices and the device tree

On embedded SoCs (Arm, RISC-V), many devices sit on internal buses that can't be enumerated. The **device tree**
describes them to the kernel:

```dts
uart0: serial@10000000 {
    compatible = "ns16550a";
    reg = <0x10000000 0x100>;      /* MMIO registers */
    interrupts = <10>;
    clock-frequency = <3686400>;
};
```

The kernel creates a **platform device** for each node, and a platform driver whose `of_match_table` contains
`"ns16550a"` gets probed, reading `reg` and `interrupts` from the node. PCs describe such devices with **ACPI** instead
(topic 28).

## 8. Drivers outside the kernel, and in Rust

* **UIO** and **VFIO**: map a device's registers into a user-space process and receive interrupts through a file
  descriptor; VFIO adds IOMMU protection, so user-space drivers can do DMA safely (DPDK, SPDK, device assignment to VMs in
  topic 35).
* **Rust drivers:** since Linux 6.x, drivers can be written in Rust with safe abstractions (e.g. the Nova GPU driver, NVMe
  and network PHY drivers in Rust), where ownership rules prevent use-after-free and data races at compile time (topic 40).

## 9. Pitfalls

* **Sleeping while holding a spinlock**, or in interrupt context.
* **Using user pointers directly** instead of `copy_to_user`/`copy_from_user` (crashes, or security holes).
* **Not re-checking the condition after a wake-up**, or a missing wake-up (the reader sleeps forever).
* **Races between `remove`/unload and in-flight operations** (open files using a device that's going away): use reference
  counting, and the `devm_` helpers.
* **Ignoring partial transfers and `O_NONBLOCK`.**
* **Inventing ioctls** where a standard subsystem interface exists.

## 10. Check your understanding

1. What do `file_operations` connect, and what does a misc device register for you?
2. How does a blocking `read` sleep and get woken? Why must the condition be re-checked?
3. What must `poll` do so the device works with epoll?
4. How are ioctl command numbers built, and what does an unknown command return?
5. What triggers a driver's `probe`? What do `devm_` helpers do?
6. What does a device tree node describe, and why is it needed on SoCs?

## 11. Practical

`practical/` (`make test`):

| File | Shows |
|---|---|
| `ringbuf_lab.c` | a misc character device: a 4 KiB ring buffer with a mutex, two wait queues, blocking and non-blocking read/write, partial writes, `poll`, `ioctl` |
| `ringbuf_lab.h` | the ioctl numbers shared with user space (`_IOR`, `_IO`) |
| `test_ringbuf.c` | write/read; wrap-around; a partial write when full; `EAGAIN` both ways; `poll` readiness; a reader blocked for 200 ms until another process writes; `ENOTTY` |
| `test.sh` | build with kbuild; with root: load, run the user tests, unload (skips clearly without headers or root) |

```bash
make -C topics/30-device-drivers/practical test
cd topics/30-device-drivers/practical && make module && sudo insmod ringbuf_lab.ko
echo hi > /dev/ringbuf_lab; cat /dev/ringbuf_lab     # cat blocks after reading "hi": Ctrl-C (interruptible wait)
sudo rmmod ringbuf_lab
```

## References

* Jonathan Corbet, Alessandro Rubini & Greg Kroah-Hartman, *Linux Device Drivers*, 3rd ed. (free; ch. 3 "Char Drivers",
  ch. 6 "Advanced Char Driver Operations": blocking I/O, poll, ioctl; 2.6-era APIs, ported examples in
  github.com/martinezjavier/ldd3).
* John Madieu, *Linux Device Driver Development*, 2nd ed. (Packt, 2022).
* docs.kernel.org: "Linux Kernel Driver API" (misc devices, driver model), "Device Tree Usage", "Devres - Managed Device
  Resource", "VFIO".
* Bootlin, "Linux kernel and driver development training" (free slides and labs, updated 2025).
* The Linux Kernel Module Programming Guide, chapters on character devices and blocking processes.
* Rust for Linux (rust-for-linux.com) and its driver examples.
