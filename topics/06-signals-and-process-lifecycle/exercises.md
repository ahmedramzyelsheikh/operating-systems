# 06 · Exercises — Signals and the process lifecycle

---

## 🟢 Basic

### B1. Default actions

What happens by default when a process receives: (a) SIGTERM; (b) SIGCHLD; (c) SIGSEGV; (d) SIGTSTP; (e) SIGPIPE;
(f) SIGWINCH?

<details>
<summary>Solution</summary>

(a) Terminates. (b) Ignored. (c) Terminates with a core dump. (d) Stops (suspends) the process. (e) Terminates, which is
why a server killed by a client disconnect is a classic bug. (f) Ignored (it signals a terminal size change).
</details>

### B2. kill -9 or kill?

Kubernetes sends SIGTERM, waits 30 s, then sends SIGKILL. Why this order, and what should the program do on SIGTERM?

<details>
<summary>Solution</summary>

SIGTERM can be **caught**, so the program can shut down gracefully: stop accepting new work, finish or hand off
in-flight requests, flush buffers, commit offsets, close connections, and exit 0. SIGKILL can't be caught, and is the
guarantee that the process really goes away if it doesn't exit in time.

On SIGTERM, set a flag (or use signalfd), let the main loop drain, and exit well before the grace period ends.
</details>

### B3. Spot the bug

```c
void handler(int s) { printf("got %d\n", s); free(global_buffer); global_buffer = NULL; }
```

<details>
<summary>Solution</summary>

`printf` and `free` aren't async-signal-safe. If the signal arrives while the main program is inside `malloc`, `free`
or `printf` (holding the heap or stdio lock), the handler deadlocks or corrupts the heap's data structures.
`global_buffer` may also be in use by the interrupted code (a use-after-free).

**Fix:** the handler sets `volatile sig_atomic_t stop = 1;` (or writes a byte to a self-pipe), and the main loop does
the printing and freeing.
</details>

---

## 🟡 Medium

### M1. The lost wake-up

```c
while (!got_signal)
    pause();
```

Why can this hang forever, even though the signal was sent? Fix it.

<details>
<summary>Solution</summary>

The race: the signal arrives **after** the `!got_signal` check, but **before** `pause()` starts. The handler runs and
sets the flag, and then `pause()` waits for **another** signal that never comes.

**Fix:** block the signal, check the flag, and atomically unblock-and-wait with `sigsuspend`:

```c
sigset_t block, old;
sigemptyset(&block); sigaddset(&block, SIGUSR1);
sigprocmask(SIG_BLOCK, &block, &old);
while (!got_signal)
    sigsuspend(&old);        // atomically restores the old mask and waits
sigprocmask(SIG_SETMASK, &old, NULL);
```

Alternatives: `signalfd` with a blocking `read`, or `ppoll`/`pselect` with a mask.
</details>

### M2. EINTR in an event loop

A server's `epoll_wait` loop exits with "Interrupted system call" whenever a log-rotation SIGHUP arrives, even though
the handler was installed with `SA_RESTART`. Why, and what's the fix?

<details>
<summary>Solution</summary>

`epoll_wait` (like `poll`, `select` and `nanosleep`) is **never restarted** after a handler runs, whatever the
`SA_RESTART` flag says. It always returns −1 with `EINTR`.

**Fix:** treat `EINTR` as "loop again" (`if (n < 0 && errno == EINTR) continue;`). Better: handle SIGHUP with
`signalfd` inside the same epoll set, so there's no handler and no `EINTR`, and the reload happens in the loop with
normal code.
</details>

### M3. Daemonize

Explain each step of the classic daemonization sequence: `fork` → parent exits → `setsid` → `fork` again → `chdir("/")`
→ `umask(0)` → close or redirect file descriptors 0–2. Why is most of it unnecessary under systemd?

<details>
<summary>Solution</summary>

1. **`fork` + the parent exits:** the shell thinks the command finished, and the child is guaranteed not to be a
   process group leader (required for `setsid`).
