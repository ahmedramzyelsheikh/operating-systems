# 24 · Exercises — File system implementation

---

## 🟢 Basic

### B1. Maximum file size

With 4 KiB blocks and 4-byte block pointers, an inode has 12 direct pointers, one single-indirect, one double-indirect and
one triple-indirect pointer. What's the maximum file size?

<details>
<summary>Solution</summary>

Each indirect block holds 4096 / 4 = 1,024 pointers.

- Direct: 12 × 4 KiB = 48 KiB.
- Single: 1,024 × 4 KiB = 4 MiB.
- Double: 1,024² × 4 KiB = 4 GiB.
- Triple: 1,024³ × 4 KiB = 4 TiB.

Total ≈ **4 TiB** (plus a bit). This is ext2/ext3's scheme; in practice other limits (32-bit block counts) applied too.
</details>

### B2. Count the I/Os

With TinyFs (no caching), how many block reads and writes does `fs_create("/a/new.txt")` need, assuming `/a` exists and its
directory fits in one block with free space?

<details>
<summary>Solution</summary>

- **Lookup of the parent `/a`:** root inode, root directory block(s), `/a`'s inode: about 3–4 reads.
- **Check the name doesn't exist:** read `/a`'s inode and directory block.
- **Allocate an inode:** read and write the inode bitmap (1R + 1W).
- **Write the new inode:** read and write the inode table block (1R + 1W, because other inodes share it).
- **Add the directory entry:** read `/a`'s inode, read and write its directory block, write its inode (size).

Roughly **10 reads and 4 writes**. Real file systems avoid most of this with caches, and journal the writes (topic 25).
</details>

### B3. Out of inodes

`df -h` shows 40% used on a mail server's file system, but creating files fails with "No space left on device". What's
happening?

<details>
<summary>Solution</summary>

The file system ran out of **inodes**, not blocks: millions of tiny files (one per email) used up the fixed inode table
created at `mkfs` time. `df -i` shows 100% `IUse%`. Fixes: delete or archive files, recreate the file system with more
inodes (`mkfs.ext4 -i <bytes-per-inode>` or `-N`), or use a file system that allocates inodes dynamically (XFS, btrfs).
</details>

---

## 🟡 Medium

### M1. Add extents to TinyFs

Replace TinyFs's direct and indirect pointers with up to 6 extents `{start, length}` stored in the inode. How do `bmap`,
`fs_write` (appending) and `free_inode` change? What happens when a file needs a 7th extent?

<details>
<summary>Solution</summary>

- **`bmap(file_block)`:** walk the extents, keeping a running total of lengths, until the extent covering `file_block`;
  return `start + (file_block − extent's first file block)`.
- **Appending:** allocate the next disk block **after** the last extent's end if it's free (extend the extent, length++);
  otherwise start a new extent at any free block. The allocator should prefer contiguous runs (search the bitmap for a run
  of free bits).
- **`free_inode`:** for each extent, free `length` blocks starting at `start`.
- **A 7th extent:** either fail (a simple design), or switch to an **extent tree**: the inode's slots point to blocks
  holding many extents (ext4's approach: a B-tree of extent blocks with the depth stored in the header).

Large contiguous files then need one extent instead of hundreds of pointers, and sequential reads are faster because the
data is contiguous.
</details>

### M2. Why delayed allocation?

ext4 decides where to place a written block only at writeback time, not at `write()` time. List two benefits and one
risk.

<details>
<summary>Solution</summary>

**Benefits:**

1. **Better placement:** at writeback, the kernel knows how big the file turned out to be, so it can allocate one large
   contiguous extent instead of block by block, reducing fragmentation.
2. **Avoided work:** temporary files deleted before writeback never get blocks allocated or written at all.

**Risk:** the data stays in memory longer before the blocks are even chosen, so a crash loses more recent data unless
the application calls `fsync`. The 2009 "zero-length files after a crash" problem came from applications updating files
without fsync (topic 23's safe-update pattern), and ext4 added heuristics (`auto_da_alloc`) to flush data on
rename-over and truncate patterns.
</details>

### M3. Directory scaling

A directory with 2 million files takes seconds for every `open` of a file in it on an ext2 file system, but milliseconds on
ext4. Why?

<details>
<summary>Solution</summary>

ext2 stores directory entries as a **linear list**. A lookup scans entries one by one: 2 million entries over many
thousands of blocks, so O(n) block reads per lookup (and per create, to check the name doesn't exist).

ext4 enables **`dir_index` (HTree)**: names are hashed, and a hash-indexed tree maps hash ranges to directory blocks, so a
lookup reads a couple of index blocks and one leaf block: O(log n). XFS and btrfs use B+trees for the same reason. Even
so, huge directories are slow to list (`ls` must read and sort everything), so applications shard files into
subdirectories (git's `objects/ab/cdef...`).
</details>

---

## 🔴 Advanced

### A1. TinyFs over FUSE

Make TinyFs mountable with libfuse (high-level API): which callbacks do you implement, and how do they map onto the
existing `fs_*` functions? What do you lose compared with a kernel file system?

<details>
<summary>Solution</summary>

**Callbacks (`struct fuse_operations`):**

- `getattr(path)` → `fs_lookup` + `fs_stat`, filling `struct stat` (mode from the type, size, nlink, a synthetic
  uid/gid).
- `readdir(path)` → `fs_readdir` with the filler callback.
- `open`/`release` → check the path exists (no per-open state needed).
- `read(path, buf, size, off)` → `fs_read`; `write` → `fs_write`.
- `create(path, mode)` → `fs_create(T_FILE)`; `mkdir` → `fs_create(T_DIR)`; `unlink` and `rmdir` → `fs_unlink`.
- `truncate` (needs a new `fs_truncate` freeing blocks past the new size), and `statfs` → the free block and inode counts.

Then `./tinyfuse disk.img /mnt/tiny` and use ordinary tools (`cp`, `ls`, `vim`) on it.

**What you lose:** speed (each operation is a round trip between the kernel and the daemon: context switches and copies;
kernel caching and the `writeback_cache` option reduce it), integration features (some mmap semantics, efficient
`splice`), and the daemon is a single point of failure. **What you gain:** safety, easy debugging, and any language.
</details>

### A2. Make TinyFs faster

Profile TinyFs's block I/O for "create 1,000 small files in one directory, then read them all", and propose three
optimisations with their expected impact.

<details>
<summary>Solution</summary>

**Where the I/O goes:** every operation re-reads the root inode and directory blocks for path lookup, re-reads and
rewrites the bitmap block and the shared inode-table block for each create, and scans the growing directory linearly
(quadratic in the number of files).

**Optimisations:**

1. **A block cache** (an LRU buffer cache of, say, 64 blocks, write-back with dirty bits): bitmaps, inode tables and
   directory blocks stay in memory. This turns most of the I/O into memory accesses. It's the single biggest win, like the
   kernel's page and buffer cache.
2. **A dentry cache:** a hash map from (parent inode, name) to inode number. Lookups become O(1) after the first.
3. **Indexed directories** (a hash table or B-tree inside the directory), making create's duplicate check and lookups
   O(1)/O(log n) instead of O(n).
4. **Batching writes:** coalesce the many small writes to the same inode-table block into one write at sync time.

Measure with `fs.reads`/`fs.writes` before and after. With a cache, the 1,000 creates should drop from tens of thousands
of block I/Os to a few hundred.
</details>
