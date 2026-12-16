# 25 · Crash consistency and journaling

> A single file system operation often updates several blocks: appending to a file touches the data block, the
> bitmap and the inode. The disk writes one block at a time, and power can fail between any two writes, or the disk
> cache can reorder them. This topic is about surviving that: the **crash consistency problem**, `fsck` and why it
> doesn't scale, **journaling** (write-ahead logging) in data and ordered modes, **write barriers**, cache flushes and FUA,
> **checksummed commits**, and the alternatives: **copy-on-write** file systems (ZFS, btrfs), **log-structured** file
> systems (LFS, F2FS), and soft updates.
> Practical: a crash simulator that tries **every** crash point and every reordering a device cache allows, for four
> protocols: update in place (5 inconsistent outcomes), journaling with barriers (0), journaling without a barrier
> before the commit (1: recovery replays garbage), and a checksummed commit (0 again).

---

## 1. The problem

Replacing a file's single data block (the practical's update) must write three blocks:

```mermaid
flowchart LR
  D["data block 3 ← 'world'"] --- B["bitmap ← free 2, use 3"] --- I["inode ← ptr=3, checksum"]
```

If only some of them reach the disk:

| Blocks written before the crash | Result |
|---|---|
| Data only | Fine: nobody references block 3, the old file is intact |
| Bitmap only | Block 2 is marked free while the inode still uses it: the next allocation **overwrites a live file** |
| Inode only | The inode points to block 3, which holds **garbage**, and isn't marked in use |
| Data + bitmap | Block 2 marked free while in use (corruption waiting to happen) |
| Bitmap + inode | The inode points to garbage |
| Data + inode | Block 3 in use but marked free: a later allocation will reuse it |

Worse, disks have **write caches** and may persist writes **out of order**, so "the order the OS issued them" doesn't
determine what survives. The practical's in-place update, crashed at every point and every reordering, ends up
inconsistent in 5 of 9 cases.

## 2. fsck

The original answer: let crashes happen, then run **fsck** at boot to scan all metadata and repair inconsistencies
(rebuild bitmaps from inodes, fix link counts, move orphans to `lost+found`). Problems:

* It's **proportional to the file system size**, not to the amount of damage: hours for a multi-terabyte disk.
* It can only make metadata consistent; it can't know which data is correct (an inode pointing at garbage looks valid).

fsck still exists as a last resort, but no modern file system relies on it for routine crashes.

## 3. Journaling (write-ahead logging)

Before updating anything in place, write a description of the update to a **journal** (a reserved area), and mark it
**committed**. Then **checkpoint**: write the blocks to their real locations. After a crash, **replay** committed
transactions from the journal, and ignore uncommitted ones:

```mermaid
sequenceDiagram
  participant FS as File system
  participant J as Journal (on disk)
  participant H as Home locations
  FS->>J: TxBegin, logged blocks (data, bitmap, inode)
  Note over FS,J: BARRIER: log contents durable
  FS->>J: TxEnd (commit)
  Note over FS,J: BARRIER: commit durable — the update has happened
  FS->>H: checkpoint: write the blocks in place
  Note over FS,H: BARRIER
  FS->>J: free the journal space
```

* **Atomicity:** the commit block is a single sector written atomically. Before it, the transaction never happened;
  after it, recovery redoes it. The practical's journaled update, crashed everywhere, always recovers to the **old or the
  new** state.
* **Idempotent replay:** replaying a transaction twice gives the same result, so a crash during recovery is harmless.
* **Recovery time** is proportional to the journal size (seconds), not the disk size.

### Barriers and FUA

The order matters at two points: the logged blocks must be durable **before** the commit, and the commit must be durable
**before** checkpointing. The kernel enforces this by flushing the device's volatile write cache (`REQ_PREFLUSH`) and
writing the commit with **FUA** (force unit access), so it bypasses the cache.

Without a barrier between the log contents and the commit, a reordering cache can persist the commit **before** the
data it commits. Recovery then sees a valid commit, and replays whatever stale content was in the log slots, which
corrupts the file system. The practical finds exactly such a state.

