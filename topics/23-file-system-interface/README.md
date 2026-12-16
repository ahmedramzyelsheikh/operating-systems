# 23 · The file system interface

> Before looking inside a file system (topics 24–26), this topic covers what it promises to programs: **files** (named,
> persistent byte arrays with metadata), **directories** (a tree of names), **links** (several names for one file, or
> a file that names another), **permissions**, and **file descriptors** with their shared offsets. The key idea is
> the separation between **names** and **inodes**, which explains hard links, why deleting an open file doesn't break
> the program using it, how `rename` gives atomic updates, and what sparse files are.
> Practical: `myls` (an `ls -li` from scratch), and tests of hard and symbolic links, unlink while open, atomic
> rename, sparse files and holes, umask and mode strings, `dup` vs `open` offsets, and `O_APPEND`.

---

## 1. Files and inodes

A file has two identities:

* An **inode** (index node): the file itself, identified by a number unique within its file system. It stores the
  **metadata** (type, permissions, owner, size, timestamps, link count) and where the data blocks are. It has **no name**.
* One or more **names** in directories, each pointing to the inode.

```mermaid
flowchart LR
  subgraph "/home/ana"
    N1["report.txt → 1342"]
    N2["final.txt → 1342"]
    N3["link.txt → (symlink, inode 1350)"]
  end
  N1 & N2 --> I["inode 1342<br/>mode 0644, uid 1000, size 8 KiB,<br/>nlink 2, blocks → ..."]
  N3 --> S["inode 1350: symlink<br/>data: 'report.txt'"]
  S -. resolved by path lookup .-> N1
```

`stat` (or `ls -li`) shows it all:

```bash
stat report.txt
#   File: report.txt  Size: 8192  Blocks: 16  IO Block: 4096  regular file
# Device: 259,2  Inode: 1342  Links: 2
# Access: (0644/-rw-r--r--)  Uid: (1000/ana)  Gid: (1000/ana)
# Access: ...  Modify: ...  Change: ...  Birth: ...
```

Timestamps: **atime** (last read; usually updated lazily with `relatime`), **mtime** (data modified), **ctime** (inode
changed: permissions, links, or data), **btime** (creation, where supported, via `statx`).

## 2. The API

