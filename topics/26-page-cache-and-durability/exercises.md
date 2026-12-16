# 26 · Exercises — The page cache and durability

---

## 🟢 Basic

### B1. Is it on disk?

After each sequence, is the data guaranteed to survive a power failure? (a) `write` then `close`; (b) `write` then
`fsync`; (c) `write` to a new file, `fsync(file)`, power fails; (d) `O_DIRECT` `write`, power fails; (e) `write` with
`O_DSYNC`.

<details>
<summary>Solution</summary>

(a) **No**: the data may still be dirty in the page cache. (b) **Yes** (if `fsync` returned 0, and the device honours
flushes). (c) **The data is**, but the file's **name** may not be: the directory entry needs `fsync` on the directory.
(d) **Not guaranteed**: it bypassed the page cache, but may sit in the device's volatile write cache. (e) **Yes**, for the
data (and the metadata needed to read it).
</details>

### B2. Why did cp stall?

Copying a 20 GB file to a USB stick runs at 500 MB/s for a few seconds, then drops to 20 MB/s and the system feels
sluggish. Explain.

<details>
<summary>Solution</summary>

At first, `cp`'s writes only fill the **page cache** (memory speed). Once dirty memory exceeds `vm.dirty_ratio`, the
kernel **throttles** the writer in `balance_dirty_pages`, so `cp` can only go as fast as the USB stick drains (20 MB/s).
Meanwhile, gigabytes of dirty pages compete for memory and the flusher threads, which slows other processes. Lowering
`vm.dirty_bytes` for slow devices, or `cp` with `oflag=direct`/`--sparse` tools, smooths it.
</details>

### B3. Read fincore

`fincore` shows a 10 GB database file 95% cached, and the machine has 16 GB of RAM. Should you worry about memory?

<details>
<summary>Solution</summary>

Not by itself. Those are **page cache** pages, reclaimable when applications need memory (if they're clean). It means
the working set fits, and reads are fast. Watch `MemAvailable`, PSI, and whether the database's own buffer pool also
caches the same data (double caching): that's when O_DIRECT, or a smaller buffer pool, may make sense.
</details>

---

## 🟡 Medium

### M1. Group commit

A database must make every committed transaction durable. Committing one transaction costs one `fsync` (2 ms on this
SSD). How many commits per second can it do, and how does **group commit** raise this?

<details>
<summary>Solution</summary>

One fsync per commit: at most **500 commits per second** (1 / 2 ms), no matter how many cores.

**Group commit:** transactions that commit around the same time append their log records to the write-ahead log buffer,
and **one** `fsync` makes all of them durable together. If 50 transactions arrive during one 2 ms fsync, the next fsync
covers all 50: 25,000 commits per second, with each commit still waiting for its log record to be durable. PostgreSQL
(`commit_delay`), MySQL (binlog group commit) and file system journals (ext4's commit interval) all do this.
</details>

### M2. fsyncgate

A program writes data, calls `fsync`, gets `EIO`, sleeps one second, retries `fsync`, and gets 0. Is the data safe? What
should the program do?

<details>
<summary>Solution</summary>

**No.** On Linux, when writeback fails, the kernel reports the error and may mark the affected pages clean (or drop them)
so it doesn't retry forever. The second `fsync` has nothing dirty to write, and succeeds, but the data never reached the
disk.

**The program should** treat the first `EIO` as data loss: keep its own copy of anything not known to be durable, and
recover (PostgreSQL now PANICs and replays its WAL from the last checkpoint). Also log and alert: an `EIO` from fsync
usually means a failing device or a full thin-provisioned volume.
</details>

### M3. Choose the I/O mode

Choose between buffered I/O, `mmap`, and `O_DIRECT` for: (a) a log shipper reading a 50 GB file once, sequentially; (b) a
key-value store with its own LRU cache of pages; (c) a search engine reading an index of a few GB at random; (d) a text
editor saving files.

<details>
<summary>Solution</summary>

(a) **Buffered** reads with large buffers and `POSIX_FADV_SEQUENTIAL` (plus `DONTNEED` behind it, so it doesn't flush the
cache), or O_DIRECT. (b) **O_DIRECT** (with fdatasync or `O_DSYNC` for writes): avoids caching data twice, and gives the
store control over eviction. (c) **mmap** (or buffered pread): read-mostly random access, and the page cache keeps the hot
parts of the index. (d) **Buffered** writes with the **write-temp + fsync + rename + fsync-directory** pattern.
</details>

---

## 🔴 Advanced

### A1. Make it crash-safe

A program maintains a counter in a file `count.txt` (read, increment, write back) many times a second, and must not lose
or corrupt the value on a crash. Design the file update protocol, and compare its cost with an append-only log.

<details>
<summary>Solution</summary>

**Replace-based:** each update writes `count.tmp`, `fsync`s it, renames it over `count.txt`, and `fsync`s the directory.
Readers always see a complete value, and after each update returns, it's durable. Cost: 2 fsyncs per update, so a few
hundred updates per second on an SSD.

**Append-only log:** append records `<seq, value, crc>` to `count.log` with `O_APPEND`, and `fdatasync` (or batch several
updates per fdatasync). Recovery reads the log and takes the last record with a valid CRC (a torn last record fails its
CRC and is ignored). Periodically, compact: write a snapshot with the replace protocol, then start a new log. Cost: one
fdatasync per batch, with sequential appends, which is much faster. This is how databases and file system journals work.

**Choose** the log for frequent updates, and the replace protocol for rarely changing files.
</details>

### A2. Measure the write path

Design a small benchmark (using `fio` or your own code) that separates: page-cache write speed, device write speed, and
`fsync` latency. What parameters would you vary, and what results do you expect on an NVMe SSD?

<details>
<summary>Solution</summary>

1. **Page-cache speed:** buffered writes of 1 GB without fsync, smaller than `dirty_background` limits. Expect several
   GB/s (memory copy speed).
2. **Device write speed:** `O_DIRECT` sequential writes with large blocks (1 MiB, queue depth 32 with io_uring or libaio),
   or buffered writes followed by `fsync`, timing the whole thing. Expect the SSD's sequential write rate (1–7 GB/s),
   possibly dropping after its SLC cache fills.
3. **fsync latency:** loop writing 4 KiB + `fdatasync`, and record the latency distribution (p50, p99). Expect tens of
   microseconds on enterprise SSDs with power-loss protection (they can acknowledge flushes from protected cache), and
   up to milliseconds on consumer drives.

**Vary:** block size, queue depth, buffered vs direct, `fsync` vs `fdatasync`, file system (ext4 vs XFS vs btrfs), and a
pre-allocated vs growing file (growing files need metadata updates on each fsync). Drop caches between runs, and repeat
to get stable numbers. `fio` example: `fio --name=sync --rw=write --bs=4k --size=256m --fdatasync=1 --direct=0`.
</details>
