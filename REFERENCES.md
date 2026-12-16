# References

A curated guide to learning operating systems, from the first course to research papers: books, online courses,
university courses, specifications, a "start here" map for each of the 40 topics, and papers. It was compiled from a
survey of resources in December 2026, and each entry notes how current it is: the Linux kernel moves fast, and much
kernel material in print describes kernels from 15 years ago.

**Contents:** [1. How to use these resources](#1-how-to-use-these-resources) ·
[2. Books](#2-books) · [3. Online courses](#3-online-courses) ·
[4. University courses](#4-university-courses-with-public-materials) ·
[5. References and specifications](#5-references-and-specifications) ·
[6. Websites, newsletters and talks](#6-websites-newsletters-and-talks) ·
[7. A starting point for each topic](#7-a-starting-point-for-each-topic) · [8. Papers](#8-papers) ·
[9. Staying current](#9-staying-current)

---

## 1. How to use these resources

No single course covers operating systems from basics to the Linux kernel. Combine four free layers instead:

| Layer | Use | Why |
|---|---|---|
| 1. The machine | *CS:APP* 3e + its self-study labs | OS courses assume you know memory, linking, exceptions and caches |
| 2. Concepts | *OSTEP* (free) + its simulators and projects | the clearest modern textbook, with exercises you can check |
| 3. A whole kernel you can change | the xv6 book + MIT 6.1810 labs | small enough to read completely, real enough to boot |
| 4. Linux itself | LFD103, LKMPG, Linux Kernel Labs, Bootlin, *Linux Kernel Programming* 2e, docs.kernel.org, LWN | the real system, at its current version |

**The rule:** read the concept in OSTEP, try it in the simulator, implement it in xv6, then observe it on Linux. This
repository's topics follow the same order, and each topic's practical is the "observe it on Linux" step.

| Phase | Topics here | Core reading | Projects |
|---|---|---|---|
| 0. Machine and shell | 02, 04, 32 | CS:APP; MIT Missing Semester | CS:APP labs (data, bomb, attack, cache, shell, malloc) |
| 1. Virtualization | 01, 03, 05–09, 15–19 | OSTEP Intro + Virtualization | OSTEP simulators; ostep-projects (utilities, shell); xv6 lottery scheduler |
| 2. Concurrency | 10–14 | OSTEP Concurrency; *The Little Book of Semaphores* | ostep-projects parallel zip, web server; xv6 threads |
| 3. Persistence | 21–26, 39 | OSTEP Persistence | file-system checker; a FUSE file system |
| 4. Build a kernel | 28, 40, revisit 05, 15–17, 24 | the xv6 book | all MIT 6.1810 labs (or Pintos) |
| 5. The Linux kernel | 20, 27, 29–31, 33, 34 | *Linux Kernel Programming* 2e; kernel docs; LWN | LKMPG modules; Linux Kernel Labs; Bootlin labs; UIUC CS 423 MPs |
| 6. Specialise | 35–38, 40 | perfbook; papers | KVM VM, containers from scratch, pwn.college kernel modules, PREEMPT_RT, sched_ext |

Two ordering choices matter: **CS:APP before OSTEP** (skipping the machine model is the most common reason learners
stall on traps and paging), and **xv6 after the matching OSTEP part** (xv6 uses virtual memory and locks from its first
line).

---

## 2. Books

### Core textbooks

| Book | Edition | Notes |
|---|---|---|
| Remzi & Andrea Arpaci-Dusseau, [*Operating Systems: Three Easy Pieces*](https://pages.cs.wisc.edu/~remzi/OSTEP/) | v1.10 (Nov 2023), free | **The** main text: virtualization, concurrency, persistence, and a new security part. Companions: [homework simulators](https://github.com/remzi-arpacidusseau/ostep-homework), [projects with tests](https://github.com/remzi-arpacidusseau/ostep-projects) |
| Bryant & O'Hallaron, [*Computer Systems: A Programmer's Perspective*](https://csapp.cs.cmu.edu/) | 3rd ed. (2015) | The machine-level foundation; [self-study labs](https://csapp.cs.cmu.edu/3e/labs.html) with autograders |
| Cox, Kaashoek & Morris, [*xv6: a simple, Unix-like teaching operating system*](https://pdos.csail.mit.edu/6.1810/) | RISC-V rev5 (Sept 2025), free | Read alongside the [xv6-riscv source](https://github.com/mit-pdos/xv6-riscv) |
| Tanenbaum & Bos, *Modern Operating Systems* | 5th ed. (2022) | Broad; good Linux, Windows 11 and Android case studies |
| Silberschatz, Galvin & Gagne, *Operating System Concepts* | 10th ed. (2018/2019) | The classic course text; best used as a reference |
| Anderson & Dahlin, *Operating Systems: Principles and Practice* | 2nd ed. (2014) | Strong on concurrency and design reasoning |
| Allen Downey, [*The Little Book of Semaphores*](https://greenteapress.com/wp/semaphores/) | free | Synchronization puzzles with solutions |

### Linux systems programming

| Book | Notes |
|---|---|
| Michael Kerrisk, [*The Linux Programming Interface*](https://man7.org/tlpi/) (2010) | The definitive reference for system calls and the C library. Predates io_uring, pidfds and Landlock: pair it with current man pages |
| W. Richard Stevens & Stephen Rago, *Advanced Programming in the UNIX Environment*, 3rd ed. (2013) | The classic portable-UNIX companion |
| Paul E. McKenney, [*Is Parallel Programming Hard, And, If So, What Can You Do About It?*](https://mirrors.edge.kernel.org/pub/linux/kernel/people/paulmck/perfbook/perfbook.html) | Free, updated continuously (v2026.06.21a); memory ordering, RCU, by RCU's author |
| Mara Bos, [*Rust Atomics and Locks*](https://marabos.nl/atomics/) (2023, free online) | Atomics, memory ordering and building locks, clearly explained |

### The Linux kernel

| Book | Kernel | Notes |
|---|---|---|
| Kaiwan N Billimoria, [*Linux Kernel Programming*, 2nd ed.](https://github.com/PacktPublishing/Linux-Kernel-Programming_2E) (Packt, 2024) | 6.1 LTS | **The current, practical kernel book**: building, modules, processes, memory, scheduling, synchronisation |
| John Madieu, *Linux Device Driver Development*, 2nd ed. (Packt, 2022) | 5.10 | Drivers, device tree, embedded/Arm |
| Lorenzo Stoakes, [*The Linux Memory Manager*](https://nostarch.com/linux-memory-manager) (No Starch) | 6.0 | ~1,300 pages; early-access ebook now, print expected spring 2027 |
| Robert Love, *Linux Kernel Development*, 3rd ed. (2010) | 2.6.34 | Still the best short conceptual tour, but predates EEVDF, folios, cgroup v2, io_uring, eBPF and Rust |
| Bovet & Cesati, *Understanding the Linux Kernel*, 3rd ed. (2005) | 2.6.11 | Historical depth only |
| Corbet, Rubini & Kroah-Hartman, [*Linux Device Drivers*, 3rd ed.](https://lwn.net/Kernel/LDD3/) (2005, free) | 2.6.10 | Concepts still useful; use the [ported examples](https://github.com/martinezjavier/ldd3) |
| Mel Gorman, [*Understanding the Linux Virtual Memory Manager*](https://www.kernel.org/doc/gorman/) (2004, free) | 2.4/2.6 | The conceptual root of Linux memory management |

### Specialist topics

| Area | Book |
|---|---|
| Performance | Brendan Gregg, *Systems Performance*, 2nd ed. (2020); Denis Bakhvalov, [*Performance Analysis and Tuning on Modern CPUs*](https://github.com/dendibakh/perf-book), 2nd ed. (free) |
| eBPF | Liz Rice, [*Learning eBPF*](https://isovalent.com/learning-ebpf/) (2023, free from Isovalent); Brendan Gregg, *BPF Performance Tools* (2019) |
| Containers and security | Liz Rice, *Container Security*, 2nd ed. (2025); Ross Anderson, [*Security Engineering*](https://www.cl.cam.ac.uk/~rja14/book.html), 3rd ed. (free) |
| Virtualization | Bugnion, Nieh & Tsafrir, *Hardware and Software Support for Virtualization* (2017) |
| Embedded and real-time | Frank Vasquez & Chris Simmonds, *Mastering Embedded Linux Development*, 4th ed. (2025); Giorgio Buttazzo, *Hard Real-Time Computing Systems*, 4th ed. (2024); the [FreeRTOS kernel book](https://github.com/FreeRTOS/FreeRTOS-Kernel-Book) |
| Linking and loading | John Levine, *Linkers and Loaders* (1999); Ulrich Drepper, [*How To Write Shared Libraries*](https://akkadia.org/drepper/dsohowto.pdf) |
| Hardware | Ulrich Drepper, [*What Every Programmer Should Know About Memory*](https://people.freebsd.org/~lstewart/articles/cpumemory.pdf) (2007; hardware dated, principles not) |
| Other systems | *Windows Internals*, 7th ed.; McKusick, Neville-Neil & Watson, *The Design and Implementation of the FreeBSD Operating System*, 2nd ed.; Jonathan Levin, *\*OS Internals* |
| Distributed systems | Martin Kleppmann, *Designing Data-Intensive Applications*, 2nd ed. (2025) |
| Design | Butler Lampson, [*Hints and Principles for Computer System Design*](https://arxiv.org/abs/2011.02455) (2020); Saltzer & Kaashoek, *Principles of Computer System Design* (2009) |

---

## 3. Online courses

### Free

| Course | What you get |
|---|---|
| [MIT 6.1810 Operating System Engineering](https://pdos.csail.mit.edu/6.1810/) | xv6 labs: utilities, system calls, page tables, traps, copy-on-write, locks, network driver, file system, mmap. [OCW edition](https://ocw.mit.edu/courses/6-1810-operating-system-engineering-fall-2023) (labs and notes, no videos) |
| [OSTEP projects](https://github.com/remzi-arpacidusseau/ostep-projects) | Projects with test scripts, for self-checking |
| [Linux Foundation LFS101: Introduction to Linux](https://training.linuxfoundation.org/training/introduction-to-linux/) | ~60 hours, hands-on (90-day access) |
| [Linux Foundation LFD103: A Beginner's Guide to Linux Kernel Development](https://training.linuxfoundation.org/training/a-beginners-guide-to-linux-kernel-development-lfd103/) | Build and boot a kernel, write and send your first patch (90-day access) |
| [The Linux Kernel Module Programming Guide](https://sysprog21.github.io/lkmpg/) | Up-to-date module and driver examples |
| [Linux Kernel Labs](https://linux-kernel-labs.github.io/refs/heads/master/) | Lectures and QEMU-based labs (from Bucharest's SO2 course) |
| [Bootlin training materials](https://bootlin.com/docs/) | Kernel/driver, embedded Linux, Yocto, PREEMPT_RT slides and labs (CC BY-SA) |
| [pwn.college](https://pwn.college/) | Hands-on system and kernel security, refreshed every year |
| [Isovalent eBPF labs](https://isovalent.com/labs/) | Browser-based eBPF and Cilium labs |
| [Philipp Oppermann, Writing an OS in Rust](https://os.phil-opp.com/) | A from-scratch x86-64 kernel in Rust |
| [OSDev wiki](https://wiki.osdev.org/) | The reference for hobby OS development |
| [MIT Missing Semester](https://missing.csail.mit.edu/) | Shell, tools, debugging: the prerequisite skills |
| [NPTEL: IIT Madras (xv6)](https://archive.nptel.ac.in/noc/courses/noc21/SEM2/noc21-cs72) and [IIT Delhi (Sorav Bansal)](https://nptel.ac.in/courses/106102132) | Complete free university lecture videos |
| [Georgia Tech Introduction to Operating Systems (Udacity ud923)](https://www.classcentral.com/mooc/3419/udacity-introduction-to-operating-systems) | A strong video spine (check it's still available) |
| [Nand to Tetris](https://www.nand2tetris.org/) | Hardware to a minimal OS library: a gentle foundation |

### Paid or certificate-bearing

| Course | Notes |
|---|---|
| [Codio, Introduction to Operating Systems (Coursera)](https://www.coursera.org/specializations/codio-introduction-operating-systems) | Four courses, beginner level, OSTEP-like order |
| [Packt, Linux Kernel Programming (Coursera)](https://www.coursera.org/specializations/packt-linux-kernel-programming) | Kernel build, modules, internals, concurrency |
| [Linux Foundation kernel courses](https://training.linuxfoundation.org/linux-kernel-development/) (LFD420, LFD430/435, LFD441, LFD445) | Instructor-led, ~$3,500 each: usually employer-funded |
| [man7.org training](https://man7.org/training/) (Michael Kerrisk) | Live Linux system programming courses |

---

## 4. University courses with public materials

| Course | Material | Notes |
|---|---|---|
| [MIT 6.1810](https://pdos.csail.mit.edu/6.1810/) | xv6 labs, lecture notes | The most complete public course |
| [UW-Madison CS 537](https://pages.cs.wisc.edu/~remzi/Classes/537/) | OSTEP + projects | The book's home course |
| [Berkeley CS162](https://cs162.org/) | Pintos project specs, notes | Videos behind login |
| [Stanford CS212](https://www.scs.stanford.edu/26sp-cs212/) | Pintos | Pintos' origin |
| [CMU 15-213](https://www.cs.cmu.edu/~213/) | CS:APP | The machine layer |
| [CMU 15-410](https://www.cs.cmu.edu/~410/) | kernel from scratch (Pebbles) | Famous for its difficulty |
| [UIUC CS 423](https://cs423-uiuc.github.io/fall25) | Linux kernel module projects | Real Linux kernel work |
| [Harvard CS 61](https://cs61.seas.harvard.edu/site/) | WeensyOS | A gentle first kernel |
| [Harvard CS 1610](https://read.seas.harvard.edu/cs1610/2026/) | Chickadee (C++) | Advanced |
| [Brown CSCI 1670](https://csci1670.github.io/) | BearMetal (Raspberry Pi / ARM64) | New in 2026 |
| [Cornell CS 4411](https://www.cs.cornell.edu/courses/cs4411/) | EmbryOS (RISC-V) | New in 2026 |
| [IIT Delhi, Smruti Sarangi](https://www.cse.iitd.ac.in/~srsarangi/os-videos.html) | lecture videos | Linux-focused |
| [MIT 6.5840 Distributed Systems](https://pdos.csail.mit.edu/6.824/) | Raft and sharded key-value labs | For topic 39 |

**Graduate reading lists** (for papers): [UCSD CSE 221](https://cseweb.ucsd.edu/classes/fa25/cse221-a/readings.html),
[CMU 15-712](https://www.cs.cmu.edu/~15712/index.html), [UT Austin CS380L](https://www.cs.utexas.edu/~witchel/380L/schedule.html),
[Berkeley CS262A](https://people.eecs.berkeley.edu/~kubitron/cs262/lectures.html).

---

## 5. References and specifications

| Reference | Version / notes |
|---|---|
| [docs.kernel.org](https://docs.kernel.org/) | The kernel's own documentation; pick the version matching your kernel |
| [Linux man-pages](https://man7.org/linux/man-pages/) | man-pages 6.20 (Oct 2026); the rendered site can lag the newest system calls |
| [Elixir cross-referencer](https://elixir.bootlin.com/linux/latest/source) | Browse kernel source by version |
| [kernel.org releases](https://www.kernel.org/category/releases.html) | Dec 2026: mainline 7.4-rc, stable 7.3, LTS 6.18 / 6.12 / 6.6 / 6.1 |
| [POSIX.1-2024 (Issue 8)](https://pubs.opengroup.org/onlinepubs/9799919799/) | The `9699919799` URL is the older Issue 7 |
| [System V ABI, x86-64 psABI](https://gitlab.com/x86-psABIs/x86-64-ABI) | Calling convention, ELF details (topics 03, 32) |
| [ELF specification (gABI)](https://refspecs.linuxfoundation.org/elf/gabi4+/contents.html) | Object file format |
| [Intel SDM](https://www.intel.com/content/www/us/en/developer/articles/technical/intel-sdm.html) and [AMD APM](https://www.amd.com/en/search/documentation/hub.html) | Paging, interrupts, VMX/SVM (topics 02, 16, 35) |
| [Arm Architecture Reference Manual](https://developer.arm.com/documentation/ddi0487/latest) | AArch64 exception levels, MMU |
| [RISC-V ratified specifications](https://riscv.org/specifications/ratified/) | v20260120; the privileged spec is the reference for xv6. Approved as ISO/IEC 26791 (Dec 2026) |
| [UEFI 2.11](https://uefi.org/specs/UEFI/2.11/index.html), [ACPI 6.6](https://uefi.org/specs/ACPI/6.6/) | Firmware and boot (topic 28) |
| [virtio 1.3](https://docs.oasis-open.org/virtio/virtio/v1.3/virtio-v1.3.html) | Paravirtual devices (topic 35) |
| [OCI runtime spec](https://github.com/opencontainers/runtime-spec) | Containers (topic 36) |
| [NVMe specifications](https://nvmexpress.org/specifications/) | Storage (topic 22) |
| [The KVM API](https://docs.kernel.org/virt/kvm/api.html) | Topic 35's practical |
| [Linux kernel coding style and process](https://docs.kernel.org/process/index.html) | For contributing |

---

## 6. Websites, newsletters and talks

| Resource | Why |
|---|---|
| [LWN.net](https://lwn.net/) | The best ongoing coverage of kernel development; the [kernel index](https://lwn.net/Kernel/Index/) finds articles by subsystem |
| [kernelnewbies.org](https://kernelnewbies.org/) | Release change logs (`LinuxVersions`), first-patch guides |
| [Phoronix](https://www.phoronix.com/) | Fast news on kernel releases and features |
| [Brendan Gregg's site](https://www.brendangregg.com/) | Performance methods, perf, eBPF, flame graphs |
| [Julia Evans' zines and blog](https://jvns.ca/) | Friendly explanations of strace, /proc, networking |
| [Eli Bendersky's blog](https://eli.thegreenplace.net/) | clone, futexes, PIC, debuggers, from first principles |
| [MaskRay's blog](https://maskray.me/) | Linkers, ELF, TLS, toolchains in depth |
| [Preshing on Programming](https://preshing.com/) | Lock-free programming and memory ordering |
| [linux-insides](https://github.com/0xAX/linux-insides) | Kernel internals walkthroughs (boot chapters updated) |
| [ebpf.io](https://ebpf.io/) | eBPF overview and project directory |
| [Kernel Recipes](https://kernel-recipes.org/) and [Linux Plumbers Conference](https://lpc.events/) | Current talks by kernel maintainers |
| [USENIX](https://www.usenix.org/) (OSDI, ATC, FAST, NSDI) and [SIGOPS](https://www.sigops.org/) (SOSP, EuroSys) | Free open-access papers and talk videos |
| [Core Dumped (YouTube)](https://www.youtube.com/@CoreDumpped) | Animated explanations of OS basics |

---

## 7. A starting point for each topic

One "start here" resource per topic, then deeper material, with warnings where material has gone out of date. OSTEP
chapters dominate topics 01–26; from 27 on, kernel documentation and practitioners' writing take over, because no
textbook keeps pace with io_uring, eBPF or PREEMPT_RT.

| # | Topic | Start here | Go deeper | Watch out |
|---|---|---|---|---|
| [01](topics/01-what-is-an-operating-system/) | What an OS is | [OSTEP ch. 2](https://pages.cs.wisc.edu/~remzi/OSTEP/intro.pdf) | [Linux Kernel Labs intro](https://linux-kernel-labs.github.io/refs/heads/master/lectures/intro.html); xv6 book ch. 2; [seL4 whitepaper](https://sel4.systems/About/seL4-whitepaper.pdf) | The [Tanenbaum–Torvalds debate](https://www.oreilly.com/openbook/opensources/book/appa.html) is history, not guidance |
| [02](topics/02-hardware-for-the-os/) | Hardware for the OS | [OSTEP ch. 6, Limited Direct Execution](https://pages.cs.wisc.edu/~remzi/OSTEP/cpu-mechanisms.pdf) | [Drepper on memory](https://people.freebsd.org/~lstewart/articles/cpumemory.pdf); [Gallery of processor cache effects](https://igoro.com/archive/gallery-of-processor-cache-effects/); [LKL interrupts](https://linux-kernel-labs.github.io/refs/heads/master/lectures/interrupts.html) | Drepper's hardware is 2007-era |
| [03](topics/03-system-calls/) | System calls | [Julia Evans, strace zine](https://jvns.ca/strace-zine-v3.pdf) | [The definitive guide to Linux system calls](https://packagecloud.io/blog/the-definitive-guide-to-linux-system-calls); [vdso(7)](https://man7.org/linux/man-pages/man7/vdso.7.html); [LWN, anatomy of a system call](https://lwn.net/Articles/604287/) | x86 entry code was reworked after 2014 |
| [04](topics/04-linux-for-os-students/) | Linux for OS students | [Linux debugging tools zine](https://jvns.ca/blog/2016/09/07/new-zine-linux-debugging-tools-youll-love/) | [proc(5)](https://man7.org/linux/man-pages/man5/proc.5.html); [kernel /proc docs](https://docs.kernel.org/filesystems/proc.html); [Linux performance analysis in 60 s](https://netflixtechblog.com/linux-performance-analysis-in-60-000-milliseconds-accc10403c55) | proc(5) is now split into many pages |
| [05](topics/05-processes/) | Processes | [OSTEP ch. 4](https://pages.cs.wisc.edu/~remzi/OSTEP/cpu-intro.pdf), [ch. 5](https://pages.cs.wisc.edu/~remzi/OSTEP/cpu-api.pdf) | [LWN, how programs get run](https://lwn.net/Articles/630727/); [A fork() in the road](https://www.microsoft.com/en-us/research/publication/a-fork-in-the-road/) | — |
| [06](topics/06-signals-and-process-lifecycle/) | Signals, lifecycle | [The TTY demystified](https://www.linusakesson.net/programming/tty/) | [signal(7)](https://man7.org/linux/man-pages/man7/signal.7.html); [glibc job control](https://www.gnu.org/software/libc/manual/html_node/Job-Control.html); [PID 1 and zombie reaping](https://blog.phusion.nl/2015/01/20/docker-and-the-pid-1-zombie-reaping-problem/) | — |
| [07](topics/07-threads/) | Threads | [OSTEP ch. 26](https://pages.cs.wisc.edu/~remzi/OSTEP/threads-intro.pdf), [27](https://pages.cs.wisc.edu/~remzi/OSTEP/threads-api.pdf) | [Launching threads with clone](https://eli.thegreenplace.net/2018/launching-linux-threads-and-processes-with-clone/); [All about TLS](https://maskray.me/blog/2021-02-14-all-about-thread-local-storage); [NPTL design](https://akkadia.org/drepper/nptl-design.pdf) | — |
| [08](topics/08-cpu-scheduling/) | CPU scheduling | [OSTEP ch. 7](https://pages.cs.wisc.edu/~remzi/OSTEP/cpu-sched.pdf), [8](https://pages.cs.wisc.edu/~remzi/OSTEP/cpu-sched-mlfq.pdf), [9](https://pages.cs.wisc.edu/~remzi/OSTEP/cpu-sched-lottery.pdf) | [LWN on EEVDF (2023)](https://lwn.net/Articles/925371/), [(2024)](https://lwn.net/Articles/969062/); [kernel EEVDF doc](https://docs.kernel.org/scheduler/sched-eevdf.html); [sched_ext](https://docs.kernel.org/scheduler/sched-ext.html) | **Material describing only CFS predates Linux 6.6** |
| [09](topics/09-inter-process-communication/) | IPC | [Beej's guide to IPC](https://beej.us/guide/bgipc/) | [pipe(7)](https://man7.org/linux/man-pages/man7/pipe.7.html); [shm_overview(7)](https://man7.org/linux/man-pages/man7/shm_overview.7.html); [unix(7)](https://man7.org/linux/man-pages/man7/unix.7.html); [TLPI examples](https://man7.org/tlpi/) | OSTEP is thin here |
| [10](topics/10-locks/) | Locks | [OSTEP ch. 28](https://pages.cs.wisc.edu/~remzi/OSTEP/threads-locks.pdf) | [Basics of futexes](https://eli.thegreenplace.net/2018/basics-of-futexes/); [Futexes are tricky](https://akkadia.org/drepper/futex.pdf); [Unreliable guide to locking](https://docs.kernel.org/kernel-hacking/locking.html) | — |
| [11](topics/11-condition-variables-and-semaphores/) | CVs, semaphores | [OSTEP ch. 30](https://pages.cs.wisc.edu/~remzi/OSTEP/threads-cv.pdf), [31](https://pages.cs.wisc.edu/~remzi/OSTEP/threads-sema.pdf) | [Little Book of Semaphores](https://greenteapress.com/wp/semaphores/); [Semaphores are surprisingly versatile](https://preshing.com/20150316/semaphores-are-surprisingly-versatile/) | — |
| [12](topics/12-deadlock/) | Deadlock | [OSTEP ch. 32](https://pages.cs.wisc.edu/~remzi/OSTEP/threads-bugs.pdf) | [lockdep design](https://docs.kernel.org/locking/lockdep-design.html); [Dijkstra, EWD623 (banker's)](https://www.cs.utexas.edu/~EWD/transcriptions/EWD06xx/EWD623.html) | Linux uses lock ordering + lockdep, not the banker's algorithm |
| [13](topics/13-memory-models-and-lock-free/) | Memory models, lock-free, RCU | [An introduction to lock-free programming](https://preshing.com/20120612/an-introduction-to-lock-free-programming/) | [Russ Cox, memory models](https://research.swtch.com/mm); [perfbook](https://mirrors.edge.kernel.org/pub/linux/kernel/people/paulmck/perfbook/perfbook.html); [What is RCU?](https://lwn.net/Articles/262464/); [memory-barriers.txt](https://docs.kernel.org/core-api/wrappers/memory-barriers.html) | — |
| [14](topics/14-concurrency-bugs-and-tools/) | Concurrency bug tools | [ThreadSanitizer](https://clang.llvm.org/docs/ThreadSanitizer.html) | [Helgrind](https://valgrind.org/docs/manual/hg-manual.html); [KCSAN](https://docs.kernel.org/dev-tools/kcsan.html); [rr](https://rr-project.org/) | — |
| [15](topics/15-address-spaces/) | Address spaces | [OSTEP ch. 13](https://pages.cs.wisc.edu/~remzi/OSTEP/vm-intro.pdf), [16](https://pages.cs.wisc.edu/~remzi/OSTEP/vm-segmentation.pdf) | [Anatomy of a program in memory](https://manybutfinite.com/post/anatomy-of-a-program-in-memory/); [x86-64 memory layout](https://docs.kernel.org/arch/x86/x86_64/mm.html) | Duarte's diagrams are 32-bit |
| [16](topics/16-paging-and-tlbs/) | Paging, TLBs | [OSTEP ch. 18](https://pages.cs.wisc.edu/~remzi/OSTEP/vm-paging.pdf)–[20](https://pages.cs.wisc.edu/~remzi/OSTEP/vm-smalltables.pdf) | [Kernel page tables](https://docs.kernel.org/mm/page_tables.html); [five-level paging](https://lwn.net/Articles/717293/); [x86 TLB](https://docs.kernel.org/arch/x86/tlb.html) | — |
| [17](topics/17-virtual-memory/) | Virtual memory | [OSTEP ch. 21](https://pages.cs.wisc.edu/~remzi/OSTEP/vm-beyondphys.pdf), [22](https://pages.cs.wisc.edu/~remzi/OSTEP/vm-beyondphys-policy.pdf) | [In defence of swap](https://chrisdown.name/2018/01/02/in-defence-of-swap.html); [MM concepts](https://docs.kernel.org/admin-guide/mm/concepts.html) | Linux doesn't use textbook LRU |
| [18](topics/18-memory-allocation/) | Memory allocation | [OSTEP ch. 17](https://pages.cs.wisc.edu/~remzi/OSTEP/vm-freespace.pdf) | [glibc malloc internals](https://sourceware.org/glibc/wiki/MallocInternals); [SLUB](https://docs.kernel.org/mm/slub.html) | SLAB-centred material is historical (SLAB was removed) |
| [19](topics/19-mmap-and-copy-on-write/) | mmap, COW | [Page cache, the affair between memory and files](https://manybutfinite.com/post/page-cache-the-affair-between-memory-and-files/) | [mmap(2)](https://man7.org/linux/man-pages/man2/mmap.2.html); [memfd_create(2)](https://man7.org/linux/man-pages/man2/memfd_create.2.html); [Are you sure you want to use MMAP in your DBMS?](https://db.cs.cmu.edu/mmap-cidr2022/) | — |
| [20](topics/20-linux-memory-management/) | Linux MM in practice | [MM concepts](https://docs.kernel.org/admin-guide/mm/concepts.html) | [MGLRU](https://docs.kernel.org/admin-guide/mm/multigen_lru.html); [THP](https://docs.kernel.org/admin-guide/mm/transhuge.html); [cgroup v2](https://docs.kernel.org/admin-guide/cgroup-v2.html); [PSI](https://docs.kernel.org/accounting/psi.html) | **Pre-2023 posts predate MGLRU and mTHP** |
| [21](topics/21-io-devices-and-interrupts/) | I/O devices, interrupts | [OSTEP I/O devices](https://pages.cs.wisc.edu/~remzi/OSTEP/file-devices.pdf) | [LKL interrupts lab](https://linux-kernel-labs.github.io/refs/heads/master/labs/interrupts.html); [DMA API](https://docs.kernel.org/core-api/dma-api-howto.html); [PCI drivers](https://docs.kernel.org/PCI/pci.html) | — |
| [22](topics/22-storage-devices-and-raid/) | Storage, RAID | [OSTEP disks](https://pages.cs.wisc.edu/~remzi/OSTEP/file-disks.pdf), [RAID](https://pages.cs.wisc.edu/~remzi/OSTEP/file-raid.pdf), [SSDs](https://pages.cs.wisc.edu/~remzi/OSTEP/file-ssd.pdf) | [Linux storage stack diagram](https://www.thomas-krenn.com/en/wiki/Linux_Storage_Stack_Diagram); [blk-mq](https://docs.kernel.org/block/blk-mq.html) | **CFQ, deadline and noop schedulers are gone** (blk-mq only) |
| [23](topics/23-file-system-interface/) | FS interface | [OSTEP files and directories](https://pages.cs.wisc.edu/~remzi/OSTEP/file-intro.pdf) | [inode(7)](https://man7.org/linux/man-pages/man7/inode.7.html); [path_resolution(7)](https://man7.org/linux/man-pages/man7/path_resolution.7.html); [VFS](https://docs.kernel.org/filesystems/vfs.html) | — |
| [24](topics/24-file-system-implementation/) | FS implementation | [OSTEP FS implementation](https://pages.cs.wisc.edu/~remzi/OSTEP/file-implementation.pdf) | [ext4 layout](https://docs.kernel.org/filesystems/ext4/index.html); [simplefs](https://github.com/sysprog21/simplefs); [libfuse](https://github.com/libfuse/libfuse) | Many FUSE tutorials use FUSE 2 |
| [25](topics/25-crash-consistency-and-journaling/) | Crash consistency | [OSTEP journaling](https://pages.cs.wisc.edu/~remzi/OSTEP/file-journaling.pdf), [LFS](https://pages.cs.wisc.edu/~remzi/OSTEP/file-lfs.pdf) | [All file systems are not created equal](https://www.usenix.org/conference/osdi14/technical-sessions/presentation/pillai); [Files are hard](https://danluu.com/file-consistency/); [OpenZFS docs](https://openzfs.github.io/openzfs-docs/) | — |
| [26](topics/26-page-cache-and-durability/) | Page cache, fsync | [Linux page cache for SRE](https://biriukov.dev/docs/page-cache/0-linux-page-cache-for-sre/) | [Ensuring data reaches disk](https://lwn.net/Articles/457667/); [fsyncgate](https://lwn.net/Articles/752063/); [fsync(2)](https://man7.org/linux/man-pages/man2/fsync.2.html) | — |
| [27](topics/27-event-driven-and-async-io/) | epoll, io_uring | [Lord of the io_uring](https://unixism.net/loti/) | [epoll(7)](https://man7.org/linux/man-pages/man7/epoll.7.html); [Efficient IO with io_uring](https://kernel.dk/io_uring.pdf); [io_uring and networking](https://github.com/axboe/liburing/wiki/io_uring-and-networking-in-2023) | Tutorials target 5.x kernels; io_uring is often disabled for security ([Google's kCTF findings](https://security.googleblog.com/2023/06/learnings-from-kctf-vrps-42-linux.html)) |
| [28](topics/28-booting/) | Booting | [Arch Linux boot process](https://wiki.archlinux.org/title/Arch_boot_process) | [linux-insides boot](https://github.com/0xAX/linux-insides); [x86 boot protocol](https://docs.kernel.org/arch/x86/boot.html); [EFI stub](https://docs.kernel.org/admin-guide/efi-stub.html); [initramfs](https://docs.kernel.org/filesystems/ramfs-rootfs-initramfs.html) | — |
| [29](topics/29-kernel-modules/) | Kernel modules | [LKMPG](https://sysprog21.github.io/lkmpg/) | [Building external modules](https://docs.kernel.org/kbuild/modules.html); [LKL modules lab](https://linux-kernel-labs.github.io/refs/heads/master/labs/kernel_modules.html) | — |
| [30](topics/30-device-drivers/) | Device drivers | [Bootlin kernel training](https://bootlin.com/training/kernel/) | [LKL character devices](https://linux-kernel-labs.github.io/refs/heads/master/labs/device_drivers.html); [LDD3](https://lwn.net/Kernel/LDD3/) + [ported examples](https://github.com/martinezjavier/ldd3); [device tree](https://docs.kernel.org/devicetree/usage-model.html) | **LDD3's code targets 2.6.10** |
| [31](topics/31-networking-stack/) | Networking stack | [Monitoring and tuning the Linux networking stack](https://blog.packagecloud.io/monitoring-tuning-linux-networking-stack-receiving-data/) | [NAPI](https://docs.kernel.org/networking/napi.html); [scaling](https://docs.kernel.org/networking/scaling.html); [How to drop 10 million packets](https://blog.cloudflare.com/how-to-drop-10-million-packets/); [xdp-tutorial](https://github.com/xdp-project/xdp-tutorial) | packagecloud cites 3.13-era code |
| [32](topics/32-linking-and-loading/) | Linking, loading | [Position-independent code](https://eli.thegreenplace.net/2011/11/03/position-independent-code-pic-in-shared-libraries/) | [Ian Lance Taylor's linker series](https://lwn.net/Articles/276782/); [All about the PLT](https://maskray.me/blog/2021-09-19-all-about-procedure-linkage-table); [How to write shared libraries](https://akkadia.org/drepper/dsohowto.pdf) | Mostly 32-bit examples |
| [33](topics/33-tracing-and-ebpf/) | Tracing, eBPF | [What is eBPF?](https://ebpf.io/what-is-ebpf/) | [Linux tracing systems](https://jvns.ca/blog/2017/07/05/linux-tracing-systems/); [bpftrace one-liners](https://github.com/bpftrace/bpftrace/blob/master/docs/tutorial_one_liners.md); [BPF CO-RE](https://nakryiko.com/posts/bpf-portability-and-co-re/); [libbpf-bootstrap](https://github.com/libbpf/libbpf-bootstrap) | Runtime-compiled BCC tools are being superseded by libbpf CO-RE |
| [34](topics/34-performance-analysis/) | Performance | [The USE method](https://www.brendangregg.com/usemethod.html) | [Flame graphs](https://www.brendangregg.com/flamegraphs.html); [perf examples](https://www.brendangregg.com/perf.html); [Off-CPU analysis](https://www.brendangregg.com/offcpuanalysis.html); [The return of the frame pointers](https://www.brendangregg.com/blog/2024-03-17/the-return-of-the-frame-pointers.html) | — |
| [35](topics/35-virtualization/) | Virtualization | [OSTEP VMM appendix](https://pages.cs.wisc.edu/~remzi/OSTEP/vmm-intro.pdf) | [Using the KVM API](https://lwn.net/Articles/658511/) + [kvm-hello-world](https://github.com/dpw/kvm-hello-world); [KVM API](https://docs.kernel.org/virt/kvm/api.html); [virtio and vhost-net](https://www.redhat.com/en/blog/introduction-virtio-networking-and-vhost-net) | OSTEP's appendix predates VT-x/EPT |
| [36](topics/36-containers/) | Containers | [Liz Rice, Containers from scratch](https://www.youtube.com/watch?v=8fi7uSYlOdc) | [Namespaces in operation](https://lwn.net/Articles/531114/); [cgroup v2](https://docs.kernel.org/admin-guide/cgroup-v2.html); [overlayfs](https://docs.kernel.org/filesystems/overlayfs.html); [Linux containers in 500 lines](https://blog.lizzie.io/linux-containers-in-500-loc.html) | **Classic walkthroughs use cgroup v1** |
| [37](topics/37-os-security/) | OS security | [OSTEP security intro](https://pages.cs.wisc.edu/~remzi/OSTEP/security-intro.pdf) | [capabilities(7)](https://man7.org/linux/man-pages/man7/capabilities.7.html); [Seccomp BPF](https://docs.kernel.org/userspace-api/seccomp_filter.html); [Landlock](https://docs.kernel.org/userspace-api/landlock.html); [kernel self-protection](https://docs.kernel.org/security/self-protection.html); [Linux kernel defence map](https://github.com/a13xp0p0v/linux-kernel-defence-map) | Practise on [pwn.college](https://pwn.college/) |
| [38](topics/38-real-time-and-embedded/) | Real-time, embedded | [Kernel real-time docs](https://docs.kernel.org/core-api/real-time/index.html) | [Bootlin PREEMPT_RT slides](https://bootlin.com/doc/training/preempt-rt/preempt-rt-slides.pdf); [Buildroot manual](https://buildroot.org/downloads/manual/manual.html); [Zephyr kernel](https://docs.zephyrproject.org/latest/kernel/index.html) | PREEMPT_RT has been mainline since 6.12 |
| [39](topics/39-distributed-file-systems/) | Distributed FS | [OSTEP NFS](https://pages.cs.wisc.edu/~remzi/OSTEP/dist-nfs.pdf), [AFS](https://pages.cs.wisc.edu/~remzi/OSTEP/dist-afs.pdf) | [GFS](https://static.googleusercontent.com/media/research.google.com/en//archive/gfs-sosp2003.pdf); [Ceph](https://ceph.io/assets/pdfs/weil-ceph-osdi06.pdf); [Plan 9](https://9p.io/sys/doc/9.html); [Kleppmann's distributed systems lectures](https://www.youtube.com/playlist?list=PLeKd45zvjcDFUEv_ohr_HdUFe97RItdiB) | — |
| [40](topics/40-case-studies-and-the-frontier/) | Case studies, frontier | [xv6-riscv](https://github.com/mit-pdos/xv6-riscv) | [Rust in the kernel](https://docs.kernel.org/rust/index.html); [seL4 docs](https://docs.sel4.systems/); [FreeBSD architecture handbook](https://docs.freebsd.org/en/books/arch-handbook/); [XNU source](https://github.com/apple-oss-distributions/xnu); [Unikraft](https://unikraft.org/docs/concepts) | Rust in Linux is no longer experimental ([LWN](https://lwn.net/Articles/1049831/)) |

---

## 8. Papers

Read papers after the concepts. Start with the [SIGOPS Hall of Fame](https://www.sigops.org/awards/hof/), which honours
papers at least ten years old with lasting influence (★ below), then the recent frontier. Read some in pairs: threads
vs events, microkernel vs exokernel, FFS vs LFS.

**A first ten:** Lampson's *Hints*; the UNIX paper; THE; end-to-end arguments; Mesa monitors; the working set;
FFS with LFS; L4 with Exokernel; Xen; and Roscoe's 2021 keynote, *It's Time for Operating Systems to Rediscover
Hardware* ([video](https://www.usenix.org/conference/osdi21/presentation/fri-keynote)).

### Structure and design

* ★ Dijkstra, "The Structure of the 'THE'-Multiprogramming System" (SOSP 1967; CACM 1968) ([PDF](https://www.cs.utexas.edu/~EWD/ewd01xx/EWD196.PDF)).
* Corbató & Vyssotsky, "Introduction and Overview of the Multics System" (AFIPS 1965) ([multicians.org](https://multicians.org/fjcc1.html)); ★ Bensoussan, Clingen & Daley, "The Multics Virtual Memory" (CACM 1972).
* ★ Ritchie & Thompson, "The UNIX Time-Sharing System" (CACM 1974).
* Brinch Hansen, "The Nucleus of a Multiprogramming System" (CACM 1970).
* ★ Parnas, "On the Criteria To Be Used in Decomposing Systems into Modules" (CACM 1972).
* ★ Lampson, "Hints for Computer System Design" (SOSP 1983) ([PDF](https://www.cs.columbia.edu/~nieh/teaching/e6118_s00/papers/lampson_hint83.pdf)), and "Hints and Principles for Computer System Design" (2020) ([arXiv](https://arxiv.org/abs/2011.02455)).
* ★ Saltzer, Reed & Clark, "End-to-End Arguments in System Design" (TOCS 1984).
* Accetta et al., "Mach: A New Kernel Foundation for UNIX Development" (USENIX 1986).
* ★ Liedtke, "On µ-Kernel Construction" (SOSP 1995); Engler, Kaashoek & O'Toole, "Exokernel" (SOSP 1995); Bershad et al., "SPIN" (SOSP 1995).
* Pike et al., "Plan 9 from Bell Labs" (1995) ([9p.io](https://9p.io/sys/doc/9.html)).
* Hunt et al., "Singularity: Rethinking the Software Stack" (OSR 2007).
* ★ Baumann et al., "The Multikernel" (Barrelfish, SOSP 2009).
* ★ Klein et al., "seL4: Formal Verification of an OS Kernel" (SOSP 2009).
* Madhavapeddy et al., "Unikernels: Library Operating Systems for the Cloud" (ASPLOS 2013).
* Peter et al., "Arrakis: The Operating System is the Control Plane" and Belay et al., "IX" (OSDI 2014).
* Baumann et al., "A fork() in the road" (HotOS 2019).
* Zhang et al., "The Demikernel Datapath OS Architecture" (SOSP 2021).

### Concurrency

* Dijkstra, "Cooperating Sequential Processes" (EWD123, 1965) ([transcription](https://www.cs.utexas.edu/~EWD/transcriptions/EWD01xx/EWD123.html)).
* Hoare, "Monitors: An Operating System Structuring Concept" (CACM 1974); ★ Lampson & Redell, "Experience with Processes and Monitors in Mesa" (CACM 1980).
* ★ Lamport, "Time, Clocks, and the Ordering of Events in a Distributed System" (CACM 1978).
* Anderson et al., "Scheduler Activations" (SOSP 1991).
* Mellor-Crummey & Scott, "Algorithms for Scalable Synchronization on Shared-Memory Multiprocessors" (MCS locks, TOCS 1991).
* Herlihy, "Wait-Free Synchronization" (TOPLAS 1991); ★ Herlihy & Moss, "Transactional Memory" (ISCA 1993).
* Ousterhout, "Why Threads Are a Bad Idea" (1996), with von Behren, Condit & Brewer, "Why Events Are a Bad Idea" (HotOS 2003).
* McKenney & Slingwine, "Read-Copy Update" (1998).
* Boyd-Wickizer et al., "An Analysis of Linux Scalability to Many Cores" (OSDI 2010); Clements et al., "The Scalable Commutativity Rule" (SOSP 2013).

### Scheduling

* Waldspurger & Weihl, "Lottery Scheduling" (OSDI 1994).
* Stoica & Abdel-Wahab, "Earliest Eligible Virtual Deadline First" (tech report, 1995): the algorithm Linux adopted in 6.6.
* Liu & Layland, "Scheduling Algorithms for Multiprogramming in a Hard-Real-Time Environment" (JACM 1973); Sha, Rajkumar & Lehoczky, "Priority Inheritance Protocols" (IEEE ToC 1990).
* Lozi et al., "The Linux Scheduler: a Decade of Wasted Cores" (EuroSys 2016) ([PDF](https://people.ece.ubc.ca/sasha/papers/eurosys16-final29.pdf)).
* Ousterhout et al., "Shenango" (NSDI 2019).
* Humphries et al., "ghOSt: Fast & Flexible User-Space Delegation of Linux Scheduling" (SOSP 2021), and then [sched_ext](https://docs.kernel.org/scheduler/sched-ext.html) in mainline.

### Memory

* Belady, "A Study of Replacement Algorithms for a Virtual-Storage Computer" (IBM Sys. J. 1966).
* ★ Denning, "The Working Set Model for Program Behavior" (CACM 1968).
* ★ Rashid et al., "Machine-Independent Virtual Memory Management" (Mach VM, ASPLOS 1987).
* ★ Li & Hudak, "Memory Coherence in Shared Virtual Memory Systems" (TOCS 1989).
* Bonwick, "The Slab Allocator" (USENIX 1994); Bonwick & Adams, "Magazines and Vmem" (USENIX 2001).
* Navarro et al., "Practical, Transparent Operating System Support for Superpages" (OSDI 2002); Kwon et al., "Ingens" (OSDI 2016).
* ★ Waldspurger, "Memory Resource Management in VMware ESX Server" (OSDI 2002).
* Weiner et al., "TMO: Transparent Memory Offloading in Datacenters" (ASPLOS 2022); Maruf et al., "TPP: Transparent Page Placement for CXL-Enabled Tiered Memory" (ASPLOS 2023) ([arXiv](https://arxiv.org/abs/2206.02878)).
* Crotty, Leis & Pavlo, "Are You Sure You Want to Use MMAP in Your Database Management System?" (CIDR 2022) ([site](https://db.cs.cmu.edu/mmap-cidr2022/)).
* Kwon et al., "Efficient Memory Management for Large Language Model Serving with PagedAttention" (SOSP 2023).
* "CortenMM: Efficient Memory Management with Strong Correctness Guarantees" (SOSP 2025).

### File systems and storage

* ★ McKusick et al., "A Fast File System for UNIX" (TOCS 1984).
* ★ Rosenblum & Ousterhout, "The Design and Implementation of a Log-Structured File System" (TOCS 1992).
* ★ Patterson, Gibson & Katz, "A Case for Redundant Arrays of Inexpensive Disks (RAID)" (SIGMOD 1988).
* Hitz, Lau & Malcolm, "File System Design for an NFS File Server Appliance" (WAFL, 1994).
* Ganger et al., "Soft Updates" (TOCS 2000); Prabhakaran et al., "Analysis and Evolution of Journaling File Systems" (USENIX 2005).
* Bonwick et al., "The Zettabyte File System" (2003); Rodeh, Bacik & Mason, "BTRFS: The Linux B-Tree Filesystem" (TOS 2013); Mathur et al., "The new ext4 filesystem" (OLS 2007); Lee et al., "F2FS" (FAST 2015).
* Lu et al., "A Study of Linux File System Evolution" (FAST 2013).
* Pillai et al., "All File Systems Are Not Created Equal" (OSDI 2014) ([USENIX](https://www.usenix.org/conference/osdi14/technical-sessions/presentation/pillai)).
* ★ Chen et al., "Using Crash Hoare Logic for Certifying the FSCQ File System" (SOSP 2015).

### Distributed file systems

* Birrell & Nelson, "Implementing Remote Procedure Calls" (TOCS 1984).
* Sandberg et al., "Design and Implementation of the Sun Network Filesystem" (USENIX 1985).
* ★ Howard et al., "Scale and Performance in a Distributed File System" (AFS, TOCS 1988).
* ★ Gray & Cheriton, "Leases" (SOSP 1989); ★ Kistler & Satyanarayanan, "Disconnected Operation in the Coda File System" (TOCS 1992).
* ★ Ghemawat, Gobioff & Leung, "The Google File System" (SOSP 2003).
* Weil et al., "Ceph" (OSDI 2006); Aghayev et al., "File Systems Unfit as Distributed Storage Backends: Lessons from 10 Years of Ceph Evolution" (SOSP 2019).
* Burrows, "The Chubby Lock Service" (OSDI 2006); Ongaro & Ousterhout, "In Search of an Understandable Consensus Algorithm" (Raft, ATC 2014).

### I/O and networking

* McCanne & Jacobson, "The BSD Packet Filter" (USENIX 1993) ([PDF](https://www.tcpdump.org/papers/bpf-usenix93.pdf)): eBPF's ancestor.
* Mogul & Ramakrishnan, "Eliminating Receive Livelock in an Interrupt-Driven Kernel" (TOCS 1997): the idea behind NAPI.
* Pai, Druschel & Zwaenepoel, "Flash" (USENIX 1999); Welsh, Culler & Brewer, "SEDA" (SOSP 2001).
* ★ Kohler et al., "The Click Modular Router" (TOCS 2000).
* Soares & Stumm, "FlexSC: Exception-Less System Calls" (OSDI 2010): an ancestor of io_uring's design.
* Rizzo, "netmap" (USENIX ATC 2012); Jeong et al., "mTCP" (NSDI 2014).
* Høiland-Jørgensen et al., "The eXpress Data Path" (CoNEXT 2018).
* Axboe, "Efficient IO with io_uring" (2019) ([PDF](https://kernel.dk/io_uring.pdf)).
* Marty et al., "Snap: a Microkernel Approach to Host Networking" (SOSP 2019).
* ★ Dean & Barroso, "The Tail at Scale" (CACM 2013).

### Virtualization and containers

* Popek & Goldberg, "Formal Requirements for Virtualizable Third Generation Architectures" (CACM 1974).
* ★ Meyer & Seawright, "A Virtual Machine Time-Sharing System" (VM/370, IBM Sys. J. 1970).
* ★ Bugnion, Devine & Rosenblum, "Disco" (SOSP 1997).
* ★ Barham et al., "Xen and the Art of Virtualization" (SOSP 2003) ([PDF](https://www.cl.cam.ac.uk/research/srg/netos/papers/2003-xensosp.pdf)).
* ★ Dunlap et al., "ReVirt" (OSDI 2002).
* Adams & Agesen, "A Comparison of Software and Hardware Techniques for x86 Virtualization" (ASPLOS 2006).
* Kivity et al., "kvm: the Linux Virtual Machine Monitor" (OLS 2007).
* Soltesz et al., "Container-based Operating System Virtualization" (EuroSys 2007); Felter et al., "An Updated Performance Comparison of Virtual Machines and Linux Containers" (ISPASS 2015).
* Verma et al., "Large-scale Cluster Management at Google with Borg" (EuroSys 2015).
* Manco et al., "My VM is Lighter (and Safer) than your Container" (SOSP 2017); Young et al., "The True Cost of Containing: A gVisor Case Study" (HotCloud 2019).
* Agache et al., "Firecracker: Lightweight Virtualization for Serverless Applications" (NSDI 2020) ([USENIX](https://www.usenix.org/conference/nsdi20/presentation/agache)).

### Security

* Saltzer & Schroeder, "The Protection of Information in Computer Systems" (Proc. IEEE 1975) ([web](https://web.mit.edu/Saltzer/www/publications/protection/)).
* ★ Dennis & Van Horn, "Programming Semantics for Multiprogrammed Computations" (CACM 1966): capabilities.
* ★ Thompson, "Reflections on Trusting Trust" (CACM 1984).
* Levy, [*Capability-Based Computer Systems*](https://homes.cs.washington.edu/~levy/capabook/) (1984, free book).
* ★ Wahbe et al., "Efficient Software-Based Fault Isolation" (SOSP 1993); ★ Necula & Lee, "Safe Kernel Extensions Without Run-Time Checking" (OSDI 1996).
* Spencer et al., "The Flask Security Architecture" (USENIX Security 1999): SELinux's design.
* Watson et al., "Capsicum: Practical Capabilities for UNIX" (USENIX Security 2010); Watson et al., "CHERI" (IEEE S&P 2015).
* ★ Enck et al., "TaintDroid" (OSDI 2010).
* Gruss et al., "KASLR is Dead: Long Live KASLR" (KAISER, ESSoS 2017): the origin of KPTI.
* Lipp et al., "Meltdown" (USENIX Security 2018) and Kocher et al., "Spectre Attacks" (IEEE S&P 2019) ([meltdownattack.com](https://meltdownattack.com/)).

### Extensibility, safe languages and verification

* Levy et al., "The Case for Writing a Kernel in Rust" (APSys 2017); Levy et al., "Multiprogramming a 64kB Computer Safely and Efficiently" (Tock, SOSP 2017).
* Boos et al., "Theseus" (OSDI 2020) ([USENIX](https://www.usenix.org/conference/osdi20/presentation/boos)); Narayanan et al., "RedLeaf" (OSDI 2020).
* Li et al., "An Empirical Study of Rust-for-Linux" (USENIX ATC 2024, Best Paper) ([USENIX](https://usenix.org/conference/atc24/presentation/li-hongyu)).
* Gu et al., "CertiKOS" (OSDI 2016); Nelson et al., "Hyperkernel: Push-Button Verification of an OS Kernel" (SOSP 2017).
* Gershuni et al., "Simple and Precise Static Analysis of Untrusted Linux Kernel Extensions" (PREVAIL, PLDI 2019); Vishwanathan et al., "Sound, Precise, and Fast Abstract Interpretation with Tristate Numbers" (CGO 2022): eBPF verifier work.

### Reliability and bugs

* Chou et al., "An Empirical Study of Operating Systems Errors" (SOSP 2001); Palix et al., "Faults in Linux: Ten Years Later" (ASPLOS 2011).
* ★ Cadar, Dunbar & Engler, "KLEE" (OSDI 2008).
* ★ Glerum et al., "Debugging in the (Very) Large: Ten Years of Implementation and Experience" (Windows Error Reporting, SOSP 2009).

**Tracking the field:** SOSP (annual since 2024), OSDI, EuroSys, ASPLOS, FAST and NSDI proceedings, all free; their
best-paper lists are the quickest way in.

---

## 9. Staying current

* **Check which kernel a resource targets.** Key milestones: CFS → EEVDF (6.6, 2023); cgroup v2 as default (~2021–22);
  MGLRU (6.1); sched_ext and PREEMPT_RT (6.12, 2024); Rust no longer experimental (7.0, April 2026).
* **Versioned kernel documentation and LWN** are the textbooks for anything after Phase 4; kernelnewbies' change logs
  lag one release; LWN merge-window articles and Phoronix are fastest.
* **Use an LTS or current kernel for experiments** (6.12, 6.18, or mainline 7.x), in a VM you can crash: QEMU, or the
  Linux Kernel Labs environment.
* **Prefer free, maintained sources** (OSTEP, xv6, kernel docs, man pages) for facts, and books for structure and
  explanation.
