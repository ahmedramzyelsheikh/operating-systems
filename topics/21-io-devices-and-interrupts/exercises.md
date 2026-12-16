# 21 · Exercises — I/O devices, interrupts and DMA

---

## 🟢 Basic

### B1. Explore your machine

Using only commands from this topic, find: (a) which CPUs handle your NVMe drive's or main disk's interrupts; (b) the
major and minor numbers of `/dev/null`; (c) which driver is bound to your network card; (d) whether an IOMMU is enabled.

<details>
<summary>Solution</summary>

(a) `grep -i nvme /proc/interrupts` (one line per queue, counts per CPU), then `cat /proc/irq/<n>/smp_affinity_list`.
(b) `ls -l /dev/null` → `1, 3`. (c) `ethtool -i eth0` (driver line), or `readlink /sys/class/net/eth0/device/driver`, or
`lspci -k`. (d) `dmesg | grep -i -e DMAR -e IOMMU`, or check that `/sys/class/iommu/` isn't empty.
</details>

### B2. Polling or interrupts?

Which fits each device better? (a) A keyboard; (b) a 200 Gb/s NIC under full load; (c) an NVMe SSD for a latency-critical
database doing 1 million IOPS; (d) a temperature sensor read once per minute.

<details>
<summary>Solution</summary>

(a) **Interrupts**: rare, unpredictable events. (b) **Polling**, after an initial interrupt (NAPI), or busy-polling
threads (DPDK): interrupts per packet would cause livelock. (c) **Polling** (io_uring `IOPOLL` or SPDK) can cut latency
by avoiding interrupt and wake-up overhead, at the cost of a dedicated CPU; interrupts with coalescing are the
efficient default. (d) **Neither**: just read it when needed (a timer in the driver or application).
</details>

### B3. Character or block?

Classify: `/dev/sda`, `/dev/ttyS0`, `/dev/urandom`, `/dev/nvme0n1p2`, `/dev/kvm`, `/dev/loop0`, `/dev/dri/card0`.

<details>
<summary>Solution</summary>

Block: `/dev/sda`, `/dev/nvme0n1p2` (a partition), `/dev/loop0` (a file presented as a disk). Character: `/dev/ttyS0`
(serial), `/dev/urandom`, `/dev/kvm` (the KVM API, topic 35), `/dev/dri/card0` (a GPU). Check with `ls -l`: the first
letter is `b` or `c`.
</details>

---

## 🟡 Medium

### M1. Where does the time go?

A server at 2 million packets per second shows one CPU at 100% `si` (softirq) in `top`, while 15 others are idle.
Explain and fix.

<details>
<summary>Solution</summary>

All the NIC's interrupts, and so all receive softirq processing (`NET_RX`), land on one CPU: probably a single receive
queue, or all MSI-X vectors pinned to CPU 0. That CPU is saturated (and `ksoftirqd` on it may be running constantly),
so packets are dropped while other CPUs idle.

**Fixes:**

- Enable multiple queues (`ethtool -L eth0 combined 16`) with **RSS** (receive-side scaling: the NIC hashes flows to
  queues).
- Spread the queues' IRQs across CPUs (`irqbalance`, or set `smp_affinity`).
- If the NIC has one queue, use **RPS/RFS** (software steering of packets to other CPUs).
- Check with `/proc/interrupts`, `/proc/softirqs` and `mpstat -P ALL 1`.
</details>

### M2. Why threaded IRQs?

PREEMPT_RT makes almost all interrupt handlers threaded by default. Why does that help real-time latency, and what
does it cost?

<details>
<summary>Solution</summary>

**Helps:** a hard interrupt handler preempts everything, including the highest-priority real-time task, for as long as
it runs. As a **thread**, the handler becomes a schedulable task with a priority: a critical real-time task can be given
a higher priority than, say, the network or USB interrupt threads, so a burst of network interrupts no longer delays it.
Only a tiny top half (acknowledge the device and wake the thread) runs in hard interrupt context.

