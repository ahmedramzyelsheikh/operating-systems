# 23 · Exercises — The file system interface

---

## 🟢 Basic

### B1. Link counts

A fresh empty directory `d` has a link count of 2. Why? What is it after creating two subdirectories inside it, and after
creating three regular files?

<details>
<summary>Solution</summary>

A new directory has two names: its entry in the parent, and its own `.`. Each **subdirectory** adds one more (its `..`
points to `d`), so after two subdirectories the count is **4**. Regular files don't change it (they have no `..`), so it
stays **4**. (Some file systems, like btrfs, always report 1 for directories.)
</details>

### B2. What does df say?

A 40 GB log file is deleted with `rm`, but `df` shows no free space gained. Explain and fix without rebooting.

<details>
<summary>Solution</summary>

A process (the logging daemon) still has the file open. `rm` removed the name, but the inode and its blocks stay
allocated until the last descriptor closes. Find it with `lsof +L1` or `lsof | grep deleted`. Fix: make the daemon reopen
its log (SIGHUP, `systemctl reload`, or logrotate's postrotate), or truncate the file through the open descriptor:
`: > /proc/<pid>/fd/<n>`.
</details>

### B3. Permission puzzle

A directory has mode `drwx--x--x` and is owned by `ana`. User `ben` (not in ana's group) runs `ls /home/ana/dir` and
`cat /home/ana/dir/notes.txt` (where `notes.txt` is `-rw-r--r--`). What happens?

<details>
<summary>Solution</summary>

`ls` fails ("Permission denied"): listing needs `r` on the directory, and `ben` has only `x`. `cat` **succeeds**: `x` on the
directory lets him traverse it to a name he already knows, and the file itself is world-readable. This is how private
home directories can still serve `~/public_html`.
</details>

---

## 🟡 Medium

### M1. Safe updates

Explain what can go wrong with each of these ways to update a config file, compared with the write-temp-fsync-rename
pattern: (a) `open(O_TRUNC)` + `write`; (b) write a temp file + `rename`, without `fsync`; (c) the full pattern without
fsyncing the directory.

<details>
<summary>Solution</summary>

- **(a)** A crash, or a reader, between the truncate and the end of the write sees an empty or partial file.
- **(b)** The rename can become durable **before** the data (the metadata is journaled, the data isn't written yet).
  After a crash, `config` may be an empty or zero-filled file. This is the classic ext4 "zero-length file" problem (which
  led to the `auto_da_alloc` heuristic in ext4).
- **(c)** The data is on disk, but the directory entry change may not be. After a crash, the old `config` may still be
  there (and the temp file lost or present). Safe, but not durable: the update may be lost.

Only temp + `fsync(file)` + `rename` + `fsync(directory)` gives "either the old or the new file, and the new one is
durable once the sequence returns" (topic 26).
</details>

### M2. TOCTOU

```c
if (access(path, W_OK) == 0) {
    int fd = open(path, O_WRONLY);
    write(fd, data, n);
}
```

This runs in a setuid-root program. Show the attack, and fix it.

<details>
<summary>Solution</summary>

**Attack:** between `access` (which checks the **real** user's permissions) and `open` (which runs with root's effective
UID), the attacker replaces `path` (e.g. in `/tmp`) with a symlink to `/etc/shadow`. `access` checked a harmless file, and
`open` writes to the protected one as root. This is a time-of-check-to-time-of-use race.

**Fixes:**

- Don't check, then act: drop privileges (`seteuid(getuid())`), and let `open` itself do the permission check, then
  restore privileges if needed.
- Use `O_NOFOLLOW` and `O_EXCL` when creating, `openat` relative to a trusted directory descriptor, and `fstat` the open
  descriptor to verify what you actually opened.
- Avoid world-writable directories for privileged programs' files.
</details>

### M3. Shared offsets

A shell script does `(echo one; echo two) > out.txt`. Both `echo`s write through the same stdout. Why does `out.txt` contain
both lines in order, rather than "two" overwriting "one"? What would happen if each `echo` opened `out.txt` itself with
`O_WRONLY` (no `O_APPEND`)?

<details>
<summary>Solution</summary>

The shell opens `out.txt` once. The subshell and both `echo` processes inherit **descriptor 1** through `fork`, which
shares one open file description, and so one **offset**. The first write leaves the offset at 4, and the second writes at
4.

If each opened the file separately, each would get its own open file description with an offset of 0: "two\n" would
overwrite "one\n", leaving just "two". With `O_APPEND`, each write would go to the end, so both lines would survive
(that's what `>>` uses).
</details>

---

## 🔴 Advanced

### A1. Implement cp with sparse support

Write the core loop of `cp --sparse=always`: copy a file while preserving holes, using `SEEK_DATA`/`SEEK_HOLE`, and
alternatively `copy_file_range`. Which is better on a copy-on-write file system like btrfs?

<details>
<summary>Solution</summary>

```c
off_t end = lseek(in, 0, SEEK_END), pos = 0;
while (pos < end) {
    off_t data = lseek(in, pos, SEEK_DATA);
    if (data < 0) break;                          /* ENXIO: only a hole remains */
    off_t hole = lseek(in, data, SEEK_HOLE);
    /* copy [data, hole) with pread/pwrite at the same offsets; the gap before `data` stays a hole */
    copy_range(in, out, data, hole);
    pos = hole;
}
ftruncate(out, end);                              /* restore the full size, including a trailing hole */
```

**`copy_file_range`** asks the kernel to copy a range between two files. On file systems that support it, it can do
**server-side copies** (NFS 4.2), or **reflinks** on copy-on-write file systems (btrfs, XFS with reflink): the new file
shares the old file's extents, so the copy is instant and takes no extra space until either file is modified
(`cp --reflink`). On btrfs, `copy_file_range` (or the `FICLONE` ioctl) is far better than reading and writing the data.
</details>

### A2. Design a safe log rotation

A service writes to `/var/log/app.log`. Design log rotation so that no line is lost or duplicated, comparing (a) rename +
signal to reopen, (b) copytruncate, and (c) the service writing to stdout managed by journald.

<details>
<summary>Solution</summary>

- **(a) Rename + reopen:** rotate with `rename(app.log, app.log.1)`. The service keeps writing to the same inode (now
  named `app.log.1`), because its descriptor follows the inode, not the name. Then signal it (SIGHUP) to reopen
  `app.log`, which creates a new file. **No lines are lost**, and each line ends up in exactly one file. It needs the
  service to support reopening, and compression must wait until the service has switched over.
- **(b) copytruncate:** copy `app.log` to `app.log.1`, then truncate `app.log` to 0. Works with programs that can't
  reopen, but lines written **between the copy and the truncate are lost**, and if the program doesn't use `O_APPEND`, it
  keeps writing at its old offset, creating a sparse file full of zeros.
- **(c) journald:** the service writes to stdout, and systemd-journald stores, rotates and rate-limits the logs, with
  structured metadata. No rotation logic in the service, and no lost lines.

**Prefer (c)** for systemd services, (a) when files are required, and (b) only as a last resort.
</details>
