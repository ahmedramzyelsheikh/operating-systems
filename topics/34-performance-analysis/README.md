# 34 · Performance analysis

> "It's slow" is the most common performance report and the least useful. Performance analysis turns it into a precise
> answer: which resource is the bottleneck, and why. This topic covers the vocabulary (latency, throughput, utilization,
> saturation, percentiles), the laws that tie them together (Little's law, Amdahl's law, queueing), the methods that
> stop you guessing (**USE**, RED, workload characterization, drill-down), and the Linux tools behind them: the
> 60-second checklist, `/proc`, PSI, `perf stat`, `perf record`, flame graphs, off-CPU analysis, and how to benchmark
> without fooling yourself.
> Practical: `usecheck`, the USE method on `/proc` in one command, and a sampling profiler built the way perf works
> (a CPU-time timer, the interrupted program counter, symbol lookup), which finds the hot spot in a test program.

---

## 1. Vocabulary

| Term | Meaning | Example |
|---|---|---|
| **Latency** | Time for one operation, including waiting | 12 ms per request |
| **Throughput** | Operations per unit time | 8,000 requests/s |
| **Utilization** | Share of time a resource was busy (or share of its capacity used) | disk busy 85% of the time |
| **Saturation** | Work the resource can't serve yet: queued or waiting | run queue of 12 on 4 CPUs |
| **Errors** | Failed operations, retries, drops | TCP retransmits, disk I/O errors |
| **Percentiles** | p50 is the median; p99 is the latency that 1% of requests exceed | p50 2 ms, p99 80 ms |

**Averages hide the tail.** With 100 backend calls per page, the page waits for the slowest call: most pages see a
backend's p99. Report latency as a distribution (percentiles, histograms, heat maps), never as a single mean.

## 2. The laws

* **Little's law:** L = λ × W (the number in the system = arrival rate × time in system). 1,000 requests/s at 50 ms
  each means about 50 requests in flight: so 50 threads, or 50 database connections.
* **Utilization and queueing:** for a simple queue (M/M/1), the response time is R = S / (1 − U), where S is the service
  time and U the utilization. At 50% busy, requests take 2× the service time; at 90%, 10×; at 99%, 100×. Latency
  explodes long before 100%: that's why saturation, not just utilization, matters.
* **Amdahl's law:** if a fraction p of the work is parallelisable, n CPUs give a speed-up of at most 1 / ((1 − p) + p/n).
  With p = 0.95, even infinite CPUs give at most 20×. Contended locks (topic 10) put work in the serial part.
* **Universal Scalability Law** (Gunther) adds a coherence term: past some point, adding CPUs makes throughput
  *fall*, because of cache-line traffic and lock contention.

```mermaid
xychart-beta
  title "Response time vs utilization (M/M/1, S = 1)"
  x-axis "utilization %" [10, 30, 50, 70, 80, 90, 95]
  y-axis "response time (× service time)" 0 --> 20
  line [1.1, 1.4, 2, 3.3, 5, 10, 20]
```

## 3. Methods: don't guess

**Anti-methods** to avoid: the *streetlight* method (using familiar tools rather than the right ones), *random change*
(tweak settings until it seems better), and *blame someone else* ("it must be the network").

### The USE method

For **every resource**, check **U**tilization, **S**aturation and **E**rrors (Brendan Gregg):

| Resource | Utilization | Saturation | Errors |
|---|---|---|---|
| CPU | `mpstat -P ALL`, `/proc/stat` | run queue > CPUs (`vmstat` r), **PSI cpu** | machine checks (rare) |
| Memory | used vs available (`free`, `MemAvailable`) | swapping (`vmstat` si/so), **PSI memory**, major faults, OOM kills | `dmesg` OOM, ECC errors |
| Disk | `iostat -x` %util | `aqu-sz` > 1, await growing, **PSI io** | `/sys/block/*/device/ioerr_cnt`, `dmesg` |
| Network | throughput vs link speed (`sar -n DEV`) | drops, `nstat` overflows, socket backlog | `ip -s link` errors, retransmits |
| Locks, threads | hold time, thread pool busy | waiters, queue lengths | timeouts |

USE quickly rules resources in or out, and works for anything with a queue, including software resources like thread
pools and connection pools. The practical's `usecheck` automates the table from `/proc`.

### Other methods