**Journal checksums** (ext4's `journal_checksum`, jbd2 v3): the commit block includes a checksum of the transaction's
log blocks. A commit whose checksum doesn't match marks a torn transaction, so recovery discards it. With a checksum,
the commit can even be written without waiting for a flush first (`journal_async_commit`), and the practical is
consistent again.

### What gets journaled

| ext3/ext4 mode | Journals | Order | Trade-off |
|---|---|---|---|
| `data=journal` | Metadata **and** data | All through the journal | Safest; every data block is written twice |
| `data=ordered` (default) | Metadata only | Data blocks written to their home location **before** the metadata transaction commits | No garbage in files after a crash; data written once |
| `data=writeback` | Metadata only | No ordering of data vs metadata | Fastest; files may contain stale or garbage blocks after a crash |

Ordered mode is the common compromise: metadata is always consistent, and a file never points at blocks that weren't
written. But a crash can still lose recent data that wasn't `fsync`ed (topic 26).

## 4. Copy-on-write file systems

ZFS, btrfs, bcachefs and Apple's APFS never overwrite live data. An update writes **new copies** of the changed blocks,
then of their parents up the tree, and finally switches the root pointer (the "überblock" or superblock) atomically:

```mermaid
flowchart TB
  R1[old root] --> A1[node A] --> D1[data 2]
  R2[new root] --> A2[node A'] --> D2[data 3 'world']
  A2 --> X[unchanged subtree]
  A1 --> X
```

* **Always consistent on disk:** before the root switch, the old tree is intact; after it, the new one is complete.
* **Snapshots are nearly free:** keep an old root.
* **Checksums of every block** stored in the parent: silent corruption (bit rot) is detected, and repaired from a mirror
  or parity.
* **Costs:** fragmentation over time (an overwrite moves the block), write amplification up the tree (mitigated by
  batching updates into transaction groups), and complex space accounting.

## 5. Log-structured file systems

Rosenblum and Ousterhout's **LFS** (Sprite, 1991): since writes dominate disk traffic when reads are cached, buffer all
updates (data and metadata) and write them **sequentially** in large segments at the head of a log. An inode map finds
the latest inodes. Crash recovery reads the last checkpoint and rolls forward. The cost is the **cleaner**, which
compacts partly dead segments. LFS's ideas live on in **F2FS** (designed for flash, used on Android), in SSD FTLs
(topic 22), and in LSM-tree databases (RocksDB).

## 6. Soft updates and others

**Soft updates** (BSD's FFS) track dependencies between metadata blocks in memory and order their writes so the disk is
always consistent except for leaked blocks, reclaimed by a background fsck. **XFS** journals metadata logically.
**Databases** do their own write-ahead logging on top of the file system, relying on `fsync` (topic 26).

## 7. Pitfalls

* **Disabling write barriers** (`nobarrier`) on drives without power-loss protection, for speed.
* **Consumer drives that lie about flushes** (acknowledging a flush before data is durable). Enterprise SSDs have
  capacitors to finish writes on power loss.
* **Assuming journaling protects your data**: it protects metadata consistency. Recent writes are lost without `fsync`.
* **Assuming ordered mode means rename is safe**: use the write-temp, fsync, rename, fsync-directory pattern (topic 23).
* **Running btrfs or ZFS without monitoring scrubs and free space**: copy-on-write file systems behave badly when nearly
  full.

## 8. Check your understanding

1. List what can go wrong if only some of the data block, bitmap and inode writes of an append reach the disk.
2. Why doesn't fsck scale, and what can't it repair?
3. Walk through a journaled update and recovery. Why is the commit block the point of atomicity?
4. Why are barriers needed, and what does a checksum in the commit block add?
5. Compare `data=journal`, `data=ordered` and `data=writeback`.
6. How do copy-on-write file systems stay consistent without a journal?

## 9. Practical

`practical/` (`make test`):

| File | Shows |
|---|---|
| `journal.c`, `journal.h` | a disk with one file; four update protocols as lists of writes with barriers; journal recovery (with optional commit checksums); a consistency classifier; an exhaustive crash enumerator (every prefix of barrier groups × every subset of the in-flight group) |
| `crashsim.c` | the outcome table for all four protocols |
| `test_journal.c` | in place: some inconsistent outcomes; journal + barriers: none, and both old and new outcomes occur; no barrier before the commit: an inconsistent replay; a commit checksum fixes it; recovery is idempotent |

```bash
make -C topics/25-crash-consistency-and-journaling/practical test
topics/25-crash-consistency-and-journaling/practical/bin/crashsim
```

## References

* OSTEP ch. 42 "Crash Consistency: FSCK and Journaling" and ch. 43 "Log-structured File Systems".
* Vijayan Prabhakaran, Andrea & Remzi Arpaci-Dusseau, "Analysis and Evolution of Journaling File Systems" (USENIX ATC 2005).
* Mendel Rosenblum & John Ousterhout, "The Design and Implementation of a Log-Structured File System" (SOSP 1991).
* Jeff Bonwick et al., "The Zettabyte File System" (2003); Ohad Rodeh, Josef Bacik & Chris Mason, "BTRFS: The Linux
  B-tree Filesystem" (*TOS*, 2013).
* Thanumalayan Sankaranarayana Pillai et al., "All File Systems Are Not Created Equal: On the Complexity of Crafting
  Crash-Consistent Applications" (OSDI 2014).
* Changman Lee et al., "F2FS: A New File System for Flash Storage" (FAST 2015).
* docs.kernel.org: "ext4 Journal (jbd2)" and the ext4 data mode documentation.
