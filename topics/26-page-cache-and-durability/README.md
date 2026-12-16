# 26 · The page cache and durability

> Almost all file I/O on Linux goes through the **page cache**: file contents cached in RAM, shared by every process,
> and also backing memory-mapped files. Reads are served from memory, writes are **buffered** and written back later,
> which makes I/O fast, and makes durability something you must ask for explicitly. This topic covers how the page
> cache works (lookups, readahead, writeback, dirty limits), the durability contract (`fsync`, `fdatasync`,
> `sync_file_range`, `O_SYNC`, `O_DSYNC`), what can still be lost, **direct I/O** and its alignment rules, cache control
> with `posix_fadvise`, and the patterns applications use to be crash-safe.
> Practical: `fincore` (page-cache residency of any file), and tests showing freshly written data in the cache, dropped
> after `fsync` + `POSIX_FADV_DONTNEED`, O_DIRECT's alignment rules, and atomic replace via rename surviving a concurrent
> reader that sees thousands of torn versions with in-place rewrites.

---

## 1. The page cache

```mermaid
flowchart TB
  R["read() / write()"] --> PC
  M["mmap() access"] --> PC
  PC[["page cache<br/>(per-file address_space, folios)"]]
  PC -- "miss: read + readahead" --> D[(storage)]
  PC -- "writeback of dirty pages<br/>(flusher threads, fsync)" --> D
  ODIRECT["O_DIRECT read/write"] -. bypasses .-> D
```

* Each file's cached pages hang off its inode (an `address_space`, an XArray indexed by file offset). Modern kernels
  manage them as **folios** (one or more contiguous pages).
* **read:** look up the page; on a miss, read it from the device (plus **readahead**: the kernel detects sequential
  access and fetches ahead asynchronously), then copy to the user buffer.
* **write:** copy into the cached page, mark it **dirty**, and return immediately. The data reaches the device later.
* **mmap** maps the same cached pages directly into the process (topic 19), so `read` and `mmap` always agree.
* The cache uses otherwise idle RAM, and shrinks under memory pressure (topic 17): that's the `buff/cache` column of
  `free`.

The practical's `fincore` shows residency: libc is typically 100% cached, because every process uses it.

## 2. Writeback

Dirty pages are written back by **flusher threads** (one per backing device):

* periodically: pages dirty for longer than `vm.dirty_expire_centisecs` (30 s by default) are written, checked every
  `vm.dirty_writeback_centisecs` (5 s);
* when the share of dirty memory exceeds `vm.dirty_background_ratio` (10%): background writeback starts;
* when it exceeds `vm.dirty_ratio` (20%): **writers are throttled** (they must wait in `balance_dirty_pages`), which is
  why a big copy to a slow USB stick suddenly stalls;
* on `fsync`, `sync`, unmount, and memory pressure.

`/proc/meminfo` shows `Dirty:` and `Writeback:`; `/proc/vmstat` has `nr_dirty`, `nr_writeback`.

## 3. The durability contract

`write()` returning success means "the kernel has the data". **Not** that it's on disk. Until writeback, a crash or power
failure loses it.

| Call / flag | Guarantees |
|---|---|
| `fsync(fd)` | The file's data **and metadata** (size, timestamps, block mappings) are on stable storage, including flushing the device's volatile write cache |
| `fdatasync(fd)` | Data, plus only the metadata needed to read it back (size, block mappings), skipping timestamps: often cheaper |
| `O_SYNC` / `O_DSYNC` | Every `write` behaves as if followed by `fsync` / `fdatasync` |
| `sync_file_range` | Start or wait for writeback of a range: **no** metadata, **no** device cache flush: not a durability guarantee |
| `sync()`, `syncfs(fd)` | Write back everything (system-wide or one file system) |
| `fsync` on a directory | Makes changes to the directory's entries durable (new files, renames, deletes) |

**What fsync doesn't cover:** a newly created file's **directory entry** is in the parent directory, so durable creation
needs `fsync(file)` **and** `fsync(parent dir)` (topic 23's safe-update pattern, used by the practical's `atomic_replace`).

**fsync errors are serious:** if writeback fails (a dying disk, a full thin-provisioned volume), `fsync` returns `EIO`. On
Linux, the dirty pages may then be marked clean (dropped), so retrying `fsync` can "succeed" although the data is gone.
This surprised PostgreSQL in 2018 ("fsyncgate"): the safe response to an fsync error is to treat the data as lost
(crash and recover from the write-ahead log). Linux 4.13+ reports writeback errors more reliably via `errseq_t`, so every
descriptor that was open sees the error once.

## 4. Atomicity for readers vs durability

Two separate properties:

* **Atomicity:** another process never sees a half-written file. Writing a file in place can't give that. The practical's
  concurrent reader saw **2,212 torn or empty versions** while a writer rewrote an 8 KiB file in place 300 times, and
  **zero** when the writer used write-temp + rename instead.
* **Durability:** after a crash, the new version is there. That needs the fsyncs: of the temp file before the rename, and
  of the directory after it.

## 5. Direct I/O

`O_DIRECT` transfers data between the user buffer and the device by DMA, **bypassing the page cache**:

