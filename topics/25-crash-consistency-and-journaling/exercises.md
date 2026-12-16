# 25 · Exercises — Crash consistency and journaling

---

## 🟢 Basic

### B1. Which crash is dangerous?

For the append of one block (data, bitmap, inode), which partial outcomes cause (a) a space leak, (b) garbage in a file,
(c) silent future corruption of another file?

<details>
<summary>Solution</summary>

(a) **Bitmap marks the new block, the inode doesn't reference it**: the block is lost to everyone until fsck reclaims it.
(b) **The inode points to the new block, but the data never reached it**: the file contains whatever was there before
(possibly another user's old data: a security problem). (c) **The inode references a block the bitmap says is free**: the
allocator will later hand that block to another file, and two files will share it.
</details>

### B2. Journal size

A journal transaction logs 4 blocks of 4 KiB plus a TxBegin and a commit block. How much journal I/O does one transaction
cost in `data=journal` mode, and how much extra I/O compared with writing in place?

<details>
<summary>Solution</summary>

Journal writes: TxBegin + 4 blocks + commit = 6 blocks = 24 KiB (the TxBegin and commit are often 512 bytes to 4 KiB each).
Then the checkpoint writes the 4 blocks again in place. **Total ~40 KiB** to update 16 KiB, so roughly **2.5×** the I/O,
plus two flushes. That's why ordered mode journals only metadata, and why journal writes are batched across many
operations into one transaction (ext4 commits every 5 seconds by default, `commit=` mount option).
</details>

### B3. Recovery decisions

At boot, recovery finds in the journal: (a) TxBegin, 3 blocks, no commit; (b) TxBegin, 3 blocks, commit; (c) TxBegin, 3
blocks, a commit whose checksum doesn't match. What does it do in each case?

<details>
<summary>Solution</summary>

(a) **Discard**: the transaction never committed, so its effects never happened (the in-place blocks were never written,
because checkpointing waits for the commit). (b) **Replay** the 3 blocks to their home locations (even if they were
already checkpointed: replay is idempotent), then free the journal. (c) **Discard**: the commit is torn (some log blocks
didn't reach the disk), so it's treated as uncommitted.
</details>

---

## 🟡 Medium

### M1. Why the barrier

Using the practical's model, describe the exact crash state in which journaling without a barrier before the commit leads
to corruption, and why the checksum version handles it.

<details>
<summary>Solution</summary>

The writes TxBegin, log(data), log(bitmap), log(inode) and commit are in one group (no barrier). The device persists
**TxBegin, log(bitmap), log(inode) and commit**, but not **log(data)**, whose slot still contains its old content
("free"). Recovery sees TxBegin and a commit, so it replays: bitmap and inode are updated to point at block 3, but the
logged data entry is garbage, so block 3 never gets "world". The inode's checksum doesn't match the block:
**inconsistent**.

With a checksum in the commit block, computed over the three log blocks, recovery recomputes the checksum over what's
actually in the log, finds a mismatch (the data entry is stale), and discards the transaction: the disk stays in the
**old** consistent state.
</details>

### M2. Ordered mode and application data

In `data=ordered` mode, an editor saves a file by truncating it and writing new content, without `fsync`. Power fails 2
seconds later. What can the user find after reboot, and why doesn't journaling prevent it?

<details>
<summary>Solution</summary>

The truncate (a metadata change) may have been committed to the journal, while the new data was still in the page cache
(not yet written back; ext4's delayed allocation means blocks weren't even allocated). After reboot, the file can be
**empty or shorter**: the metadata is consistent (no garbage, no leaks), but the user's data is gone.

Journaling guarantees file system **consistency**, not that recent application writes survive. The application must
either `fsync` or use the safe-update pattern (topic 23). ext4 added a heuristic (`auto_da_alloc`) that forces data out on
truncate-then-write and rename-over patterns, because so many programs relied on ext3's behaviour.
</details>

### M3. Copy-on-write vs journaling

Compare ext4 (ordered journaling) and btrfs (copy-on-write) for: (a) a database that overwrites pages in a 100 GB file;
(b) taking hourly snapshots of a home directory; (c) detecting a bit flip on disk.

<details>
<summary>Solution</summary>

- **(a)** ext4 overwrites in place, so the file stays contiguous and random-overwrite performance is predictable; the
  database's own WAL provides atomicity. btrfs writes every overwritten page somewhere new: the file **fragments** over
  time, and write amplification rises. Databases on btrfs often disable CoW for their files (`chattr +C`).
- **(b)** btrfs snapshots are instant and share unchanged blocks. ext4 has no snapshots (you'd need LVM snapshots, which
  slow writes, or a copying backup).
- **(c)** btrfs checksums every block, and detects the flip on read (and repairs it from a mirror or a RAID copy). ext4
  checksums only metadata: a flipped bit in file data is returned silently.
</details>

---

## 🔴 Advanced

### A1. Add metadata-only ordered journaling to the simulator

Add a mode to `journal.c` that writes the data block **in place first** (followed by a barrier), and journals only the
bitmap and inode. Predict the outcome counts, and explain what it guarantees.

<details>
<summary>Solution</summary>

**Plan:** `[data → block 3] BARRIER [TxB, log(bitmap), log(inode)] BARRIER [commit] BARRIER [checkpoint bitmap, inode]
BARRIER [free journal]`.

**Prediction:** **0 inconsistent** outcomes. If the crash happens before the commit, block 3 may already contain
"world", but nothing references it (it's still marked free): the **old** state, consistent. After the commit, recovery
replays the bitmap and inode, and block 3 already holds the right data (guaranteed by the first barrier): the **new**
state.

**Guarantee:** metadata atomicity, plus "no file ever points at unwritten data", with data written only once. That's
ext4's `data=ordered`. The subtle part: the data block must be newly allocated (not overwriting a block the old file
still uses), or a crash before commit would leave the old file with partially new contents. Real file systems handle
in-place overwrites of existing blocks differently: ordered mode only orders newly allocated blocks.
</details>

### A2. Crash-consistent applications

Pillai et al. (OSDI 2014) found crash-consistency bugs in Git, LevelDB, SQLite, PostgreSQL and others, caused by
assumptions about file system behaviour. Give three such wrong assumptions, and the safe practice for each.

<details>
<summary>Solution</summary>

1. **"Appends are atomic"** (a crash leaves either the old or the full new append): on many file systems, a crash can
   leave a partial append, or a file extended with zeros or garbage (the size updated before the data). **Safe:** add
   checksums or length prefixes to records, and validate them on recovery (like database WALs).
2. **"Operations persist in the order they were issued"** (e.g. a write, then a rename): without `fsync`, the rename can
   become durable before the data. **Safe:** `fsync` the file before the rename, then `fsync` the directory.
3. **"A file's directory entry is durable once `fsync(file)` returns"**: for a newly created file, the directory entry is
   in the parent directory, so you must `fsync` the **directory** too.
4. **"rename is atomic and durable"**: it's atomic, but its durability needs a directory fsync, and some file systems
   reorder it with other operations.

Their tool (ALICE) records an application's system calls, and explores crash states that different file systems allow,
much like this topic's simulator but for real programs.
</details>