| Call | Does |
|---|---|
| `open(path, flags, mode)` | Look up the path, check permissions, return a file descriptor (`O_CREAT`, `O_EXCL`, `O_TRUNC`, `O_APPEND`, `O_CLOEXEC`, `O_DIRECTORY`, `O_NOFOLLOW`, `O_TMPFILE`) |
| `read`, `write`, `pread`, `pwrite` | Transfer bytes at the current offset, or at an explicit one |
| `lseek` | Move the offset (`SEEK_SET`/`CUR`/`END`, and `SEEK_DATA`/`SEEK_HOLE` for sparse files) |
| `fsync`, `fdatasync` | Force data (and metadata) to stable storage (topic 26) |
| `stat`, `lstat`, `fstat`, `statx` | Metadata (`lstat` doesn't follow a final symlink) |
| `link`, `symlink`, `unlink`, `rename` | Manage names |
| `mkdir`, `rmdir`, `opendir`/`readdir` (`getdents64`) | Directories |
| `chmod`, `chown`, `utimensat`, `truncate` | Change metadata |
| `*at` variants (`openat`, `fstatat`, `renameat2`, ...) | Relative to a directory descriptor: race-free path handling |

## 3. Directories and path lookup

A directory is a special file mapping names to inode numbers. Every directory contains `.` (itself) and `..` (its
parent). Resolving `/home/ana/report.txt` means: start at the root inode, look up `home`, check search (`x`) permission
on each directory, follow symlinks, cross mount points, and finally reach the inode. The kernel caches lookups in the
**dentry cache** (dcache), which makes repeated lookups cheap (topic 26).

## 4. Hard links and symbolic links

| | Hard link | Symbolic link |
|---|---|---|
| What it is | Another directory entry pointing to the same inode | A small file whose content is a path |
| Link count | Increments `st_nlink` | Doesn't affect the target |
| Target deleted | The data survives under the other names | The link **dangles** (ENOENT when followed) |
| Across file systems | No (inode numbers are per file system) | Yes |
| To directories | No (would create cycles) | Yes |

The practical: after `link(orig, hard)` both names show the same inode and a link count of 2; removing `orig` leaves the
data reachable through `hard` with a count of 1. A symlink to `hard` is resolved by `stat` but described by `lstat`, and
dangles once `hard` is removed.

## 5. unlink and rename

**`unlink` removes a name, not a file.** The inode and its data are freed only when the link count is 0 **and** no
process has the file open. That's why deleting a log file that a daemon still writes doesn't free disk space until the
daemon reopens its log (`lsof | grep deleted` finds such files). The practical reads a file after unlinking it: the data
is still there, and `fstat` shows a link count of 0. `O_TMPFILE` creates such a nameless file directly (and `linkat` can
give it a name later).

**`rename` is atomic:** replacing an existing name is a single operation, so other processes see either the old file or
the new one, never a missing or half-written file. The standard pattern for safely updating a file:

```c
fd = open("config.tmp", O_WRONLY | O_CREAT | O_TRUNC, 0644);
write(fd, new_contents, len);
fsync(fd);                      /* data on disk before the name points to it (topic 26) */
close(fd);
rename("config.tmp", "config"); /* atomic switch */
/* fsync the directory too, so the rename itself is durable */
```

A process that already had `config` open keeps reading the old inode (the practical checks this). `renameat2` adds
`RENAME_NOREPLACE` and `RENAME_EXCHANGE` (atomic swap).

## 6. Sparse files

Writing at an offset beyond the end of a file leaves a **hole**: the skipped range reads as zeros but occupies no disk
blocks. The practical writes one byte at 100 MiB: the size is 104,857,601 bytes, but only 4 KiB is allocated
(`st_blocks`). VM disk images, databases and core dumps use this. `SEEK_DATA`/`SEEK_HOLE` let programs find the data
(`cp --sparse`, `tar --sparse`), and `fallocate` can punch holes in or preallocate files. `du` shows allocated space,
`ls -l` the logical size.

## 7. Permissions

Classic UNIX permissions: read, write and execute bits for the **user** (owner), the **group** and **others**:

| Bit | On a file | On a directory |
|---|---|---|
| r | Read the contents | List the names |
| w | Modify the contents | Create, delete or rename entries |
| x | Execute | Search: access entries by name (traverse) |
| setuid (`s` in the user's x) | Run with the **owner's** UID (`passwd`, `sudo`) | — |
| setgid | Run with the file's group | New files inherit the directory's group |
| sticky (`t`) | — | Only a file's owner can delete or rename it (`/tmp`) |

The process's **umask** clears bits from the mode passed to `open`/`mkdir`: `0666 & ~027 = 0640` (`-rw-r-----`), as the
practical checks. Beyond the basic bits: **ACLs** (`getfacl`/`setfacl`), **capabilities** on executables (topic 37), and
**file attributes** (`chattr +i` immutable, `+a` append-only).

## 8. File descriptors and open file descriptions

```mermaid
flowchart LR
  subgraph PA["process A: fd table"]
    a0["fd 3"] --> OFD1
    a1["fd 4 (dup of 3)"] --> OFD1
    a2["fd 5"] --> OFD2
  end
  subgraph PB["process B (after fork)"]
    b0["fd 3"] --> OFD1
  end
  OFD1["open file description:<br/>offset 2, flags O_RDONLY"] --> INODE["inode 1342"]
  OFD2["open file description:<br/>offset 0"] --> INODE
```

* A **file descriptor** is an index into the process's descriptor table.
* It points to an **open file description** (the kernel's `struct file`), which holds the **offset** and the status
  flags (`O_APPEND`, `O_NONBLOCK`).
* `dup`, `dup2` and `fork` copy descriptors that **share** one open file description, and so share the offset. A second
  `open` creates a new description with its own offset. The practical reads `a` then `b` through f1 and its dup, but `a`
  through a separate open.
* **`O_APPEND`:** every write atomically goes to the current end, even after `lseek`, which is how many processes can
  append to one log file without overwriting each other.

## 9. Pitfalls

* **Writing a file in place to update it**: a crash leaves it half-written. Use write-to-temp + fsync + rename.
* **Deleting a large log that's still open**: disk space isn't freed. Truncate it, or signal the daemon to reopen.
* **TOCTOU races**: `access()` then `open()`, or `stat()` then `open()`, while someone swaps the file for a symlink. Use
  `open` with `O_NOFOLLOW`/`O_EXCL`, then `fstat` the descriptor, and the `*at` calls.
* **Assuming inode numbers are unique across file systems**: compare `(st_dev, st_ino)` pairs.
* **Copying sparse files naively**, which fills the holes with real zeros.

## 10. Check your understanding

1. What's stored in an inode, and what's stored in a directory?
2. Compare hard links and symbolic links. Why can't you hard-link a directory?
3. Why can a program keep using a file after it's been deleted? When is the space freed?
4. Write the safe-update sequence for a configuration file, and explain each step.
5. What is a sparse file, and how do `ls -l` and `du` differ on one?
6. What do two descriptors share after `dup`? After a second `open`?

## 11. Practical

`practical/` (`make test`):

| File | Shows |
|---|---|
| `mode.h` | `st_mode` → `drwxrwxrwt`-style strings, with setuid/setgid/sticky |
| `myls.c` | `ls -li` for a directory: inode, mode, links, owner, group, size, symlink targets |
| `test_fs.c` | hard links share an inode; dangling symlinks; reading an unlinked open file (nlink 0); atomic rename while an old reader keeps the old inode; a 100 MiB sparse file using ~4 KiB; umask; dup vs open offsets; `O_APPEND` |

```bash
make -C topics/23-file-system-interface/practical test
topics/23-file-system-interface/practical/bin/myls /etc | head
```

## References

* OSTEP ch. 39 "Interlude: Files and Directories".
* Michael Kerrisk, *The Linux Programming Interface*, ch. 4–5 (file I/O), 13–18 (file buffering, attributes, ACLs,
  directories and links).
* W. Richard Stevens & Stephen Rago, *Advanced Programming in the UNIX Environment*, 3rd ed., ch. 3–4.
* `man 2 open`, `man 2 rename`, `man 2 link`, `man 7 symlink`, `man 2 statx`, `man 7 path_resolution`, `man 2 lseek`.
* Dennis Ritchie & Ken Thompson, "The UNIX Time-Sharing System" (1974), §3 "The File System".
