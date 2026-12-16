# 24 · File system implementation

> How does a file system turn a disk (an array of blocks) into files and directories? This topic builds one: the
> on-disk structures (superblock, bitmaps, inode table, data blocks), how inodes find their data (direct, indirect and
> multi-level pointers vs **extents**), how directories are stored, what `open`/`read`/`write` cost in block I/O, and
> the caches that make it fast (the inode cache, dentry cache and page cache). It then looks at real designs (the
> Berkeley Fast File System's locality, ext4's extents and block groups), the **VFS** layer that lets Linux host dozens
> of file systems, and **FUSE**, which lets them live in user space.
> Practical: **TinyFs**, a complete inode file system on a disk image (mkfs, nested directories, files up to 268 KiB
> with an indirect block, holes, unlink, remount, and an fsck-style consistency check), plus `tfs`, a CLI to use it.

---

## 1. On-disk layout

TinyFs follows OSTEP's "very simple file system" (vsfs) on 1 KiB blocks:

```text
block:  0        1             2            3 ......... 10   11 ......................... N-1
      ┌───────┬─────────────┬────────────┬─────────────────┬────────────────────────────────┐
      │ super │ inode bitmap│ data bitmap│ inode table     │ data blocks                     │
      │ block │ 1 bit/inode │ 1 bit/block│ 128 × 64 bytes  │ file contents, directories,     │
      │       │             │            │                 │ indirect blocks                 │
      └───────┴─────────────┴────────────┴─────────────────┴────────────────────────────────┘
```

| Structure | Holds |
|---|---|
| **Superblock** | Magic number, sizes, where everything else starts: read first at mount |
| **Bitmaps** | Which inodes and data blocks are free (1 bit each) |
| **Inode table** | Fixed-size inodes: type, link count, size, block pointers (no names) |
| **Data blocks** | File contents, directory entries, indirect blocks |

## 2. Finding a file's data

```mermaid
flowchart LR
  I["inode<br/>size, type<br/>direct[0..11]<br/>indirect"] --> D0[data block] & D1[data block] & D11["... (12 direct)"]
  I --> IND["indirect block:<br/>256 pointers"] --> E0[data block] & E1[data block] & E255["... (256 more)"]
```

* **Direct pointers** cover small files with no extra I/O (most files are small).
* An **indirect block** holds more pointers: with 1 KiB blocks and 4-byte pointers, 256 more blocks. TinyFs's maximum
  file is (12 + 256) × 1 KiB = 268 KiB. Real UNIX file systems add **double** and **triple** indirect blocks (ext2/3: with
  4 KiB blocks, up to ~4 TiB).
* **Extents** (ext4, XFS, btrfs, NTFS): instead of one pointer per block, store (start block, length) runs. A 1 GiB
  contiguous file needs one extent instead of 262,144 pointers. ext4 keeps up to four extents in the inode, and an
  extent tree for more.
* **Holes:** an unallocated pointer means "zeros" (sparse files, topic 23). The practical writes at 100 KiB into an empty
  file, and only the indirect block and one data block get allocated.

## 3. Directories

A directory is a file whose content is a list of (name, inode number) entries. TinyFs uses fixed 32-byte entries, with
deleted entries marked free for reuse. ext2/3 use variable-length entries; ext4's `dir_index` adds an **HTree** (a
hash-indexed B-tree) so lookups in directories with millions of entries stay fast; XFS and btrfs use B+trees.

## 4. The cost of operations

Without caching, opening `/docs/notes/todo.txt` reads the root inode, the root directory's blocks, the `docs` inode, its
blocks, the `notes` inode, its blocks, and finally `todo.txt`'s inode: the practical counts **24 block reads** for this
one lookup. Creating a file is worse: read and write the inode bitmap, the new inode, the parent's directory block and
inode, and maybe the data bitmap.

| Operation | Typical block I/O (uncached) |
|---|---|
| `open` a path of depth d | ~2 per component (inode + directory block), more for big directories |
| `read` one block | 1 (+ indirect block if needed) |
| `write` a new block (append) | data bitmap read+write, the data block, the inode (and indirect block) |
| `create` | inode bitmap, inode, parent directory block, parent inode |

## 5. Caching and buffering

Real systems hide most of this:

* **Dentry cache** (dcache): recently resolved names → inodes, so path lookups usually hit memory.
* **Inode cache:** in-memory inodes (`struct inode`).
* **Page cache:** file contents in RAM (topic 26). Reads hit memory; writes are **buffered** and written back later,
  letting the kernel batch and reorder them, and skip writing files deleted soon after (temporary files).

The trade-off is durability: buffered writes can be lost in a crash, which is topic 25's subject.

## 6. Locality: FFS and block groups

The first UNIX file system scattered data across the disk, and achieved ~2% of the disk's bandwidth. McKusick et al.'s
**Fast File System** (BSD, 1984) introduced:

