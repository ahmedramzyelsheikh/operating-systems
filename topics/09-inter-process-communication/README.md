# 09 · Inter-process communication

> Processes are isolated by design (topic 05), so cooperating processes need explicit channels to exchange data and
> coordinate. Linux offers many, each with different semantics: **pipes** and **FIFOs** (byte streams), **UNIX domain
> sockets** (streams, datagrams, credentials and even open file descriptors), **shared memory** (fastest, but you bring
> your own synchronization), **message queues** (discrete, prioritised messages), **signals** (topic 06), and
> event-oriented descriptors (`eventfd`, `pidfd`). This topic compares them, explains their guarantees (capacity,
> atomicity, ordering, blocking), and shows how real systems choose.
> Practical: tests of pipe capacity and write atomicity under four concurrent writers, a FIFO, a shared-memory ring
> buffer with process-shared semaphores, message-queue priorities, passing an open file descriptor and reading the
> peer's credentials over a UNIX socket, plus a round-trip latency benchmark.

---

## 1. The menu

| Mechanism | Shape | Between | Kernel copies data? | Notes |
|---|---|---|---|---|
| **Pipe** | Unidirectional byte stream | Related processes (inherited fds) | Yes (in and out) | 64 KiB buffer; `\|` in the shell |
| **FIFO** (named pipe) | Byte stream with a file system name | Any processes | Yes | `mkfifo` |
| **UNIX domain socket** | Stream, datagram or seqpacket; bidirectional | Any (by path or abstract name) | Yes | fd passing, credentials; used by D-Bus, Docker, systemd, X11/Wayland |
| **Shared memory** | A region mapped into both address spaces | Any (by name, or inherited) | **No**: zero-copy | Needs synchronization; the fastest |
| **POSIX message queue** | Discrete messages with priorities | Any (by name) | Yes | `/dev/mqueue`; `mq_notify` |
| **System V IPC** | Shared memory, semaphores, message queues | Any (by key) | — | Older API, still used (PostgreSQL's shared memory historically) |
| **Signals** | A number (+ a value for RT signals) | Any (by PID) | — | Notification only (topic 06) |
| **eventfd** | A 64-bit counter as an fd | Threads or related processes | — | Lightweight wake-ups, pairs with epoll |
| **TCP/UDP sockets** | Streams or datagrams | Across machines too | Yes | Topic 31 |

## 2. Pipes

```mermaid
flowchart LR
  W["writer: write(fd[1])"] --> B[["kernel pipe buffer<br/>16 pages = 64 KiB"]] --> R["reader: read(fd[0])"]
```

* **Capacity:** 64 KiB by default (adjustable with `fcntl(F_SETPIPE_SZ)` up to `/proc/sys/fs/pipe-max-size`). A
  writer to a full pipe blocks (or gets `EAGAIN` if non-blocking). The practical measures it.
* **Atomicity:** writes of up to `PIPE_BUF` bytes (4096 on Linux) are atomic: they're never interleaved with other
  writers' data. Larger writes may be split. The practical runs four writers of 512-byte records, and checks that no
  record is torn.
* **EOF and SIGPIPE:** a reader sees EOF (`read` returns 0) when **all** write ends are closed. A writer with no readers
  gets `SIGPIPE`/`EPIPE`. That's why closing unused ends matters (topic 05).
* **Zero-copy:** `splice`/`tee`/`vmsplice` move data between pipes and files or sockets without copying through user
  space.

## 3. UNIX domain sockets

Like TCP sockets, but local: no network stack, no checksums. Three types: `SOCK_STREAM` (a byte stream),
`SOCK_DGRAM` (reliable and ordered locally, unlike UDP), and `SOCK_SEQPACKET` (ordered messages with boundaries).
Two unique features:

* **Passing file descriptors** (`SCM_RIGHTS`): the kernel installs a duplicate of the sender's open file in the
  receiver's descriptor table. The receiver gets access to a file it could never have opened itself. This is how
  privilege-separated daemons work: a privileged helper opens the file or socket, and passes it to an unprivileged
  worker. In the practical, the file is even unlinked after the descriptor arrives, and remains readable.
* **Credentials:** `SO_PEERCRED` returns the peer's PID, UID and GID, as verified by the kernel. systemd, D-Bus and
  Docker use this for authorization.

## 4. Shared memory

The fastest IPC: after setup, data moves with ordinary loads and stores, with no system call and no copy.

```c
int fd = shm_open("/name", O_CREAT | O_RDWR, 0600);   // an object in /dev/shm (tmpfs)
ftruncate(fd, size);
void *p = mmap(NULL, size, PROT_READ | PROT_WRITE, MAP_SHARED, fd, 0);
```

Alternatives: `mmap(MAP_SHARED | MAP_ANONYMOUS)` before `fork` (unnamed, for related processes), `memfd_create` (an
anonymous file you can pass with `SCM_RIGHTS`), or `MAP_SHARED` on a regular file (topic 19).

**You bring your own synchronization.** The practical uses the classic bounded buffer with three **process-shared
POSIX semaphores** placed inside the shared region (`sem_init(&s, 1, n)`). Process-shared mutexes and condition
variables (`PTHREAD_PROCESS_SHARED`) or futexes on the shared memory work too (topics 10–11). The hard parts:

* **A crashed process holding a lock** blocks everyone (use robust mutexes, `PTHREAD_MUTEX_ROBUST`).
* **Memory ordering** for lock-free designs (topic 13).
* **Pointers** inside shared memory are meaningless if the region is mapped at different addresses: use offsets.

## 5. Message queues

POSIX message queues (`mq_open`, `mq_send`, `mq_receive`) keep message boundaries, deliver the **highest priority
first** (the practical sends priorities 1, 9 and 5 and receives "high", "mid", "low"), and can notify a process when a
message arrives (`mq_notify`). On Linux a queue descriptor is a real file descriptor, so it works with `epoll`. Limits
are in `/proc/sys/fs/mqueue/`.

## 6. Performance

The practical's `pingpong` measures round trips (one byte there and back), which are dominated by **wake-ups and
context switches**, not by copying:

```text
pipe pair round trip:          ~5–30 µs (depends heavily on the machine, VM and CPU placement)
UNIX socketpair round trip:    similar
```

For throughput, larger messages amortise the per-call cost. For the lowest latency, shared memory with spinning (busy
polling) avoids sleeping entirely, at the cost of a busy CPU: that's what trading systems and DPDK do.

## 7. Choosing

| Need | Choose |
|---|---|
| Connect a pipeline of tools | Pipes |
| A local client/server protocol | UNIX domain stream sockets (or gRPC over UNIX sockets) |
| Hand an open file, socket or device to another process | UNIX sockets with `SCM_RIGHTS` |
| Authenticate a local client | `SO_PEERCRED` |
| Bulk data between cooperating processes, lowest overhead | Shared memory + a ring buffer |
| Prioritised discrete messages | POSIX message queues |
| Wake another thread or process | `eventfd`, futexes, or a pipe |
| Across machines | TCP/UDP, or a messaging system |

## 8. Pitfalls

* **Leaking pipe ends** (hangs at EOF), and ignoring `SIGPIPE`.
* **Assuming atomicity above `PIPE_BUF`**, or on streams sockets (they have no message boundaries: one `send` can
  arrive as several `recv`s).
* **Stale names:** a crashed program leaves `/dev/shm/name`, `/dev/mqueue/name` or a socket file behind. Unlink at
  start-up, or use abstract UNIX sockets (names starting with `\0`) and `memfd`.
* **Shared memory without memory barriers or locks.**
* **Trusting data from the other side**: another process may be malicious; validate it like network input.
* **Race conditions on names** (create with `O_EXCL`).

## 9. Check your understanding

1. When does a pipe reader see EOF? What happens to a writer when there are no readers?
2. What does `PIPE_BUF` guarantee, and what doesn't it?
3. How does file descriptor passing work, and why is it useful for privilege separation?
4. Why is shared memory the fastest IPC, and what does it make your problem?
5. Why are pipe round trips measured in microseconds when copying one byte takes nanoseconds?
6. Which mechanism would you use for a local daemon's client API, and why?

## 10. Practical

`practical/` (`make test`):

| File | Shows |
|---|---|
| `shmring.h` | a bounded ring buffer in shared memory, synchronized with three process-shared semaphores |
| `pingpong.c` | round-trip latency over a pipe pair and over a UNIX socketpair |
| `test_ipc.c` | pipe capacity (`EAGAIN` at `F_GETPIPE_SZ`); 4 writers × 2000 records, none torn; a FIFO; 200,000 values in order through the shared ring; message-queue priorities; an open descriptor passed with `SCM_RIGHTS` (readable after unlink); `SO_PEERCRED` |

```bash
make -C topics/09-inter-process-communication/practical test
topics/09-inter-process-communication/practical/bin/pingpong
```

## References

* `man 7 pipe`, `man 7 fifo`, `man 7 unix`, `man 7 shm_overview`, `man 7 mq_overview`, `man 7 sem_overview`,
  `man 2 eventfd`, `man 2 memfd_create`, `man 3 cmsg`.
* Michael Kerrisk, *The Linux Programming Interface*, ch. 43–57 (IPC: pipes, System V and POSIX IPC, sockets).
* W. Richard Stevens, *UNIX Network Programming, Volume 2: Interprocess Communications* (1999).
* OSTEP's concurrency chapters (for the bounded buffer); Allen Downey, *The Little Book of Semaphores* (free).
* LWN: "The pidfd API" and coverage of `memfd_create` and file sealing.
