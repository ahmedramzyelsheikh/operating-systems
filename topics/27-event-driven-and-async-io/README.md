# 27 · Event-driven and asynchronous I/O

> A server with 10,000 connections can't afford a blocked thread per connection, and a storage engine doing a million
> I/Os per second can't afford a system call per I/O. This topic closes Part 5 with the I/O models that solve this:
> blocking I/O with threads, **non-blocking I/O with readiness notification** (`select`, `poll`, **`epoll`**, kqueue on BSD),
> the event-loop architecture of nginx, Node.js, Redis and Go's netpoller, and **completion-based asynchronous I/O** with
> **io_uring**, which shares submission and completion rings with the kernel to batch, chain and even avoid system calls.
> Practical: a single-threaded epoll echo server serving 64 concurrent clients (with far fewer wake-ups than messages),
> and io_uring driven with **raw system calls** (no liburing): 8 reads in one `io_uring_enter`, completions matched by
> `user_data`, batched no-ops, and errors returned as results.

---

## 1. The I/O models

| Model | How | Threads for N connections | Examples |
|---|---|---|---|
| **Blocking** | `read` sleeps until data arrives | N (one each) | Classic Apache prefork, simple servers |
| **Non-blocking + polling** | `read` returns `EAGAIN` if no data; retry later | 1, but busy-waiting | Rarely used alone |
| **Readiness notification** | Ask the kernel "which fds are ready?", then do non-blocking I/O on them | 1 per core | `select`, `poll`, `epoll`, kqueue: nginx, Redis, Node.js, Go |
| **Completion (async)** | Submit "read into this buffer"; get told when it's **done** | 1 per core | io_uring, Windows IOCP, POSIX AIO |

The distinction between the last two matters: with readiness, the kernel says "you can read now", and the program still
does the `read`. With completion, the kernel does the work and reports the result. Readiness doesn't work for regular
files, which are always "ready" (a read may still block on disk), which is why event loops pushed file I/O to thread
pools, until io_uring.

## 2. select, poll, epoll

| | `select` | `poll` | `epoll` |
|---|---|---|---|
| Interest set | Bitmaps, rebuilt every call | Array, passed every call | Kept **in the kernel** (`epoll_ctl` adds/removes) |
| Cost per wait | O(number of fds watched) | O(number watched) | O(number **ready**) |
| Limit | `FD_SETSIZE` (1024) | None | None |
| Portability | Everywhere | POSIX | Linux (kqueue on BSD/macOS, IOCP on Windows) |

```c
int ep = epoll_create1(0);
epoll_ctl(ep, EPOLL_CTL_ADD, listener, &(struct epoll_event){ .events = EPOLLIN, .data.fd = listener });
for (;;) {
    int n = epoll_wait(ep, events, 64, -1);         // sleep until something is ready
    for (int i = 0; i < n; i++) handle(events[i]);  // non-blocking accept/read/write until EAGAIN
}
```

* **Level-triggered** (default): `epoll_wait` keeps reporting an fd while it has data. Simple and forgiving.
* **Edge-triggered** (`EPOLLET`): reported only when the state changes (new data arrives). You **must** read until
  `EAGAIN`, or you'll never be told again. Fewer wake-ups, more care needed.
* **`EPOLLONESHOT`**: report once, then disable until re-armed: useful when several threads share one epoll set.
* **`EPOLLEXCLUSIVE`**: avoid waking every thread blocked on the same listener (thundering herd).

The practical's server is level-triggered but drains each socket and the accept queue on every wake-up: 64 clients ×
100 round trips were served by one thread in a couple of hundred wake-ups.

## 3. The event loop architecture

```mermaid
flowchart LR
  subgraph Loop["event loop (one thread per core)"]
    W[epoll_wait] --> D{ready fd?}
    D -- listener --> A[accept until EAGAIN, register]
    D -- client --> R[read until EAGAIN → parse → queue reply]
    D -- writable --> S[write pending reply until EAGAIN]
    D -- timer / eventfd --> T[timeouts, cross-thread wake-ups]
    A & R & S & T --> W
  end
```

Every handler must be **non-blocking**: one slow operation (a blocking disk read, a DNS lookup, a CPU-heavy request)
stalls every connection on that loop. Event-driven servers offload those to thread pools (Node.js's libuv pool, nginx's
thread pools for file I/O), and scale across cores with one loop per core (`SO_REUSEPORT` lets each loop have its own
listener).

Ousterhout's "Why Threads Are a Bad Idea" (1996) and von Behren et al.'s "Why Events Are a Bad Idea" (2003) frame the
debate. Modern answers combine both: async/await, Go's goroutines, and Java virtual threads give thread-like code on top
of an event loop (topic 07).

## 4. io_uring

io_uring (Jens Axboe, Linux 5.1, 2019) is a completion-based interface built around **two rings shared with the kernel**:

```mermaid
flowchart LR
  subgraph User["application"]
    P["fill SQEs<br/>(opcode, fd, buf, offset, user_data)"]
    C["reap CQEs<br/>(user_data, res)"]
  end
  P -- "tail++ (release)" --> SQ[["submission queue (mmap)"]]
  SQ -- "io_uring_enter(n) or SQPOLL thread" --> K[kernel: perform the I/O]
  K -- "tail++" --> CQ[["completion queue (mmap)"]]
  CQ --> C
```

