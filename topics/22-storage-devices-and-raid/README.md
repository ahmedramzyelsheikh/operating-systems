# 22 · Storage devices, RAID and the block layer

> Persistent storage is slow, fails, and behaves very differently depending on the technology. This topic covers how
> hard disks work (seek, rotation, transfer) and why random I/O is so expensive on them; how SSDs work (flash pages and
> erase blocks, the flash translation layer, garbage collection, wear levelling, TRIM) and why NVMe changed the
> software stack; **RAID** levels and their trade-offs (capacity, performance, reliability, the small-write problem);
> disk scheduling; and Linux's **block layer** (blk-mq, I/O schedulers, request merging, device mapper).
> Practical: a RAID 0/1/5 simulator that counts physical I/Os and survives (or doesn't) disk failures, a hard-disk
> timing model reproducing OSTEP's numbers, and the classic disk-arm scheduling algorithms.

---

## 1. Hard disks

A hard disk stores data on spinning platters, read by a head on an arm that moves across tracks:

| Component of an access | Typical (7,200 RPM desktop) | Typical (15,000 RPM server) |
|---|---|---|
| **Seek** (move the arm) | ~9 ms average | ~4 ms |
| **Rotational delay** (wait for the sector) | half a rotation: 4.2 ms | 2 ms |
| **Transfer** | ~100–250 MB/s sequential | ~125–200 MB/s |

For a random 4 KiB read, seek + rotation dominate completely: OSTEP's worked example (reproduced by the practical)
gives **0.66 MB/s** for a 15K-RPM Cheetah and **0.31 MB/s** for a 7,200-RPM Barracuda, versus 125 and 105 MB/s
sequential. That's a 200–300× difference between random and sequential I/O, which shaped decades of OS design: file
systems that keep related data together (topic 24), log-structured designs (topic 25), I/O scheduling, and readahead.

## 2. Disk scheduling

When many requests are waiting, the order matters. The classic algorithms on the textbook queue (head at 53, requests
98 183 37 122 14 124 65 67, cylinders 0–199), as computed by the practical:

| Algorithm | Rule | Head movement |
|---|---|---|
| **FCFS** | Arrival order | 640 cylinders |
| **SSTF** | Shortest seek first | 236 (but distant requests can starve) |
| **SCAN** (elevator) | Sweep in one direction to the end, then reverse | 236 |
| **C-SCAN** | Sweep up, jump back to 0, sweep up again | 382 (counting the return), more uniform waiting times |

The drive itself also reorders (Native Command Queuing). Real schedulers consider rotation too (**SPTF**, shortest
positioning time first), and fairness and deadlines.

## 3. SSDs

Flash has no moving parts, but strange rules:

* Reads and writes work on **pages** (4–16 KiB), but erasure works on **erase blocks** (hundreds of pages), and a page
  must be erased before it's rewritten.
* Each block survives a limited number of program/erase cycles (thousands for TLC/QLC).
* So the SSD's **flash translation layer (FTL)** never overwrites in place: it writes new data to a fresh page,
  remaps the logical block address, and marks the old page invalid. That's a log-structured design inside the drive.
* **Garbage collection** later copies valid pages out of mostly-invalid blocks and erases them, causing **write
  amplification** (the drive writes more than the host asked) and latency spikes.
* **Wear levelling** spreads erases evenly. **TRIM/discard** tells the drive which blocks the file system freed, so GC
  doesn't copy dead data (`fstrim`, the `discard` mount option).
* **Over-provisioning** (spare capacity) keeps GC efficient.

Random reads on an SSD are ~100 µs or less, so random vs sequential matters far less than on disks, but writes still
benefit from being large and aligned.

## 4. NVMe

SATA's interface (AHCI) has one command queue of 32 entries, designed for disks. **NVMe** talks PCIe directly, with up
to 64K queues of 64K commands each, typically one submission/completion queue pair **per CPU** (no locking), MSI-X per
queue (topic 21), and latencies of 10–100 µs. Millions of IOPS made the OS the bottleneck: Linux's block layer was
rebuilt as **blk-mq** (multi-queue), and new interfaces like io_uring (topic 27) and SPDK (user-space drivers) appeared.

## 5. RAID

**RAID** (Patterson, Gibson & Katz, 1988) combines disks for capacity, performance and/or reliability:

```mermaid
flowchart LR
  subgraph R0["RAID 0 (striping)"]
    a0[A1 A3] --- b0[A2 A4]
  end
  subgraph R1["RAID 1 (mirroring)"]
    a1[A1 A2] --- b1[A1 A2]
  end
  subgraph R5["RAID 5 (striping + rotating parity)"]
    a5["A1 B1 Pc"] --- b5["A2 Pb C1"] --- c5["Pa B2 C2"]
  end
```

| Level | Capacity (N disks) | Survives | Random read | Small random write | Notes |
|---|---|---|---|---|---|
| **0** | N | Nothing | N× | N× | Pure performance |
| **1** (mirror) | N/2 (2-way) | 1 per mirror pair | N× | N/2× | Simple, fast rebuild |
| **10** (stripe of mirrors) | N/2 | 1 per pair | N× | N/2× | Common for databases |
| **5** | N−1 | 1 disk | N× | **N/4×** | Parity rotates across disks |
| **6** | N−2 | 2 disks | N× | N/6× | Needed for big arrays (long rebuilds) |

**The RAID 5 small-write problem:** updating one block requires **4 I/Os**: read old data, read old parity, write new
data, write new parity (new parity = old parity ⊕ old data ⊕ new data). The practical counts exactly 2 reads and 2
writes. A **full-stripe write** computes parity from the new data alone: no reads (4 writes for 4 disks).

**Degraded mode and rebuild:** with one disk failed, every read of its blocks must read all the other blocks of the
stripe and XOR them (the practical needs 450 physical reads for 300 logical blocks). A rebuild reads every surviving
disk in full. During the hours or days that takes on large disks, a second failure (or an unreadable sector) loses
data, which is why RAID 6 or erasure codes are preferred for big arrays.

**RAID isn't a backup:** it protects against disk failure, not against deletion, corruption, ransomware or controller
bugs. Linux implements software RAID with `md` (`mdadm`), and file systems like ZFS and btrfs build RAID in (topic 25).

## 6. The Linux block layer

```mermaid
flowchart TB
  FS[file system / page cache] --> BIO["bio: an I/O request (sector, pages)"]
  BIO --> BLKMQ["blk-mq: per-CPU software queues<br/>merging, plugging"]
  BLKMQ --> SCHED{I/O scheduler<br/>none | mq-deadline | bfq | kyber}
  SCHED --> HW["hardware dispatch queues<br/>(one per NVMe queue)"]
  HW --> DRV[driver: nvme, scsi, virtio-blk] --> DEV[(device)]
```

* A **bio** describes one I/O (a starting sector and a list of pages). Requests are **merged** when contiguous, and
  **plugging** briefly batches a burst of I/Os before dispatch.
* **I/O schedulers** (per device, `/sys/block/<dev>/queue/scheduler`): `none` (the default for fast NVMe, because the
  device handles parallelism), `mq-deadline` (deadline-based, good for SATA and disks), `bfq` (fair share per process:
  desktops, interactive use), `kyber` (latency targets).
* **Device mapper** stacks virtual block devices: LVM, dm-crypt (LUKS), dm-raid, dm-cache, thin provisioning, snapshots.
* Useful knobs and views: `/sys/block/<dev>/queue/` (scheduler, `nr_requests`, `read_ahead_kb`, `rotational`),
  `iostat -x` (`r/s`, `w/s`, `await`, `%util`, `aqu-sz`), `blktrace`/`btrace`, `biolatency` (BPF).

## 7. Pitfalls

* **Random small writes on hard disks**, or on RAID 5 (4× write amplification).
* **Running RAID 5 on many large disks**: rebuilds take long enough for a second failure. Use RAID 6, 10, or erasure
  coding.
* **Treating RAID as a backup.**
* **A full SSD with no TRIM**: garbage collection thrashes, and write latency spikes.
* **Using a disk-era I/O scheduler on fast NVMe**, adding latency for nothing.
* **Trusting `%util` on NVMe**: a device with many parallel queues can be at "100%" yet far from saturated.

## 8. Check your understanding

1. Compute the access time of a random 4 KiB read on a 10,000 RPM disk with a 5 ms average seek and 150 MB/s transfer.
2. Why is random I/O hundreds of times slower than sequential on a hard disk?
3. What does an SSD's FTL do? What is write amplification?
4. Compare RAID 0, 1, 5 and 6 on capacity and fault tolerance.
5. Why does a RAID 5 small write take four I/Os, and how does a full-stripe write avoid it?
6. Which Linux I/O scheduler suits an NVMe drive, and why?

## 9. Practical

`practical/` (`make test`):

| File | Shows |
|---|---|
| `raid.c`, `raid.h` | RAID 0/1/5 over simulated disks: layout, left-symmetric rotating parity, small writes, full-stripe writes, degraded reads, rebuild, and physical I/O counts |
| `disk.h` | hard-disk access time (seek + half a rotation + transfer); FCFS, SSTF, SCAN and C-SCAN head movement |
| `test_storage.c` | capacities 400/100/300; RAID 0 loses data with one failure, RAID 1 and 5 don't; small write = 2R+2W, full stripe = 0R+4W; degraded reads; rebuild; a double failure loses RAID 5 data; OSTEP's 0.66 and 0.31 MB/s; textbook head movements 640/236/236/382 |

```bash
make -C topics/22-storage-devices-and-raid/practical test
```

## References

* OSTEP ch. 37 "Hard Disk Drives", ch. 38 "Redundant Arrays of Inexpensive Disks (RAIDs)", ch. 44 "Flash-based SSDs".
* David Patterson, Garth Gibson & Randy Katz, "A Case for Redundant Arrays of Inexpensive Disks (RAID)" (SIGMOD 1988).
* Nitin Agrawal et al., "Design Tradeoffs for SSD Performance" (USENIX ATC 2008).
* Bianca Schroeder & Garth Gibson, "Disk failures in the real world" (FAST 2007).
* docs.kernel.org: "Multi-Queue Block IO Queueing Mechanism (blk-mq)", "BFQ", "Device Mapper".
* Emmanuel Goossaert, "Coding for SSDs" (2014; SATA-era, still a good explanation of FTLs).