**Costs:** an extra context switch and scheduling latency per interrupt (higher overhead, lower peak throughput), and the
need to tune thread priorities (`chrt` on `irq/NN-...` threads). That's why mainline only threads IRQs when requested
(`threadirqs` boot option, or the driver asking), and PREEMPT_RT does it by default (topic 38).
</details>

### M3. Malicious DMA

A laptop without an IOMMU (or with it disabled) has a Thunderbolt port. Describe the attack an evil peripheral can mount,
and the defences.

<details>
<summary>Solution</summary>

**Attack (DMA attack, e.g. Thunderclap or PCILeech):** Thunderbolt exposes PCIe, so the peripheral is a bus master that
can DMA to **any** physical address. It can read memory (disk encryption keys, passwords) and write it (patch kernel code
or credentials to get root), in seconds, even on a locked screen.

**Defences:**

- An **IOMMU** in strict mode, so each device can only access buffers explicitly mapped for it, and Thunderbolt devices
  get no access until they're authorised.
- **Kernel DMA protection** (Windows) and Linux's Thunderbolt security levels (`user`, `secure`) requiring approval of
  new devices (`boltctl`).
- Pre-boot DMA protection in firmware, before the OS enables the IOMMU.
- Disabling external PCIe tunnelling where not needed.
</details>

---

## 🔴 Advanced

### A1. Design a driver's I/O path

You're writing a driver for a high-speed capture card that produces 1 GB/s in 64 KiB chunks. Design the data path: buffer
allocation, DMA, interrupts vs polling, how user space gets the data, and how to avoid copies.

<details>
<summary>Solution</summary>

- **Buffers:** a ring of N (e.g. 64) DMA buffers of 64 KiB, allocated once with `dma_alloc_coherent` (or streaming
  mappings with scatter-gather), with their bus addresses written into a descriptor ring the card reads.
- **Completion signalling:** MSI-X interrupts with **coalescing** (an interrupt every few buffers), or a NAPI-like scheme:
  one interrupt, then poll the ring while data keeps arriving.
- **User-space access without copies:** implement `mmap` in the driver to map the DMA buffers into the application's
  address space (read-only). Expose the ring's head and tail indices in a shared control page, so the application can
  consume chunks without a system call per chunk. Use `poll`/`read` on the device, or an eventfd, to sleep when the ring
  is empty.
- **Flow control:** if the application falls behind, the card must not overwrite unconsumed buffers: the driver only
  gives buffers back to the card when the application has advanced its tail, and counts overruns.
- **Alternatives:** expose the device via **VFIO** and drive it entirely from user space, or use io_uring with a custom
  command interface (`uring_cmd`).
</details>

### A2. Interrupt cost

Measure (or estimate) the cost of an interrupt on Linux. If one interrupt costs 2 µs of CPU in total (entry, handler,
softirq, exit, cache effects), how many interrupts per second does it take to consume a whole core? Relate this to a
10 Gb/s NIC receiving 64-byte packets.

<details>
<summary>Solution</summary>

At 2 µs each, **500,000 interrupts per second** consume one core completely (500,000 × 2 µs = 1 s).

A 10 Gb/s link carrying minimum-size Ethernet frames (64 bytes plus 20 bytes of preamble and inter-frame gap = 84 bytes on
the wire) delivers about 10¹⁰ / (84 × 8) ≈ **14.9 million packets per second**. One interrupt per packet would need ~30
cores just for interrupt overhead, so it's impossible: this is exactly why NICs coalesce interrupts, Linux uses NAPI
polling, packets are processed in batches, and very high packet rates use XDP or kernel bypass (topic 31).

**Measuring:** count interrupts with `/proc/interrupts` deltas, CPU spent in `hi`/`si` with `mpstat`, and use `perf stat`
or tracepoints (`irq:irq_handler_entry/exit`) for per-handler latency.
</details>