* **Cylinder groups** (block groups in ext2/3/4): the disk is divided into groups, each with its own bitmaps, inodes and
  data.
* **Placement heuristics:** put a file's inode and data in the same group as its directory; spread directories across
  groups; split large files across groups so they don't fill one.
* Larger blocks with fragments for small files.

Result: 10–20× faster. ext4 keeps the idea (block groups, flex_bg), and adds **delayed allocation** (choose blocks at
writeback time, when the final size is known), **multi-block allocation**, and preallocation (`fallocate`).

## 7. The VFS

Linux supports dozens of file systems (ext4, XFS, btrfs, tmpfs, NFS, procfs, overlayfs, FUSE ...) behind one interface,
the **virtual file system**:

```mermaid
flowchart TB
  APP["open/read/write/stat"] --> VFS["VFS: path lookup, dcache, permission checks,<br/>file descriptors, page cache"]
  VFS --> EXT4[ext4] & XFS[xfs] & BTRFS[btrfs] & TMPFS[tmpfs] & NFS[nfs] & PROC[procfs] & FUSE[fuse]
  FUSE -. /dev/fuse .-> USER["user-space daemon<br/>(sshfs, s3fs, ...)"]
```

Each file system provides operation tables: `super_operations`, `inode_operations` (lookup, create, mkdir, unlink),
`file_operations` (read_iter, write_iter, mmap, fsync), and `address_space_operations` (moving pages between the page
cache and disk). The VFS objects are the **superblock**, the **inode**, the **dentry** and the **file**.

## 8. FUSE

**Filesystem in Userspace** forwards VFS operations to a user-space daemon through `/dev/fuse`. It makes file systems easy
to write and safe (a bug crashes the daemon, not the kernel): sshfs, rclone mounts, s3fs, gocryptfs, and many container
and cloud storage tools. Writing TinyFs as a FUSE file system is a natural extension (exercise A1). The cost is extra
context switches and copies, reduced with splice, caching, and recent work like FUSE over io_uring (Linux 6.14+).

## 9. Pitfalls

* **Running out of inodes** with plenty of free space (millions of tiny files on a file system created with too few
  inodes: `df -i`).
* **Huge directories** on file systems without indexed directories.
* **Fragmentation** from many interleaved appends (delayed allocation and preallocation help).
* **Trusting a file system image you didn't create**: mounting untrusted images exercises complex kernel parsers (use
  FUSE or a VM).

## 10. Check your understanding

1. Describe each region of the vsfs/TinyFs layout.
2. How large can a file be with 12 direct pointers and one single-indirect block of 1 KiB blocks? With a double-indirect
   block added?
3. What advantages do extents have over block pointers?
4. Count the block I/Os to read the first block of `/a/b/c.txt` with no caching.
5. What problem did FFS's cylinder groups solve?
6. What does the VFS do, and what does a file system have to implement for it?

## 11. Practical

`practical/` (`make test`):

| File | Shows |
|---|---|
| `tinyfs.c`, `tinyfs.h` | mkfs, mount, bitmaps, inodes with 12 direct + 1 indirect pointer, directories of 32-byte entries, path lookup, create, read, write (with holes), unlink, and an fsck-style check |
| `tfs.c` | a CLI: `mkfs`, `mkdir`, `put`, `ls`, `cat`, `rm`, `df` on an image |
| `test_tinyfs.c` | root with `.` and `..`; nested paths; a 200 KiB file through the indirect block; holes; persistence across remount; 24 block reads for an uncached lookup; non-empty directories can't be removed; every inode and block returned on delete; consistency checks |

```bash
make -C topics/24-file-system-implementation/practical test
cd topics/24-file-system-implementation/practical
bin/tfs disk.img mkfs && bin/tfs disk.img mkdir /docs && bin/tfs disk.img put Makefile /docs/Makefile
bin/tfs disk.img ls /docs && bin/tfs disk.img cat /docs/Makefile && bin/tfs disk.img df
```

## References

* OSTEP ch. 40 "File System Implementation" and ch. 41 "Locality and The Fast File System" (with the vsfs simulator).
* Marshall Kirk McKusick, William Joy, Samuel Leffler & Robert Fabry, "A Fast File System for UNIX" (*TOCS*, 1984).
* Avantika Mathur et al., "The new ext4 filesystem: current status and future plans" (OLS 2007).
* docs.kernel.org: "Overview of the Linux Virtual File System", "ext4 Data Structures and Algorithms", "FUSE".
* xv6 book, ch. 8 "File system" (a small, complete implementation with logging).
* Daniel Bovet & Marco Cesati, *Understanding the Linux Kernel*, 3rd ed., ch. 12 "The Virtual Filesystem" (2.6-era, still
  the clearest VFS walkthrough).
