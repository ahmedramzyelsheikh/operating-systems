# 21 · I/O devices, interrupts and DMA

> Part 5 is about persistence and I/O. Before file systems, we need the machinery underneath: how the CPU talks to
> devices (registers, port and memory-mapped I/O), how devices get the CPU's attention (**interrupts**, MSI-X) or
> don't (polling), how data moves without the CPU (**DMA**, protected by an **IOMMU**), how Linux splits interrupt work
> (top halves, softirqs, threaded IRQs, workqueues), and how devices appear to programs (device files, major/minor
> numbers, sysfs, udev, the driver model, PCIe enumeration). No practical here: the commands in each section are the
> lab, and topics 29–30 write real kernel code.

---

## 1. A canonical device

OSTEP's model: a device presents an **interface** (registers) and hides an **implementation** (its own CPU, memory,
firmware):

```mermaid
flowchart LR
  subgraph Dev["Device"]
    R["registers:<br/>STATUS | COMMAND | DATA"]
    I["internals: microcontroller, firmware, RAM, media"]
  end
  CPU -- "read STATUS / write COMMAND, DATA" --> R
  R --> I
  Dev -- interrupt line / MSI --> CPU
  Dev <-- DMA --> MEM[(main memory)]
```

The simplest protocol:

1. Wait until `STATUS` says "not busy" (polling).
2. Write the data to `DATA`.
3. Write the operation to `COMMAND`.
4. Wait until the device reports completion.

Each step has a better version: interrupts instead of polling, and DMA instead of the CPU copying data.

## 2. Talking to registers

* **Port I/O** (x86 only): a separate 64 KiB address space accessed with `in`/`out` (legacy devices: the PS/2 keyboard
  controller, the serial port at `0x3f8`). See `/proc/ioports`.
* **Memory-mapped I/O (MMIO):** device registers appear at physical addresses; the kernel maps them (`ioremap`) and uses
  ordinary loads and stores, through accessors (`readl`/`writel`) that add the right barriers and prevent caching. All
  modern devices (PCIe BARs) use MMIO. See `/proc/iomem`.

Device memory must be **uncached** (or write-combined), and accesses must not be reordered, so the kernel's MMIO
accessors include memory barriers (topic 13).

## 3. Polling vs interrupts

| | Polling | Interrupts |
|---|---|---|
| How | The CPU repeatedly reads the status register | The device signals the CPU when it needs attention |
| Good when | The device is very fast or always busy (no wasted waiting) | Waits are long or unpredictable |
| Cost | Burns CPU while waiting | Each interrupt costs a context switch into the handler (~µs), plus cache pollution |
| Risk | Wasted CPU | **Interrupt livelock** at very high event rates: the CPU only handles interrupts, never processes the data |

Modern systems **mix** them:

* **NAPI** (network): take one interrupt, disable the device's interrupts, then poll the receive ring until it's empty
  (topic 31). Mogul & Ramakrishnan's "Eliminating Receive Livelock" (1997) motivated this.
* **Interrupt coalescing:** the device raises one interrupt per N packets or per T microseconds.
* **NVMe polled I/O** and `io_uring` `IOPOLL` (topic 27): for the lowest latency on fast SSDs, spin on the completion
  queue instead of sleeping.

### How interrupts are delivered

Legacy line-based interrupts (IRQ lines through the I/O APIC) have given way to **MSI/MSI-X** on PCIe: the device
performs a special memory write that the interrupt controller turns into an interrupt **on a chosen CPU**, with many
vectors per device (one per queue). A 32-queue NVMe drive or NIC can interrupt 32 different CPUs, each handling its own
queue, with no shared state.

```bash
cat /proc/interrupts            # per-CPU counts for every IRQ: timer, NVMe queues, NIC queues, IPIs...
watch -n1 -d cat /proc/interrupts
cat /proc/irq/<n>/smp_affinity_list   # which CPUs handle IRQ n
lspci -vv | grep -i msi         # devices and their MSI/MSI-X capabilities
```

## 4. Splitting interrupt work in Linux

An interrupt handler runs with that interrupt (and often all interrupts on that CPU) disabled, interrupting whatever
was running, so it must be **short**. Linux splits the work:

| Part | Context | Can sleep? | Use |
|---|---|---|---|
| **Top half** (hard IRQ handler) | Interrupt context | No | Acknowledge the device, grab urgent data, schedule the rest |
| **Softirq** | Interrupt context (after hard IRQs, or in `ksoftirqd`) | No | Networking (`NET_RX`, `NET_TX`), block completion, timers, RCU; runs on the same CPU |
| **Tasklet** | Softirq-based | No | Older drivers (being phased out) |
| **Threaded IRQ** (`request_threaded_irq`) | A kernel thread per IRQ | Yes | Most of the handling, schedulable and prioritisable (the default under PREEMPT_RT, topic 38) |
| **Workqueue** | Kernel worker threads | Yes | Deferred work that may block (I/O, allocation) |

`/proc/softirqs` counts softirqs per CPU, and `top` shows `ksoftirqd/N` threads when softirq load is heavy.

## 5. DMA

Copying every byte through the CPU (**programmed I/O**) wastes it. With **direct memory access**, the driver gives the
device the physical (bus) addresses of buffers, and the device reads or writes memory itself, then interrupts when
done:

