# 06 · Signals and the process lifecycle

> Signals are the kernel's way of interrupting a process asynchronously: Ctrl-C, a child that exited, a broken pipe, a
> segmentation fault, a timer. They're also one of the oldest and most error-prone corners of UNIX. This topic covers
> what signals are and where they come from, default actions, handlers with `sigaction`, masking and pending
> signals, why standard signals don't queue, how signals interrupt system calls (`EINTR`, `SA_RESTART`),
> async-signal safety, reaping children with `SIGCHLD`, the modern ways to turn signals into file descriptors
> (self-pipe, `signalfd`), and the job-control machinery (sessions, process groups, the controlling terminal).
> Practical: a test suite that demonstrates each rule, and a Ctrl-C-safe program that shuts down gracefully.

---

## 1. What a signal is

A signal is a small integer delivered to a process (or a specific thread). When it arrives, the process does one of
three things: the **default action**, **ignores** it, or runs a **handler** function, interrupting whatever it was doing.

| Signal | Number (x86) | Default | Typical source |
|---|---|---|---|
| `SIGINT` | 2 | Terminate | Ctrl-C (sent to the foreground process group) |
| `SIGQUIT` | 3 | Core dump | Ctrl-\ |
| `SIGKILL` | 9 | Terminate (**can't be caught or ignored**) | `kill -9`, the OOM killer |
| `SIGSEGV` | 11 | Core dump | Invalid memory access |
| `SIGPIPE` | 13 | Terminate | Writing to a pipe or socket with no reader |
| `SIGALRM` | 14 | Terminate | `alarm()`, `setitimer()` |
| `SIGTERM` | 15 | Terminate | `kill`, systemd, Kubernetes: "please shut down" |
| `SIGCHLD` | 17 | Ignore | A child stopped or exited |
| `SIGSTOP` | 19 | Stop (**can't be caught**) | `kill -STOP`, debuggers |
| `SIGTSTP` | 20 | Stop | Ctrl-Z |
| `SIGCONT` | 18 | Continue | `fg`, `bg`, `kill -CONT` |
| `SIGUSR1`, `SIGUSR2` | 10, 12 | Terminate | Application-defined (log rotation, reload) |
| `SIGRTMIN`…`SIGRTMAX` | 34–64 | Terminate | Real-time signals: queued, carry data |

Sources: the **kernel** (faults, child events, timers, terminal), **other processes** (`kill`, `sigqueue`), or the
process itself (`raise`, `abort`).

## 2. Delivery: generate, pend, deliver

```mermaid
stateDiagram-v2
  [*] --> Generated: kill() / fault / timer
  Generated --> Pending: bit set in the pending set
  Pending --> Pending: blocked (sigprocmask)
  Pending --> Delivered: unblocked and the task returns to user space
  Delivered --> Default: action SIG_DFL
  Delivered --> Ignored: action SIG_IGN
  Delivered --> Handler: user handler runs on a signal frame, then sigreturn
```

* Each task has a **pending set** and a **blocked mask**. A blocked signal stays pending until it's unblocked.
* **Standard signals don't queue:** the pending set is a bitmap, so five `SIGUSR1`s sent while it's blocked produce
  one delivery. **Real-time signals** (`SIGRTMIN+n`) queue, in order, and can carry a value (`sigqueue`). The practical
  shows both.
* Delivery happens when the task is about to **return to user space** (after a system call, an interrupt, or being
  scheduled). The kernel builds a **signal frame** on the user stack, saving the interrupted registers, and "returns"
  into the handler. When the handler returns, it lands in a trampoline that calls `rt_sigreturn`, and the kernel
  restores the saved registers.

## 3. Handlers: use sigaction

```c
struct sigaction sa = {0};
sa.sa_handler = on_sigterm;
sigemptyset(&sa.sa_mask);           // extra signals to block while the handler runs
sa.sa_flags = SA_RESTART;           // restart interrupted system calls where possible
sigaction(SIGTERM, &sa, NULL);
```

Avoid `signal()`: its semantics differ between systems (whether the handler resets to default after one delivery).
Useful flags are `SA_RESTART`, `SA_SIGINFO` (the handler gets a `siginfo_t` with the sender's PID, the faulting
address and so on), `SA_NOCLDSTOP` and `SA_ONSTACK` (run on an alternate stack, needed to handle stack overflows).

### Async-signal safety

A handler can run between **any** two instructions of the main program, including inside `malloc`, while it holds a
lock. If the handler calls `malloc` too, it deadlocks or corrupts the heap. A handler may only call
**async-signal-safe** functions (`man 7 signal-safety`): `write`, `_exit`, `kill`, `waitpid`, `sem_post` and a few dozen
others. Not `printf`, `malloc`, `free`, or anything that takes a lock.

**The safe pattern:** the handler sets a `volatile sig_atomic_t` flag (or writes a byte to a pipe), and the main loop
does the real work. The practical's `ctrlc.c` does exactly this.

## 4. Signals and system calls: EINTR

If a signal arrives while a thread is blocked in a system call (`read` on an empty pipe, `accept`, `sleep`) and a
handler runs:

* **Without `SA_RESTART`**, the call fails with `errno = EINTR`, and the program must retry it.
* **With `SA_RESTART`**, the kernel restarts the call transparently for most calls (`read`, `write`, `wait`). Some never
  restart (`poll`, `select`, `epoll_wait`, `nanosleep`, socket calls with timeouts): they always return `EINTR`.

The practical demonstrates both with a `read` interrupted by `SIGALRM`.

## 5. Children: SIGCHLD and reaping

When a child exits, the parent gets `SIGCHLD`. Because standard signals coalesce, **one** `SIGCHLD` may represent
**many** exited children, so a reaper must loop:

```c
static void on_sigchld(int sig) {
    int saved = errno;                       // don't clobber the main program's errno
    while (waitpid(-1, NULL, WNOHANG) > 0) {}
    errno = saved;
}
```

The practical forks 20 children that exit almost simultaneously, and checks that all 20 are reaped. Alternatives:
set `SIGCHLD` to `SIG_IGN` (children are reaped automatically, but you lose their exit statuses), or use pidfds with
epoll (topic 05).

## 6. Signals as file descriptors

Event-driven programs (topic 27) want everything in one `epoll` loop:

* **The self-pipe trick:** the handler writes one byte to a non-blocking pipe, and the loop polls the read end. It's
  portable to any UNIX.
* **`signalfd`** (Linux): block the signals, then `read` them from a descriptor as `struct signalfd_siginfo` (signal
  number, sender PID, and so on). No handler runs at all, so there are no async-safety problems.
* **`sigwaitinfo`** in a dedicated thread, for multi-threaded programs.

## 7. Signals and threads

Process-directed signals (from `kill`) are delivered to **one** thread that doesn't block them. Thread-directed
signals (`pthread_kill`, synchronous faults such as SIGSEGV) go to a specific thread. The usual design: block all
asynchronous signals in every thread (set the mask before creating threads; it's inherited), and handle them in one
dedicated thread with `sigwaitinfo` or `signalfd`.

## 8. Sessions, process groups and job control

```mermaid
flowchart TB
  T[/dev/pts/0 — controlling terminal/] --- S
  subgraph S["Session (leader: bash, pid 100)"]
    G1["Foreground group 200:<br/>sort | uniq"]
    G2["Background group 300:<br/>make &"]
    B[bash, group 100]
  end
  T -- Ctrl-C → SIGINT --> G1
  T -- Ctrl-Z → SIGTSTP --> G1
```

* A **process group** is a pipeline (a job). The shell puts each job in its own group (`setpgid`).
* A **session** is a login, containing the shell and all its jobs. A session leader (`setsid`) can acquire a
  **controlling terminal**.
* The terminal driver sends keyboard signals (`SIGINT`, `SIGQUIT`, `SIGTSTP`) to the **foreground group** only.
  Background jobs that read from the terminal get `SIGTTIN` and stop.
* When the terminal hangs up, `SIGHUP` goes to the session. That's why `nohup` and daemons (`setsid`, a double fork)
  exist.

## 9. exec and signals

Across `execve`, handled signals are reset to their default action (the handler's code no longer exists), ignored
signals **stay ignored**, and the blocked mask and pending signals are preserved. A program started with `SIGPIPE`
ignored inherits that, which surprises some programs. The practical checks both rules.

## 10. Pitfalls

* Calling **`printf` or `malloc` in a handler**.
* **Not looping** in a `SIGCHLD` handler (lost children become zombies).
* Clobbering **`errno`** in a handler.
* Ignoring **`EINTR`** on calls that don't restart (`poll`, `epoll_wait`).
* Not ignoring or handling **`SIGPIPE`** in network servers: one client disconnect kills the server. Use
  `signal(SIGPIPE, SIG_IGN)` and check `EPIPE`, or `MSG_NOSIGNAL` on `send`.
* Using signals for **inter-process communication of data**: they carry almost nothing, and coalesce.
* **Race conditions** between checking a flag and blocking (fix: `sigsuspend`, `pselect`/`ppoll`, or `signalfd`).

## 11. Check your understanding

1. What happens to five `SIGUSR1`s sent while the signal is blocked? And five `SIGRTMIN`s?
2. Why may a handler only call async-signal-safe functions? Give a concrete failure.
3. What's the difference between `EINTR` and `SA_RESTART`? Which calls never restart?
4. Why must a `SIGCHLD` handler loop with `WNOHANG`?
5. What happens to handled and ignored signals across `exec`?
6. Who receives the `SIGINT` when you press Ctrl-C in a shell running `sort | uniq`?

## 12. Practical

`practical/` (`make test`):

| File | Shows |
|---|---|
| `ctrlc.c` | graceful shutdown: the handler sets a flag and uses only `write`; a second Ctrl-C forces exit |
| `test_signals.c` | pending while blocked; 5 standard signals → 1 delivery, 5 real-time → 5; `EINTR` vs `SA_RESTART`; reaping 20 children; self-pipe; `signalfd` with the sender's PID; SIGKILL can't be caught; exec resets handled but keeps ignored |

```bash
make -C topics/06-signals-and-process-lifecycle/practical test
topics/06-signals-and-process-lifecycle/practical/bin/ctrlc     # then press Ctrl-C
```

## References

* `man 7 signal`, `man 7 signal-safety`, `man 2 sigaction`, `man 2 signalfd`, `man 7 credentials` (sessions), `man 7 pid_namespaces`.
* Michael Kerrisk, *The Linux Programming Interface*, ch. 20–22 (signals), ch. 34 (process groups, sessions, job
  control).
* W. Richard Stevens & Stephen Rago, *Advanced Programming in the UNIX Environment*, 3rd ed., ch. 9–10.
* LWN: "The return of the self-pipe" and coverage of `signalfd` (2007) and pidfds (2019).
* The GNU C Library manual, "Signal Handling" and "Job Control" (the implementation of a job-control shell).