* **Batching:** fill many submission entries (SQEs), then one `io_uring_enter` submits them all and can wait for
  completions in the same call. The practical submits **8 reads in one system call**.
* **Completions** (CQEs) carry the `user_data` you set (to match requests) and a `res` field: the byte count, or a
  **negative errno** (the practical's bad-fd read returns `-EBADF`). Completion order isn't submission order.
* **Many operations:** read/write (buffered or direct), `readv`, `fsync`, `accept`, `connect`, `send`/`recv`, `openat`,
  `statx`, `splice`, timeouts, `poll`, no-ops, and even `uring_cmd` passthrough to NVMe.
* **Linking:** `IOSQE_IO_LINK` chains SQEs (write, then fsync, then close).
* **Fewer system calls:** with `IORING_SETUP_SQPOLL`, a kernel thread polls the SQ, so submission needs no system call;
  with `IOPOLL`, completions of NVMe I/O are polled instead of interrupt-driven (topic 21).
* **Advanced features:** registered (pre-mapped) buffers and files, provided buffer rings, multishot accept/receive (one
  SQE, many completions), and zero-copy send and receive.

**Security:** io_uring's large kernel surface has had many vulnerabilities. Google disabled it on ChromeOS, Android apps
and its production servers in 2023, and Linux added `kernel.io_uring_disabled` to restrict it. Docker's default seccomp
profile blocks it. It's powerful, so it's worth weighing exposure in sandboxes and multi-tenant systems.

**liburing** wraps the raw setup (`io_uring_queue_init`, `io_uring_get_sqe`, `io_uring_prep_read`, `io_uring_submit`,
`io_uring_wait_cqe`). The practical's `uring.h` does the same in ~80 lines, to show there's no magic: `mmap` of two rings, a
release store to publish the SQ tail, and an acquire load to read the CQ tail (topic 13's SPSC ring, shared with the kernel).

## 5. Other mechanisms

* **POSIX AIO** (`aio_read`): glibc implements it with threads; Linux's native `io_submit` (libaio) works well only with
  `O_DIRECT`. Both are superseded by io_uring.
* **`eventfd`, `timerfd`, `signalfd`, `pidfd`**: turn wake-ups, timers, signals and process exits into file descriptors
  that epoll can watch (topics 05, 06, 09).
* **`sendfile`, `splice`**: zero-copy transfers between files, pipes and sockets.

## 6. Pitfalls

* **Blocking calls inside an event loop** (a synchronous file read, DNS, a mutex held by a slow thread).
* **Edge-triggered mode without draining** to `EAGAIN`: connections hang forever.
* **Ignoring partial writes**: a non-blocking `write` may send only part of the reply. Keep the rest and register for
  `EPOLLOUT`.
* **Starvation**: one very busy connection monopolising the loop. Limit work per wake-up.
* **io_uring CQ overflow**: if completions aren't reaped, the CQ fills (the kernel buffers overflow for a while, but
  don't rely on it).
* **Using io_uring buffers before completion**: the kernel writes into them asynchronously.

## 7. Check your understanding

1. Compare readiness notification and completion notification. Why doesn't epoll help with regular files?
2. Why is epoll O(ready) while select and poll are O(watched)?
3. What's the difference between level-triggered and edge-triggered epoll? What must an edge-triggered handler do?
4. Describe io_uring's two rings, and how one system call can submit many I/Os.
5. How are io_uring errors reported?
6. Why must an event loop never block, and how do real servers handle blocking work?

## 8. Practical

`practical/` (`make test`):

| File | Shows |
|---|---|
| `echo.h` | a non-blocking epoll event loop: drain accepts, drain reads, echo, close on EOF |
| `echoserver.c` | a runnable echo server (`bin/echoserver 9000`) |
| `uring.h` | io_uring from raw `io_uring_setup`/`mmap`/`io_uring_enter`: SQE allocation, release/acquire ring indices, reaping CQEs |
| `test_async.c` | 64 clients × 100 round trips on one server thread, with fewer wake-ups than messages; `EAGAIN` on a non-blocking read; 8 io_uring reads submitted by one call and matched by `user_data`; 32 batched no-ops; `-EBADF` as a completion result |

```bash
make -C topics/27-event-driven-and-async-io/practical test
topics/27-event-driven-and-async-io/practical/bin/echoserver 9000   # then: nc 127.0.0.1 9000
```

## References

* `man 7 epoll`, `man 2 select`, `man 2 poll`, `man 7 io_uring` (liburing), `man 2 io_uring_setup`, `man 2 io_uring_enter`.
* Jens Axboe, "Efficient IO with io_uring" (kernel.dk, 2019); "Lord of the io_uring" (unixism.net, 2020; predates
  multishot and buffer rings).
* Dan Kegel, "The C10K problem" (historical, still a good map of the models).
* John Ousterhout, "Why Threads Are A Bad Idea (for most purposes)" (USENIX 1996); Rob von Behren, Jeremy Condit & Eric
  Brewer, "Why Events Are A Bad Idea (for high-concurrency servers)" (HotOS 2003).
* Matt Welsh, David Culler & Eric Brewer, "SEDA: An Architecture for Well-Conditioned, Scalable Internet Services"
  (SOSP 2001).
* Google Security Blog, "Learnings from kCTF VRP's 42 Linux kernel exploits submissions" (2023, on io_uring).