```mermaid
sequenceDiagram
  participant D as Driver (CPU)
  participant Dev as Device
  participant M as Memory
  D->>M: prepare buffer, write a descriptor (address, length)
  D->>Dev: ring the doorbell (MMIO write)
  Dev->>M: DMA the data (no CPU involved)
  Dev->>D: interrupt (MSI-X): "descriptor 17 done"
  D->>D: process completion
```

* **Descriptor rings** in memory (the producer/consumer rings of topic 13) let the device and driver exchange many
  requests without synchronizing on each one: NVMe submission/completion queues, NIC RX/TX rings, virtio virtqueues
  (topic 35).
* **Cache coherence:** on x86, DMA is coherent with CPU caches; on some Arm systems the driver must flush or invalidate
  caches around DMA. The kernel's **DMA API** (`dma_map_single`, `dma_alloc_coherent`) hides this.
* **Scatter-gather:** one transfer from or to many non-contiguous pages.

### The IOMMU

Without protection, a device can DMA anywhere in physical memory: a buggy driver, a malicious Thunderbolt device, or a
compromised NIC firmware can overwrite the kernel. An **IOMMU** (Intel VT-d, AMD-Vi, Arm SMMU) gives devices their own
page tables, so they can only reach the buffers mapped for them. It also enables safe **device assignment** to VMs
(VFIO, topic 35). `dmesg | grep -i -e DMAR -e IOMMU` shows whether it's active.

## 6. Devices as files

```bash
ls -l /dev/nvme0n1 /dev/null /dev/tty
# brw-rw---- 1 root disk 259, 0 ... /dev/nvme0n1    b = block device, major 259, minor 0
# crw-rw-rw- 1 root root   1, 3 ... /dev/null       c = character device, major 1, minor 3
```

* **Character devices:** byte streams, no fixed block size (terminals, `/dev/null`, `/dev/random`, GPUs, most custom
  drivers). **Block devices:** random access in blocks, through the block layer and page cache (disks; topic 22).
* The **major** number selects the driver, the **minor** the instance. `cat /proc/devices` lists majors.
* Generic operations map to the driver's `file_operations` (`open`, `read`, `write`, `ioctl`, `mmap`, `poll`); `ioctl`
  carries device-specific commands (topic 30).

## 7. The driver model, sysfs and udev

The kernel represents **buses** (PCI, USB, platform, I²C), **devices** and **drivers**. When a bus discovers a device
(PCIe enumeration at boot, USB hotplug), the core matches it against drivers' ID tables, and calls the driver's `probe`.

```mermaid
flowchart LR
  BUS[PCI bus scan] --> DEV["device 0000:03:00.0<br/>vendor 0x144d, device 0xa808"]
  DEV -- match ID table --> DRV[nvme driver: probe]
  DEV --> SYS["/sys/bus/pci/devices/0000:03:00.0"]
  DRV --> UEV[uevent] --> UDEV[udevd: create /dev/nvme0n1,<br/>load firmware, run rules]
```

* **sysfs** (`/sys`) mirrors this tree: `/sys/bus/pci/devices/`, `/sys/class/net/eth0`, `/sys/block/nvme0n1`.
* **udev** (systemd-udevd) receives **uevents**, creates device nodes in `/dev`, sets permissions, creates stable
  names (`/dev/disk/by-uuid/...`, predictable network names like `enp3s0`), and loads modules.
* **Device tree** (Arm and RISC-V embedded systems) or **ACPI** (PCs and servers) describe devices that can't be
  enumerated, like on-chip peripherals (topic 30).

```bash
lspci -tv          # the PCIe tree
lsusb -t           # the USB tree
lsblk              # block devices
udevadm info -a -n /dev/nvme0n1    # the sysfs attributes udev rules can match
udevadm monitor    # watch uevents as you plug devices in
```

## 8. Pitfalls

* **Doing heavy work in a hard interrupt handler**, which delays every other interrupt on that CPU.
* **All interrupts on CPU 0:** check `/proc/interrupts`, and use `irqbalance` or explicit affinity for high-rate devices.
* **Forgetting memory barriers or `readl`/`writel` with MMIO**, so writes to a device arrive out of order.
* **DMA into a stack buffer or `vmalloc` memory** (not physically contiguous or not DMA-able): use the DMA API.
* **Running without an IOMMU** on machines with untrusted external ports.

## 9. Check your understanding

1. Describe the canonical device protocol, and the two improvements on it.
2. When is polling better than interrupts? What is interrupt livelock, and how does NAPI avoid it?
3. What do MSI-X interrupts allow that legacy IRQ lines didn't?
4. Why does Linux split interrupt handling into a top half and deferred work? Name three deferral mechanisms.
5. How does DMA work with descriptor rings? What does an IOMMU add?
6. What are major and minor numbers? What does udev do when a device appears?

## References

* OSTEP ch. 36 "I/O Devices".
* Jonathan Corbet, Alessandro Rubini & Greg Kroah-Hartman, *Linux Device Drivers*, 3rd ed. (free; 2.6-era APIs, ch. 9
  "Communicating with Hardware", ch. 10 "Interrupt Handling", ch. 15 "Memory Mapping and DMA").
* docs.kernel.org: "Dynamic DMA mapping using the generic device" (DMA API), "Linux generic IRQ handling",
  "The Linux driver model", "NAPI".
* Jeffrey Mogul & K. K. Ramakrishnan, "Eliminating Receive Livelock in an Interrupt-Driven Kernel" (*TOCS*, 1997).
* Bootlin, "Linux kernel and driver development training" slides (free).
* The PCI Express and NVMe specifications (pcisig.com, nvmexpress.org) for the real register and queue formats.