* **Why:** databases (Oracle, MySQL InnoDB, PostgreSQL in newer versions with AIO) manage their own buffer cache and
  don't want double caching, or the kernel's eviction choices.
* **Rules:** the buffer address, file offset and length must be aligned to the device's logical block size (often 512 B or
  4 KiB). The practical gets `EINVAL` for a buffer misaligned by one byte. `statx` with `STATX_DIOALIGN` (Linux 6.1) reports
  the exact requirements.
* **Not durable by itself:** the data may still sit in the device's write cache, so `O_DIRECT` is combined with `O_DSYNC` or
  `fdatasync`.
* Not supported by some file systems (tmpfs, some FUSE and network file systems).

## 6. Controlling the cache

| Call | Effect |
|---|---|
| `posix_fadvise(fd, off, len, POSIX_FADV_SEQUENTIAL)` | More aggressive readahead |
| `POSIX_FADV_RANDOM` | Disable readahead |
| `POSIX_FADV_WILLNEED` | Start reading now (prefetch) |
| `POSIX_FADV_DONTNEED` | Drop **clean** cached pages of the range (the practical: 2,048 → 0 pages after fsync) |
| `readahead(fd, off, len)` | Synchronous prefetch |
| `echo 1 > /proc/sys/vm/drop_caches` (root) | Drop all clean page cache (benchmarking cold-cache runs; never in production as a "fix") |
| `cachestat` (6.5) | Query cache statistics of a file range (cached, dirty, writeback, evicted) |

Backup and batch tools use `DONTNEED` (or `O_DIRECT`) so a one-time scan doesn't evict everyone else's working set.

## 7. Buffered I/O vs mmap vs direct I/O vs io_uring

| | Buffered `read`/`write` | `mmap` | `O_DIRECT` | io_uring |
|---|---|---|---|---|
| Copies | 1 (kernel ↔ user) | 0 | 0 (DMA) | Buffered or direct, async |
| Cache | Page cache | Page cache | None | Either |
| Concurrency | Blocking calls | Page faults | Blocking unless async | Many in flight per thread |
| Best for | General files, logs | Random read-mostly access | Databases with own cache | High-IOPS servers (topic 27) |

## 8. Pitfalls

* **Assuming `write` or `close` means durable.** Only `fsync` (or `O_SYNC`) does.
* **Forgetting the directory fsync** after creating or renaming a file.
* **Retrying fsync after `EIO`** as if the data were safe.
* **`fsync` after every small write** in a hot loop: batch (group commit), as databases do.
* **Huge dirty limits** on machines with lots of RAM: gigabytes of dirty data, then long stalls (and big losses on crash).
  Consider `vm.dirty_bytes`/`vm.dirty_background_bytes`.
* **Benchmarks that measure the page cache** (writes that never reach the disk within the test). Use `fio` with
  `--direct=1` or fsync, and drop caches between runs.

## 9. Check your understanding

1. What happens on a `read` miss and on a `write`, in the page cache?
2. When does dirty data reach the disk if nobody calls `fsync`? What happens when dirty memory exceeds `dirty_ratio`?
3. Compare `fsync`, `fdatasync` and `sync_file_range`.
4. Why must you fsync the directory after creating a file? What did "fsyncgate" teach?
5. What are O_DIRECT's alignment rules, and why does it still need `fdatasync` for durability?
6. Why is rename-based replacement atomic for readers, and what makes it durable?

## 10. Practical

`practical/` (`make test`):

| File | Shows |
|---|---|
| `cache.h` | page-cache residency of a file through `mmap` + `mincore` |
| `fincore.c` | `fincore`: cached pages for each file given |
| `test_durability.c` | an 8 MiB file fully cached after writing; 0 cached after `fsync` + `POSIX_FADV_DONTNEED`; a read brings pages back; O_DIRECT's `EINVAL` for a misaligned buffer; atomic replace (temp + fsync + rename + dir fsync) vs in-place rewrite under a concurrent reader |

```bash
make -C topics/26-page-cache-and-durability/practical test
topics/26-page-cache-and-durability/practical/bin/fincore /usr/lib/x86_64-linux-gnu/libc.so.6 /var/log/syslog
```

## References

* Michael Kerrisk, *The Linux Programming Interface*, ch. 13 "File I/O Buffering".
* `man 2 fsync`, `man 2 sync_file_range`, `man 2 posix_fadvise`, `man 2 open` (O_DIRECT, O_SYNC), `man 2 mincore`,
  `man 2 cachestat`; docs.kernel.org, `admin-guide/sysctl/vm.rst` (dirty_* settings).
* Thanumalayan Sankaranarayana Pillai et al., "All File Systems Are Not Created Equal" (OSDI 2014).
* Jonathan Corbet, "PostgreSQL's fsync() surprise" (LWN, 2018) and "Improved block-layer error handling" (LWN, 2017).
* Andrew Crotty, Viktor Leis & Andrew Pavlo, "Are You Sure You Want to Use MMAP in Your Database Management System?"
  (CIDR 2022).
* Brendan Gregg, *Systems Performance*, 2nd ed., ch. 8 "File Systems".