* **RED** (for services): **R**ate, **E**rrors, **D**uration of requests: the user's view, complementing USE's resource
  view.
* **Workload characterization:** *who* causes the load (which client, process, user), *why* (code path), *what* (the
  request mix, sizes), *how* it changes over time. Often the fix is eliminating unnecessary work.
* **Drill-down analysis:** start at the top (the system), find the busiest component, and go one level deeper, until the
  root cause appears.
* **Latency analysis:** break a slow request's time into its parts (queueing, CPU, I/O, lock waits).
* **Scientific method:** form a hypothesis, predict, test with a measurement, and repeat.

## 4. The first 60 seconds

```bash
uptime                     # load averages: is load rising or falling?
dmesg -T | tail            # OOM kills, I/O errors, TCP drops
vmstat 1                   # r (run queue), si/so (swap), us/sy/wa/st (CPU split)
mpstat -P ALL 1            # one hot CPU = a single-threaded bottleneck
pidstat 1                  # which processes use the CPU
iostat -xz 1               # %util, aqu-sz, r_await/w_await per device
free -m                    # available memory
sar -n DEV 1               # network throughput
sar -n TCP,ETCP 1          # connections, retransmits
cat /proc/pressure/*       # PSI: share of time tasks stalled on cpu, memory, io
top / htop                 # overview
```

**Load average** on Linux counts runnable **and** uninterruptible (D-state, typically waiting for disk) tasks, so a high
load doesn't necessarily mean CPU saturation. **PSI** (pressure stall information, since 4.20) measures directly: "some"
is the share of time at least one task was stalled waiting for the resource, "full" is the share when all non-idle tasks
were. PSI drives systemd-oomd and Android's low-memory killer.

## 5. CPU: profiling

```mermaid
flowchart LR
  T["timer or counter overflow (e.g. 99 Hz or every 100k cycles)"] --> I[interrupt]
  I --> S[record PC + stack trace]
  S --> B[(buffer in kernel)]
  B --> R["perf report: samples per function"]
  R --> F["flame graph: stacks merged, width = samples"]
```

* **`perf stat`** counts events for a command: task-clock, context switches, page faults, and hardware counters
  (cycles, instructions, cache misses, branch misses). **IPC** (instructions per cycle) tells you whether the CPU is
  doing work (IPC > 1) or stalled on memory (IPC < 1, topic 02).
* **`perf record -F 99 -g`** samples stacks; **`perf report`** shows where time went; **`perf top`** does it live.
* **Flame graphs** (Brendan Gregg): each box is a function, its width is the share of samples, and children sit on top of
  their callers. Look for wide plateaus.
* **Off-CPU analysis:** CPU profiles only show time *on* CPU. Time spent blocked (I/O, locks, sleeps) needs off-CPU
  profiling (`offcputime` from BCC/libbpf-tools, built on scheduler tracepoints, topic 33). On-CPU plus off-CPU covers all
  of a thread's time.
* **Frame pointers:** stack walking needs frame pointers or DWARF/ORC unwinding. Fedora (38) and Ubuntu (24.04) now build
  packages with `-fno-omit-frame-pointer` so profilers get full stacks.

The practical's profiler shows the mechanism: `ITIMER_PROF` sends SIGPROF every slice of CPU time, the handler records
the interrupted PC from the signal context, and `dladdr` maps addresses to functions. On a test with a 3:1 split of work,
it attributes ~75% of samples to the heavy function. It also shows a limit: CPU-time timers fire on scheduler ticks
(250 Hz on a `HZ=250` kernel), whatever rate you ask for. perf uses hardware performance counters and hrtimers to avoid
that limit.

## 6. Memory, disk and network in brief

* **Memory:** watch `MemAvailable`, not `MemFree` (the page cache is reclaimable, topic 26). Saturation means reclaim:
  `vmstat` si/so, `sar -B` (pgscank/pgscand), PSI memory, major faults. `smem` or `/proc/<pid>/smaps_rollup` gives PSS
  (topic 20).
* **Disk:** `iostat -x`: `r_await`/`w_await` (latency including queueing), `aqu-sz` (average queue), `%util` (busy time).
  On SSD and NVMe, %util near 100% doesn't mean saturated, because they serve many requests in parallel: watch latency
  and queue depth instead. `biolatency` gives the distribution.
