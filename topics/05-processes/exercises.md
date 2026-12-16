# 05 · Exercises — Processes

---

## 🟢 Basic

### B1. How many lines?

```c
int main(void) {
    fork();
    fork();
    printf("hi\n");
}
```

How many times is "hi" printed? And with `fork(); fork(); fork();`?

<details>
<summary>Solution</summary>

Each `fork` doubles the number of processes: 2 forks give 2² = **4** processes, so "hi" is printed **4** times. With 3
forks, it's **8**. (To a terminal; with output to a file and no newline, buffering could change what you see.)
</details>

### B2. What's printed?

```c
int x = 5;
if (fork() == 0) { x += 10; printf("child %d\n", x); exit(0); }
wait(NULL);
printf("parent %d\n", x);
```

<details>
<summary>Solution</summary>

`child 15`, then `parent 5`. The child modifies its own **copy** of `x`. The `wait` guarantees the child's line comes
first.
</details>

### B3. Read the status

`waitpid` returned a status for which `WIFSIGNALED` is true and `WTERMSIG` is 11. What happened, and what does a shell
print as `$?`?

<details>
<summary>Solution</summary>

The child was killed by **SIGSEGV** (signal 11): a segmentation fault, i.e. an invalid memory access. The shell
reports `$?` = 128 + 11 = **139** (and bash prints "Segmentation fault (core dumped)" if a core was written).
</details>

---

## 🟡 Medium

### M1. Add `&&` and `||` to msh

Extend `shell_run` to support `cmd1 && cmd2` (run cmd2 only if cmd1 succeeded) and `cmd1 || cmd2`. Where does this fit
in the parser, and what is the status of the whole line?

<details>
<summary>Solution</summary>

**Parse a level above pipelines:** split the token list on `&&` and `||` into a sequence of pipelines with
connectors. Run the first pipeline. Then, for each connector: with `&&`, run the next only if the last status was 0;
with `||`, run it only if the status was non-zero. Skip pipelines whose condition fails, but keep evaluating the
following connectors with the last status that was actually produced.

**The line's status** is that of the last pipeline that ran. For example, `false && echo x` has status 1, and
`false || echo y` has status 0.

The tokenizer needs `&&` and `||` as operators, checked before the single `|`.
</details>

### M2. The hanging pipeline

Someone "simplifies" msh by removing the loop that closes pipe descriptors in the parent. `echo hi | cat` still works,
but `seq 1000000 | head -1` hangs. Explain both behaviours.

<details>
<summary>Solution</summary>

`echo hi | cat`: `cat` reads "hi", then waits for EOF. EOF requires **every** write end of the pipe to be closed: echo's
copy closes when echo exits, but the **parent shell still holds one**, so `cat` blocks forever. (If it seemed to work,
it's because the test didn't wait for `cat` to finish. In msh it would hang in `waitpid`.)

`seq | head -1`: `head` exits after one line, closing its read end. But the parent shell still holds a **read end**,
so `seq` never gets SIGPIPE/EPIPE. It fills the 64 KiB pipe buffer and blocks forever in `write`.

Both are fixed by closing every pipe fd in the parent right after forking. `O_CLOEXEC` covers the children's
unwanted copies across `exec`.
</details>

### M3. fork in a threaded program

A multithreaded server calls `fork()` to run a helper script, and the child sometimes hangs in `malloc` before `exec`.
Explain, and give two fixes.

<details>
<summary>Solution</summary>

`fork` copies only the **calling thread**. If another thread was holding the malloc arena lock (or any lock: stdio,
a logging mutex) at the moment of `fork`, the child inherits the locked lock, and nobody exists in the child to
release it. The child's `malloc` deadlocks.

**Fixes:**

1. Between `fork` and `exec`, call only **async-signal-safe** functions (`dup2`, `close`, `execve`, `_exit`). Prepare
   everything (argv arrays, paths) **before** forking.
2. Use **`posix_spawn`** (or `vfork` + `exec`), which is designed for this: no user code runs in the child.
3. `pthread_atfork` handlers can acquire and release locks around `fork`, but they're fragile for libraries you don't
   control.
</details>

---

## 🔴 Advanced

### A1. Measure fork

Write a benchmark that times `fork()` + `_exit` + `waitpid` for parent processes with 10 MB, 1 GB and 8 GB of touched
memory, and compare it with `posix_spawn` of `/bin/true`. Predict the results before running.

<details>
<summary>Solution</summary>

**Prediction:** `fork`'s cost grows with the parent's **mapped and touched memory**, not because pages are copied
(copy-on-write avoids that), but because the kernel must **copy the page tables** and mark every PTE read-only (and
later handle COW faults if the parent writes). With 4 KiB pages, 8 GB means ~2 million PTEs, so expect tens of
milliseconds. A 10 MB process forks in tens of microseconds.

`posix_spawn` uses `CLONE_VM | CLONE_VFORK`: no page-table copy, so it's flat (~100–300 µs including `exec` of
`/bin/true`, which is dominated by `exec` and the dynamic loader) regardless of the parent's size.

**Lessons:** big services (JVMs, databases, Redis's BGSAVE) feel `fork` latency. Huge pages reduce the number of PTEs.
For spawning helpers, use `posix_spawn`.
</details>

### A2. pidfds

PID reuse makes `kill(pid, SIGTERM)` racy: the process may have exited, and the PID been reused, between learning the
PID and signalling it. Design a process supervisor (restart a child when it dies, stop it on request) that has no such
race, using Linux pidfds.

<details>
<summary>Solution</summary>

- Create the child with `clone3` and `CLONE_PIDFD` (or `pidfd_open(pid)` right after `fork`, which is race-free only if
  you haven't reaped the child yet, because an unreaped zombie keeps its PID).
- Keep the **pidfd**, not the PID. A pidfd refers to that exact process forever, even after its PID is reused.
- **Wait:** add the pidfd to `epoll`. It becomes readable when the process exits. Then call
  `waitid(P_PIDFD, pidfd, &info, WEXITED)` to reap it, and get the status.
- **Stop:** `pidfd_send_signal(pidfd, SIGTERM, NULL, 0)` signals exactly that process, or fails with `ESRCH` if it's
  gone. There's no race with reuse.
- **Restart:** after reaping, apply a backoff policy (topic 23 of the microservices repo), spawn a new child, and get a
  new pidfd.

systemd and modern container runtimes use pidfds for exactly this reason.
</details>
