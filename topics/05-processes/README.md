# 05 · Processes

> A **process** is a running program: an address space, one or more threads of execution, and a set of resources
> (open files, credentials, signal handlers, a current directory), all identified by a PID. It's the OS's main
> abstraction for virtualizing the CPU. This topic covers what the kernel keeps for each process, how processes are
> created on UNIX (`fork` + `exec`, and why that odd split won), how they end (`exit`, `wait`, exit statuses), the
> process tree, and the alternatives (`vfork`, `posix_spawn`, `clone`).
> Practical: a small but real shell (`msh`) with pipelines, redirections and builtins, plus tests that check `fork`'s
> copy semantics, `exec`'s preserved PID and descriptors, wait statuses and orphan adoption.

---

## 1. What a process is

| Part | Contents | Where on Linux |
|---|---|---|
| Address space | Code, data, heap, stacks, memory mappings | `mm_struct`; `/proc/<pid>/maps` (topic 15) |
| Execution state | Registers, program counter, stack pointer (per thread) | `task_struct`, `pt_regs`, saved on the kernel stack |
| Scheduling | State, priority, CPU affinity, accounting | `task_struct`, `/proc/<pid>/sched` |
| Resources | File descriptor table, current directory, root, umask | `files_struct`, `fs_struct` |
| Identity | PID, parent, credentials (UID/GID), session, process group | `task_struct`, `cred` |
| Signals | Handlers, pending and blocked signals | `sighand_struct`, `signal_struct` (topic 06) |

In Linux, the kernel's unit is the **task** (`struct task_struct`). A process is a group of tasks (threads) that share
an address space and other resources (topic 07). The PCB (process control block) of textbooks is the `task_struct`.

## 2. The process API

| Call | Does |
|---|---|
| `fork()` | Creates a child that's a copy of the caller; returns the child's PID in the parent and 0 in the child |
| `execve(path, argv, envp)` | Replaces the current program with a new one, keeping the PID and open descriptors (except `O_CLOEXEC` ones) |
| `exit(status)` / `_exit(status)` | Ends the process (`exit` runs `atexit` handlers and flushes stdio; `_exit` doesn't) |
| `waitpid(pid, &status, options)` | Waits for a child to change state, and collects its exit status |
| `getpid()`, `getppid()` | Own PID and the parent's |
| `kill(pid, sig)` | Sends a signal (topic 06) |

```mermaid
sequenceDiagram
  participant Sh as Shell (pid 100)
  participant C as Child (pid 101)
  Sh->>Sh: fork()
  Sh-->>C: copy of the shell (copy-on-write)
  Note over Sh: fork returned 101
  Note over C: fork returned 0
  C->>C: dup2/redirect, then execvp("ls")
  Note over C: same pid 101, now running ls
  Sh->>Sh: waitpid(101, &st, 0) ... blocks
  C->>C: exit(0)
  Note over C: zombie until reaped
  Sh->>Sh: waitpid returns; WEXITSTATUS(st) == 0
```

**Why fork + exec instead of one "spawn" call?** Between the two, the child runs ordinary code as itself, so it can
set up the new program's environment with the normal system calls: redirect file descriptors (`dup2`), change
directory, drop privileges, set limits, join a new session. That's how every shell implements `ls > out.txt` and
pipes, and it's why the practical's shell is so short.

**The cost** is the copy. Copy-on-write (topic 19) makes `fork` cheap: the child shares the parent's pages read-only
until someone writes. But a 50 GB process still has to copy page tables, so large programs use `posix_spawn` or
`vfork`-style creation. The paper "A fork() in the road" (Baumann et al., HotOS 2019) argues fork is now a liability.

## 3. Exit, zombies and wait

When a process exits, the kernel frees almost everything, but keeps a small record with the exit status until the
parent collects it with `wait`. In between, the process is a **zombie** (`Z` in `ps`). Decoding the status:

```c
if (WIFEXITED(st))   code = WEXITSTATUS(st);   // exit(code) or return from main
if (WIFSIGNALED(st)) sig  = WTERMSIG(st);      // killed by a signal (shells report 128 + sig)
```

If the parent exits first, its children become **orphans**, and are re-parented to PID 1 (or to the nearest ancestor
that marked itself a **subreaper** with `prctl(PR_SET_CHILD_SUBREAPER)`, as systemd and container init processes do).
The new parent reaps them. The practical's test makes itself a subreaper and checks it.

## 4. The process tree

Every process except PID 1 (systemd) and the kernel's PID 2 (`kthreadd`) has a parent. `pstree -p` shows the tree.
Sessions and process groups (topic 06) organise it further for job control: a pipeline like `a | b | c` is one
process group, so Ctrl-C reaches all three.

## 5. Inside the kernel: fork and exec

* **`fork`** → `kernel_clone()`: allocate a new `task_struct`, copy (or share, according to the `clone` flags) the
  memory descriptor, the file table, the signal handlers and so on. Mark the pages copy-on-write, assign a PID, and add
  the task to the run queue. The child "returns" from `fork` with 0 in its return register.
* **`execve`** → load the ELF binary (topic 32): flush the old address space, map the new program's segments, set up
  the stack with `argc`, `argv`, `envp` and the auxiliary vector, reset signal handlers to defaults, close `O_CLOEXEC`
  descriptors, and start at the entry point (or at the dynamic loader).
* **Context switch:** when the scheduler picks another task, `switch_to` saves the current task's registers and
  restores the next one's. If the address space differs, it switches page tables (CR3), and the TLB must be refilled or
  tagged (PCID).

## 6. Alternatives to fork

| Call | Idea | Use |
|---|---|---|
| `vfork()` | Child borrows the parent's memory and runs until it calls `exec` or `_exit`; the parent is suspended | Fast spawn from huge processes (careful: the child mustn't modify memory) |
| `posix_spawn()` | One call with a list of file actions and attributes | Portable, efficient spawning (glibc implements it with `clone(CLONE_VM | CLONE_VFORK)`) |
| `clone()` / `clone3()` | Fine-grained control over what's shared | Threads (topic 07), containers (topic 36) |
| `pidfd_open`, `CLONE_PIDFD` | A file descriptor that refers to a process | Race-free signalling and waiting with poll/epoll |