2. **`setsid`:** new session, no controlling terminal, so no SIGHUP when the terminal closes, and no terminal signals.
3. **Second `fork`:** the session leader exits, so the daemon can never reacquire a controlling terminal by opening
   one.
4. **`chdir("/")`:** don't keep a file system busy (which would block unmounting).
5. **`umask(0)`:** don't inherit a restrictive mask; set file modes explicitly.
6. **fds 0–2 → `/dev/null`** (or a log file): stray reads and writes don't hit a closed terminal or a reused fd.

**Under systemd,** the service manager starts the program in the background, in its own cgroup and session, with
stdout and stderr connected to the journal. So a "new-style daemon" should just run in the foreground (`Type=simple`
or `Type=notify`) and log to stdout. Double-forking actually confuses supervision unless the service uses
`Type=forking` with a PID file.
</details>

---

## 🔴 Advanced

### A1. Handling SIGSEGV

Some programs (JVMs, garbage collectors, sandboxes) handle SIGSEGV on purpose and continue running. How is that
possible? What does the handler need (`SA_SIGINFO`, `SA_ONSTACK`), and what can it legitimately do?

<details>
<summary>Solution</summary>

A SIGSEGV from a faulting instruction is **synchronous and restartable**. If the handler fixes the cause and returns,
the kernel restores the saved context, and the faulting instruction runs again.

**Uses:**

- The JVM turns null-pointer dereferences into `NullPointerException`s: it inspects the faulting PC in the
  `ucontext_t`, and rewrites the context to jump to an exception path.
- Garbage collectors and distributed shared memory: they protect pages with `mprotect`, catch the write fault, record
  the dirty page, unprotect it, and return.
- Guard pages for stack-overflow detection.

**Needed:**

- `SA_SIGINFO`, to get `si_addr` (the faulting address) and the `ucontext_t` (the registers).
- `SA_ONSTACK` with a `sigaltstack`, because a stack overflow leaves no stack to run the handler on.
- Async-signal-safe code only (`mprotect` is in practice safe here).

**Don't** "recover" from a genuine memory corruption bug: log via `write`, then `_exit`, or re-raise with the default
action to get a core dump.
</details>

### A2. A job-control shell

Extend msh (topic 05) with job control: `cmd &` runs in the background, Ctrl-Z stops the foreground job, and `fg`/`bg`
resume it. List the system calls and signals involved, and the order in which the shell must do things.

<details>
<summary>Solution</summary>

**Setup:** the shell makes itself a process group leader, takes the terminal (`tcsetpgrp(0, getpgrp())`), and ignores
SIGINT, SIGQUIT, SIGTSTP, SIGTTIN and SIGTTOU itself.

**Starting a job:**

- For each child: `setpgid(0, pgid)`. Call it **in both the child and the parent**, to avoid a race over which runs
  first. Then reset those signals to `SIG_DFL` in the child before `exec`.
- **Foreground job:** `tcsetpgrp(0, pgid)` gives the job the terminal. `waitpid(-pgid, &st, WUNTRACED)` returns when
  the job exits or stops. Then the shell takes the terminal back with `tcsetpgrp(0, shell_pgid)`.
- **Background job (`&`):** don't give it the terminal, and don't wait; record it in the job table.

**Ctrl-Z:** the terminal sends SIGTSTP to the foreground group. The children stop, `waitpid` with `WUNTRACED` reports
`WIFSTOPPED`, and the shell marks the job as Stopped and takes the terminal back.

**`fg %1`:** `tcsetpgrp` to the job's group, `kill(-pgid, SIGCONT)`, then wait as for a foreground job. **`bg %1`:**
`kill(-pgid, SIGCONT)` without giving it the terminal.

**Background notification:** a SIGCHLD handler (or `waitpid(-1, WNOHANG | WUNTRACED)` before each prompt) updates the
job table, and prints "Done" when a job finishes.

The glibc manual's "Implementing a Job Control Shell" chapter walks through this exact code.
</details>
