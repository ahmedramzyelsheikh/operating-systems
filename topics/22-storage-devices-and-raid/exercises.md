# 22 · Exercises — Storage devices, RAID and the block layer

---

## 🟢 Basic

### B1. Access time

A 10,000 RPM disk has a 5 ms average seek and a 150 MB/s transfer rate. Compute the time for a random 4 KiB read and the
resulting throughput.

<details>
<summary>Solution</summary>

Rotation: 60,000 / 10,000 = 6 ms per revolution, so 3 ms on average. Transfer: 4,096 / 150,000,000 s ≈ 0.027 ms. Total ≈
5 + 3 + 0.027 = **8.03 ms**. Throughput ≈ 4,096 bytes / 8.03 ms ≈ **0.51 MB/s**, against 150 MB/s sequential.
</details>

### B2. RAID capacity

Six 10 TB disks. Usable capacity and fault tolerance for RAID 0, RAID 10, RAID 5 and RAID 6?

<details>
<summary>Solution</summary>

| Level | Usable | Survives |
|---|---|---|
| RAID 0 | 60 TB | no failures |
| RAID 10 | 30 TB | 1 disk per mirror pair (up to 3 if lucky; 2 in the same pair = data loss) |
| RAID 5 | 50 TB | 1 disk |
| RAID 6 | 40 TB | any 2 disks |
</details>

### B3. Scheduler choice

Which I/O scheduler would you choose for (a) an NVMe database server; (b) a laptop with a hard disk; (c) a desktop where
a background backup shouldn't make the UI stutter?

<details>
<summary>Solution</summary>

(a) **none**: the NVMe drive handles parallelism and ordering, and the scheduler only adds latency. (b) **mq-deadline**:
merging and sorting help a seeking disk, and deadlines prevent starvation. (c) **bfq**: fair, proportional sharing
between processes, so an interactive process keeps getting I/O time while the backup runs (also use `ionice -c3` for the
backup).
</details>

---

## 🟡 Medium

### M1. RAID 5 write throughput

Four disks, each capable of 200 random IOPS. Estimate the random write IOPS of RAID 0, RAID 10 and RAID 5, and the
sequential (full-stripe) write throughput of RAID 5 relative to one disk.

<details>
<summary>Solution</summary>

- **RAID 0:** 4 × 200 = **800 IOPS** (each write hits one disk).
- **RAID 10:** each write goes to 2 disks: 800 / 2 = **400 IOPS**.
- **RAID 5:** each small write costs 4 I/Os: 800 / 4 = **200 IOPS**, the speed of a single disk.
- **RAID 5 full-stripe sequential writes:** 3 data blocks per 4 written, so ≈ **3× one disk's** sequential throughput.

That's why RAID 5 suits read-heavy or sequential workloads, and RAID 10 random-write-heavy ones like databases.
</details>

### M2. Write amplification

An SSD's host writes 100 GB a day; SMART data shows the NAND received 300 GB. What is the write amplification factor,
what causes it, and how can you reduce it?

<details>
<summary>Solution</summary>

**WAF = 300 / 100 = 3**: for every byte the host writes, the drive writes three to flash.

**Causes:** garbage collection copying valid pages out of blocks before erasing them; small random writes scattering
updates over many blocks; a nearly full drive with little free space; no TRIM, so deleted data is still copied.

**Reduce it:** enable TRIM (`fstrim.timer`, or the `discard` mount option), keep free space or over-provision, write
larger and more sequential blocks (log-structured file systems, LSM-tree databases batching writes), and align writes
to the flash page size.
</details>

### M3. The rebuild risk

A RAID 5 array of eight 20 TB disks loses one disk. Each disk reads at 200 MB/s, and the unrecoverable read error rate is
1 per 10¹⁵ bits. Estimate the rebuild time and the probability of hitting an unreadable sector during the rebuild.

<details>
<summary>Solution</summary>

**Rebuild time:** the replacement must be written in full (20 TB at 200 MB/s): 20 × 10¹² / 2 × 10⁸ = 100,000 s ≈ **28 hours**,
best case, while the array also serves its normal load (often days in practice).

**URE risk:** the rebuild reads the 7 surviving disks in full: 7 × 20 TB = 140 TB = 1.12 × 10¹⁵ bits. Expected errors =
1.12 × 10¹⁵ / 10¹⁵ ≈ 1.1, so P(at least one) ≈ 1 − e^(−1.12) ≈ **67%**. With RAID 5, an unreadable sector on a surviving
disk during the rebuild means that stripe can't be reconstructed.

Hence RAID 6 (or erasure coding with more parity) for large disks, plus regular scrubbing to find latent errors early.
</details>

---

## 🔴 Advanced

### A1. Add RAID 6

Extend `raid.c` with RAID 6 (two parities, P and Q). P is the XOR; Q uses Galois-field arithmetic (Reed–Solomon). Explain
why XOR alone can't recover from two failures, and outline recovery when two data disks fail.

<details>
<summary>Solution</summary>

**Why not XOR twice:** with P = D₀ ⊕ D₁ ⊕ ... ⊕ Dₙ, losing two data blocks Dᵢ and Dⱼ leaves one equation (P ⊕ the
others = Dᵢ ⊕ Dⱼ) with two unknowns. A second, **independent** equation is needed.

**Q:** Q = g⁰·D₀ ⊕ g¹·D₁ ⊕ ... ⊕ gⁿ·Dₙ, with multiplication in GF(2⁸) (a generator g, using log/antilog tables or
`PSHUFB`-based SIMD, as Linux's `raid6` library does).

**Recovering two data disks i and j:** compute Pxy = P ⊕ (the XOR of the surviving data) = Dᵢ ⊕ Dⱼ, and
Qxy = Q ⊕ (the weighted sum of the survivors) = gⁱDᵢ ⊕ gʲDⱼ. Solve the 2×2 linear system in GF(2⁸):
Dᵢ = (Qxy ⊕ gʲ·Pxy) / (gⁱ ⊕ gʲ), then Dⱼ = Pxy ⊕ Dᵢ. Losing P and one data disk: recover the data disk from Q, then
recompute P. H. Peter Anvin's "The mathematics of RAID-6" (kernel.org) derives it step by step.
</details>

### A2. Why the OS stopped scheduling

For decades the OS reordered disk requests (elevators, anticipatory scheduling, CFQ). Why does Linux now default to
`none` for NVMe, and where did the scheduling go?

<details>
<summary>Solution</summary>

- **No seek costs:** flash has no arm. Reordering to minimise seeks gains nothing, and the cost of the scheduler itself
  (locks, sorting) becomes significant at a million IOPS.
- **Parallelism inside the device:** NVMe drives have many flash channels, and want many requests outstanding at once,
  across many queues. Holding requests back to reorder them reduces throughput.
- **Per-CPU queues** (blk-mq with NVMe's queue pairs) avoid shared locks; a central scheduler would reintroduce them.

**Where scheduling went:**

- **Into the device** (its FTL schedules flash operations, GC and wear levelling).
- **Into cgroups** for fairness and isolation between workloads (`io.max` limits, `io.cost`/`io.latency` controllers:
  Facebook's iocost models device cost to share it proportionally).
- **Into applications** (databases batching writes, io_uring submitting many requests at once).

Schedulers like mq-deadline and bfq remain for disks, slow SSDs, and desktop interactivity.
</details>