## 7. A shell, in outline

The practical's `msh` handles `sort < fruit.txt | head -n 2 | tr a-z A-Z > top.txt` like this:

```mermaid
flowchart LR
  F[fruit.txt] -->|"< (dup2 to fd 0)"| S[sort]
  S -->|pipe 1| H[head -n 2]
  H -->|pipe 2| T["tr a-z A-Z"]
  T -->|"> (dup2 to fd 1)"| O[top.txt]
```

1. Create two pipes. Fork three children.
2. Each child `dup2`s the right pipe ends onto stdin and stdout, applies its own redirections, and `execvp`s.
3. The parent **closes every pipe descriptor**. Otherwise `head` would never see end of file, because a write end
   would still be open.
4. The parent waits for all three, and reports the status of the last (that's what `$?` is for a pipeline in `sh`).

`cd` and `exit` must be **builtins**: a child's `chdir` or `exit` would change only the child.

## 8. Pitfalls

* **Forgetting to wait** → zombies accumulate (topic 04's exercise).
* **Not closing unused pipe ends** → readers hang forever waiting for EOF.
* **Using `exit` in a forked child** → stdio buffers inherited from the parent get flushed twice. Use `_exit`.
* **fork in a multithreaded program** → only the calling thread exists in the child, while locks held by other threads
  stay locked forever. Only call async-signal-safe functions before `exec`.
* **Assuming execution order** after `fork`: the parent and child are scheduled independently.
* **PID reuse**: a saved PID may later refer to a different process. Use pidfds for anything long-lived.

## 9. Check your understanding

1. What does the kernel keep for each process? What's shared between threads, and what isn't?
2. Why does `fork` return twice, and with what values?
3. Why is the fork/exec split useful? Give two things a child does between them.
4. What's a zombie, and what's an orphan? Who reaps each?
5. Why must a shell close unused pipe descriptors in the parent?
6. When would you use `posix_spawn` or `vfork` instead of `fork`?

## 10. Practical

`practical/` (`make test`):

| File | Shows |
|---|---|
| `shell.c`, `shell.h` | a tokenizer with quotes; pipelines; `<`, `>`, `>>`; builtins `cd` and `exit`; exit statuses 127, 126 and 128+n |
| `msh.c` | an interactive shell: `bin/msh` |
| `test_fork.c` | copy semantics; `exec` keeps the PID (`$$`); exit status vs death by signal; a subreaper adopts an orphan |
| `test_shell.c` | redirections, append, a 3-stage pipeline, quotes, pipeline status, command not found, a syntax error, no zombies |

```bash
make -C topics/05-processes/practical test
topics/05-processes/practical/bin/msh
```

## References

* OSTEP ch. 4 "The Abstraction: The Process" and ch. 5 "Interlude: Process API".
* Michael Kerrisk, *The Linux Programming Interface*, ch. 24–28 (process creation, termination, monitoring children,
  program execution).
* W. Richard Stevens & Stephen Rago, *Advanced Programming in the UNIX Environment*, 3rd ed., ch. 8.
* Andrew Baumann et al., "A fork() in the road" (HotOS 2019).
* xv6 book, ch. 1 (the shell) and `user/sh.c` in xv6-riscv.
* `man 2 fork`, `man 2 execve`, `man 2 wait`, `man 3 posix_spawn`, `man 2 clone`, `man 2 pidfd_open`.
