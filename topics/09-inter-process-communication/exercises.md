# 09 · Exercises — Inter-process communication

---

## 🟢 Basic

### B1. Pick the mechanism

Which IPC fits each case? (a) `grep error log.txt | sort | uniq -c`; (b) a CLI talking to a local daemon (like
`docker` to `dockerd`); (c) a video decoder handing 50 MB frames to a renderer process 60 times a second; (d) a
high-priority shutdown message that must overtake queued work; (e) a privileged helper giving an unprivileged process
access to a raw network socket.

<details>
<summary>Solution</summary>

(a) **Pipes**. (b) **A UNIX domain stream socket**, with `SO_PEERCRED` for authorization. (c) **Shared memory** (or
`memfd` buffers passed once, then reused, with a small control channel): copying 3 GB/s through the kernel is wasteful.
(d) **A POSIX message queue** with a higher priority. (e) **`SCM_RIGHTS`** descriptor passing over a UNIX socket.
</details>

### B2. Will it hang?

```c
int p[2]; pipe(p);
if (fork() == 0) { dup2(p[1], 1); execlp("ls", "ls", NULL); }
char buf[4096]; while (read(p[0], buf, sizeof buf) > 0) { /* ... */ }
```

<details>
<summary>Solution</summary>

**Yes, it hangs.** The parent never closes its own `p[1]`, so after `ls` exits, a write end is still open (in the
parent), and `read` never returns 0. The child also keeps `p[0]` and the original `p[1]` open through `exec`, which is
harmless here but sloppy.

**Fix:** `close(p[1])` in the parent after `fork`. In the child, close `p[0]` and `p[1]` after `dup2` (or create the
pipe with `O_CLOEXEC`).
</details>

### B3. Pipe atomicity

Two processes each write 8,000-byte records into the same pipe. A reader sometimes gets records mixing both writers'
bytes. Why, and how do you fix it?

<details>
<summary>Solution</summary>

8,000 bytes > `PIPE_BUF` (4096), so the kernel may split each write and interleave the pieces with the other writer's
data.

**Fixes:** keep records ≤ 4096 bytes; or give each writer its own pipe; or use a `SOCK_SEQPACKET` or `SOCK_DGRAM` UNIX
socket (each message is delivered whole); or protect the writes with a lock.
</details>

---

## 🟡 Medium

### M1. Shared memory with a crash

In the practical's ring buffer, the producer is killed while holding `lock`. What happens to the consumer? How would
you make the design robust?

<details>
<summary>Solution</summary>

The consumer blocks forever in `sem_wait(&r->lock)`: a semaphore has no owner, so nothing releases it when the holder
dies.

**Robust designs:**

- Use a **robust process-shared mutex** (`pthread_mutexattr_setrobust(PTHREAD_MUTEX_ROBUST)`). If the owner dies, the
  next locker gets `EOWNERDEAD`, repairs the shared state (it may be half-updated), calls `pthread_mutex_consistent`, and
  continues.
- Or design **lock-free single-producer/single-consumer** rings (topic 13), where each side writes only its own index:
  a dead producer leaves the ring consistent, just not growing.
- Detect the peer's death (pidfd, `SIGCHLD`, or a socket closing) and reset the region.
</details>

### M2. Benchmark design

You want to compare the **throughput** of pipes, UNIX sockets and shared memory for 1 GB of data in 64 KiB messages.
Describe a fair benchmark, and predict the ranking.

<details>
<summary>Solution</summary>

**Fair:** the same producer/consumer processes, pinned to two specific CPUs (try the same core's SMT siblings and
different sockets). Warm up first. Transfer 1 GB, verify a checksum on the consumer side (so nothing is optimised away),
and repeat and report the median. Include `vmsplice`/`splice` for pipes as a variant, and a shared-memory ring with
futex wake-ups and a spinning version.

**Prediction:**

- **Shared memory is fastest**: no copy through the kernel, so it's limited by memory bandwidth (many GB/s), or by
  cache-to-cache transfer if the buffer fits in the LLC.
- **Pipes and UNIX sockets** copy twice (user → kernel → user): typically a few GB/s. With 64 KiB messages the
  per-call overhead is amortised. UNIX stream sockets and pipes are close; `vmsplice` can approach zero-copy.
</details>

### M3. Abstract sockets

Linux supports "abstract" UNIX socket names (the first byte of `sun_path` is `\0`). What problems do they solve, and
what security issue do they introduce in containers?

<details>
<summary>Solution</summary>

**They solve:** no file to create or clean up (no stale socket files after a crash), and no dependence on file system
permissions or mount layout.

**The security issue:** abstract names live in the **network namespace**, not the file system, and have **no permission
bits**. Any process in the same network namespace can connect, including processes in other containers that share the
host's network namespace (`--net=host`). Some exploits used this to reach privileged daemons that listened on abstract
sockets. Mitigations: authenticate with `SO_PEERCRED`, use path-based sockets with permissions, or isolate the network
namespaces.
</details>

---

## 🔴 Advanced

### A1. Zero-copy video pipeline

Design the IPC between a decoder process and a renderer process for 4K video (about 12 MB per frame at 60 fps),
including buffer ownership, synchronization and failure handling. Don't copy frames.

<details>
<summary>Solution</summary>

**Buffers:** a pool of N frame buffers allocated as **memfds** (or DMA-BUF descriptors from the GPU or decoder, as
Wayland and V4L2 do). The decoder creates them, and passes each fd **once** over a UNIX socket with `SCM_RIGHTS`. Both
sides `mmap` them.

**Control channel:** a `SOCK_SEQPACKET` UNIX socket carrying small messages: "frame ready: buffer 3, timestamp T" and
"buffer 3 released". Ownership passes explicitly, so each buffer is owned by exactly one side at a time: no locks on
pixel data.

**Synchronization:** the message boundaries give ordering. For GPU buffers, sync fences (sync_file fds) say when
rendering or decoding has finished.

**Flow control:** if the decoder has no free buffer, it waits (or drops frames for live video).

**Failure handling:** if the socket closes, the peer is dead. Unmap and reset. Seal the memfds (`F_SEAL_SHRINK`) so the
peer can't truncate them and crash you with SIGBUS. Validate the buffer indices and sizes in every message.
</details>

### A2. Build an eventfd-based notifier

Replace the semaphores in `shmring.h` with a lock-free single-producer/single-consumer ring plus `eventfd`s used only to
wake a sleeping side. Explain how to avoid both lost wake-ups and a system call per item.

<details>
<summary>Solution</summary>

**Ring:** atomic head (written only by the consumer) and tail (written only by the producer), with release/acquire
ordering (topic 13).

**Avoiding a system call per item:** each side has a "sleeping" flag in shared memory. The producer writes the item,
publishes the tail (release), then checks the consumer's sleeping flag (with a full fence, or a seq_cst operation).
Only if it's set does it `write` to the consumer's eventfd. The consumer spins briefly, and only when the ring is empty:

1. Sets `sleeping = 1` (seq_cst).
2. **Re-checks the ring.** If it isn't empty, clears the flag and continues. This closes the lost-wake-up window:
   either the producer sees the flag, or the consumer sees the item.
3. Blocks in `read(eventfd)` (or `epoll`), then clears the flag and loops.

The same applies symmetrically for a full ring. Under load, no system calls happen at all. When idle, the cost is one
wake-up per idle-to-busy transition. Futexes (topic 10) give the same pattern without fds, and io_uring's rings use the
same flag-and-recheck protocol.
</details>