* **Network:** throughput vs link speed, `ss -tin` (per-socket RTT, cwnd, retransmits), `nstat` (kernel counters such as
  ListenOverflows), `ip -s link` (errors, drops).

## 7. Benchmarking without fooling yourself

* **Know what you measure:** is the benchmark CPU-bound, cache-bound, or I/O-bound? Run `usecheck`, or `perf stat`,
  *while it runs* (active benchmarking).
* **Warm-up** (caches, JIT, page faults); **steady state**; **enough repetitions**, reporting the variance.
* **Hidden variables:** CPU frequency scaling and turbo, thermal throttling, noisy neighbours (steal time in VMs), NUMA
  placement, ASLR alignment effects, the page cache (cold vs warm).
* **Compilers delete benchmarks:** a result that's never used can be optimised away (hence the practical's `volatile
  sink`).
* **Coordinated omission:** a load generator that waits for each response before sending the next under-reports tail
  latency during stalls; use open-loop generators (wrk2, k6 with arrival rates).
* **Micro vs macro:** a 10× faster function that accounts for 1% of the time saves at most 1% (Amdahl).

## 8. Pitfalls

* **Tuning before measuring:** every change should follow from a measurement and be checked by another.
* **Average latency and average utilization** over long intervals hide bursts: a 60-second average of 50% may be 100% for
  30 seconds.
* **Reading load average as CPU load** (it includes D-state tasks).
* **Profiling without symbols or stacks** (stripped binaries, missing frame pointers), so profiles say `[unknown]`.
* **Observer effect:** strace slows the target; high-frequency sampling costs CPU. Prefer sampling and in-kernel
  aggregation (eBPF).

## 9. Check your understanding

1. State Little's law and use it to size a connection pool.
2. Why does latency rise sharply as utilization approaches 100%?
3. Apply the USE method to a disk. What do you check for each letter?
4. What's the difference between a CPU profile and an off-CPU profile?
5. How does a sampling profiler work, and what limits its accuracy?
6. List three ways a benchmark can mislead.

## 10. Practical

`practical/` (`make test`):

| File | Shows |
|---|---|
| `use.h` | parsers for `/proc/stat` (CPU ticks, `procs_running`), `/proc/meminfo`, `/proc/vmstat`, `/proc/pressure/*` (PSI), `/proc/diskstats` (%util, aqu-sz), `/proc/net/dev`, and a USE verdict |
| `usecheck.c` | the USE table for CPU, memory, every disk and network interface, with verdicts and next steps |
| `test_use.c` | parsers on fixed lines; live: one spinner per CPU raises utilization to ~100% and our CPU time ≈ threads × seconds; three per CPU leave utilization the same but add **saturation**: a run queue above the CPU count and CPU PSI stalls (~90% vs ~1%) |
| `prof.h`, `profile.c` | a sampling profiler (`ITIMER_PROF`, the PC from `ucontext`, `dladdr`), and a flat profile of a parse/hash/sort program |
| `test_prof.c` | with a 3:1 split of work, the hot function gets ~75% of samples |
| `test.sh` | with perf: `perf stat` and `perf record`/`perf report` on the same program (skips otherwise) |

```bash
make -C topics/34-performance-analysis/practical test
topics/34-performance-analysis/practical/bin/usecheck 2
topics/34-performance-analysis/practical/bin/profile
sudo perf stat -e cycles,instructions,cache-misses topics/34-performance-analysis/practical/bin/profile
```

## References

* Brendan Gregg, *Systems Performance: Enterprise and the Cloud*, 2nd ed. (2020): the reference for this topic; and
  brendangregg.com: "The USE Method", "Linux Performance Analysis in 60,000 Milliseconds", "Flame Graphs", "Off-CPU
  Analysis", "Linux perf Examples".
* Raj Jain, *The Art of Computer Systems Performance Analysis* (1991): methodology, statistics, queueing.
* Neil Gunther, *Guerrilla Capacity Planning* (2007): the Universal Scalability Law.
* Denis Bakhvalov, *Performance Analysis and Tuning on Modern CPUs*, 2nd ed. (2024, free online).
* docs.kernel.org: "PSI - Pressure Stall Information", "/proc/stat", "I/O statistics fields"; `man 1 perf-stat`,
  `perf-record`; perf wiki (perfwiki.github.io).
* Gil Tene, "How NOT to Measure Latency" (talk, on coordinated omission).
