# 27 · Exercises — Event-driven and asynchronous I/O

---

## 🟢 Basic

### B1. Which model?

Choose blocking threads, an epoll event loop, or io_uring for: (a) a chat server with 50,000 mostly idle WebSocket
connections; (b) a command-line tool copying one file; (c) a storage engine issuing 500,000 random 4 KiB reads per second on
NVMe; (d) an internal admin service with 20 users.

<details>
<summary>Solution</summary>

(a) **epoll event loop** (or a runtime built on one): idle connections cost almost nothing. (b) **Blocking** `read`/`write`
(or `copy_file_range`): simplest, and fast enough. (c) **io_uring** (with O_DIRECT, registered buffers, maybe polling):
batching and fewer system calls are essential at that rate. (d) **Blocking threads**: simplicity wins at low scale.
</details>

### B2. Spot the bug

An edge-triggered epoll server reads 4 KiB from a socket on each `EPOLLIN` event, then returns to `epoll_wait`. Clients
sending 10 KiB messages sometimes hang. Why?

<details>
<summary>Solution</summary>

With `EPOLLET`, the event fires only when **new** data arrives. After reading 4 KiB of a 10 KiB message, 6 KiB is still in
the socket buffer, but no new event will come until the client sends more, which it won't, because it's waiting for the
reply. **Fix:** loop on `read` until it returns `EAGAIN` on every event (or use level-triggered mode).
</details>

### B3. Count the system calls

A program reads 1,000 blocks of a file with `pread` in a loop, vs submitting them through io_uring in batches of 100 with
one `io_uring_enter` per batch that also waits for the batch. How many system calls does each make?

<details>
<summary>Solution</summary>

`pread` loop: **1,000** system calls. io_uring: **10** (one `io_uring_enter` per batch of 100, submitting and waiting), plus
setup. With `SQPOLL`, the submissions need no system call at all; waiting may still need one, unless completions are
polled from the CQ.
</details>

---

## 🟡 Medium

### M1. Partial writes

The practical's echo loop assumes the reply fits the socket buffer. Describe how to handle partial writes correctly in an
epoll server.

<details>
<summary>Solution</summary>

- Keep a **per-connection output buffer**. Try to `write` the reply immediately. If only part is written (or `EAGAIN`),
  store the rest in the buffer.
- Register **`EPOLLOUT`** interest for that connection (`epoll_ctl(MOD, EPOLLIN | EPOLLOUT)`).
- When `EPOLLOUT` fires, write from the buffer until it's empty or `EAGAIN`. When it's empty, remove `EPOLLOUT` (otherwise
  level-triggered epoll will report "writable" in a busy loop).
- **Backpressure:** if a client doesn't read and its output buffer grows past a limit, stop reading its input (remove
  `EPOLLIN`) or disconnect it, so one slow client can't exhaust memory.
</details>

### M2. Thundering herd

Eight worker threads each call `epoll_wait` on the same epoll set containing the listening socket. When one connection
arrives, all eight wake up, one accepts it, and seven get `EAGAIN`. Give two fixes.

<details>
<summary>Solution</summary>

1. **`EPOLLEXCLUSIVE`** on the listener (Linux 4.5+): the kernel wakes only one (or a few) of the waiting threads.
2. **`SO_REUSEPORT`:** each thread gets its **own** listening socket bound to the same port, and its own epoll set. The
   kernel load-balances incoming connections across the sockets by hashing, with no shared wake-ups (nginx's `reuseport`).
3. **One acceptor thread** that hands accepted sockets to worker loops (through a queue plus an eventfd).
</details>

### M3. Why not epoll for files?

A Node.js program reads many files concurrently. Explain why epoll can't make regular file reads non-blocking, how libuv
deals with it, and how io_uring changes the picture.

<details>
<summary>Solution</summary>

A regular file is always reported as **ready** by `select`/`poll`/`epoll` (epoll actually refuses to add regular files:
`EPERM`). But a `read` of uncached data still blocks the thread while the disk works. There's no "data arrived" event for
files, because the data is already "there", on disk.

**libuv** runs file operations on a **thread pool** (4 threads by default, `UV_THREADPOOL_SIZE`): the event loop hands the
blocking `read` to a pool thread, and gets a completion when it's done. With many concurrent file reads, the small pool
becomes a bottleneck.

**io_uring** does file reads **asynchronously** in the kernel (completion-based), so one thread can have hundreds of file
reads in flight, without a pool. Newer runtimes (libuv has io_uring support, Tokio's tokio-uring, Glommio) use it for file
I/O.
</details>

---

## 🔴 Advanced

### A1. Echo server on io_uring

Rewrite the echo server with io_uring instead of epoll. Which operations do you submit, what do you put in `user_data`, and
how do multishot accept and provided buffer rings help?

<details>
<summary>Solution</summary>

- **Start:** submit `IORING_OP_ACCEPT` on the listener, with `user_data` = {type ACCEPT}.
- **On an accept completion:** `res` is the new fd. Submit `IORING_OP_RECV` on it (with a buffer, and `user_data` =
  {type RECV, fd, buffer index}), and re-submit the accept.
- **On a recv completion:** if `res > 0`, submit `IORING_OP_SEND` of those bytes (`user_data` = {SEND, fd, buffer}); if
  `res == 0`, submit `IORING_OP_CLOSE`.
- **On a send completion:** handle partial sends (re-submit the remainder), then submit the next recv.
- **Encoding `user_data`:** pack the operation type, the fd and the buffer index into 64 bits, or point to a
  per-connection struct.

**Multishot accept** (`IORING_ACCEPT_MULTISHOT`): one SQE keeps producing a CQE per new connection, so no re-submission.
**Provided buffer rings:** instead of dedicating a buffer to every pending recv (which wastes memory with 10,000 idle
connections), give the kernel a ring of buffers; each recv completion says which buffer it used (`IOSQE_BUFFER_SELECT`).
Combined with **multishot recv**, one SQE per connection receives indefinitely.

Everything happens with a handful of `io_uring_enter` calls per batch of completions: no readiness step, and no separate
`read`/`write` system calls.
</details>

### A2. When does io_uring not help?

Give three situations where switching from epoll (or plain blocking I/O) to io_uring gives little or no benefit, or isn't
appropriate.

<details>
<summary>Solution</summary>

1. **Low I/O rates:** at a few thousand operations per second, system-call overhead is negligible, and the complexity (and
   security exposure) isn't worth it.
2. **CPU-bound services:** if requests spend most of their time computing, faster I/O submission changes little.
3. **Sandboxed or multi-tenant environments:** io_uring is often disabled (container seccomp profiles,
   `kernel.io_uring_disabled`, Android and ChromeOS policy), because of its history of kernel vulnerabilities.
4. **Small socket workloads already served well by epoll**, where benchmarks show modest gains unless multishot and
   provided buffers are used carefully.
5. **Portability:** code must run on macOS/BSD/Windows (kqueue, IOCP) or old kernels.

Measure first: io_uring shines for high-IOPS storage, very high connection or packet counts, and mixed file + network
event loops.
</details>
