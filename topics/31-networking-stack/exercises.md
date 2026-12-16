# 31 · Exercises — The networking stack

---

## 🟢 Basic

### B1. Stream or datagram?

Two sends of 100 bytes and 200 bytes. What can the receiver's `recv` calls return over TCP? Over UDP?

<details>
<summary>Solution</summary>

**TCP:** any split of the 300 bytes in order: one read of 300, or 100 + 200, or 50 + 250, or many small reads. Boundaries
aren't preserved. **UDP:** exactly two datagrams, 100 and 200 bytes (each `recv` returns one whole datagram), possibly out
of order, possibly one or both lost.
</details>

### B2. Bandwidth × delay

A 1 Gb/s link with a 100 ms round-trip time. What's the minimum TCP window for full throughput? What throughput do you get
with a 64 KiB window?

<details>
<summary>Solution</summary>

BDP = 10⁹ b/s × 0.1 s = 10⁸ bits = **12.5 MB** in flight. With a 64 KiB window: 65,536 × 8 bits / 0.1 s ≈ **5.2 Mb/s**, about
0.5% of the link. That's why TCP window scaling and large buffers (auto-tuned up to `tcp_rmem`'s maximum) matter on
long-distance paths.
</details>

### B3. Which state?

`ss -tan` shows thousands of connections in `TIME_WAIT` on a client that makes many short HTTP requests, and new connections
start failing with `EADDRNOTAVAIL`. Explain and fix.

<details>
<summary>Solution</summary>

The client closes each connection first, so each one sits in **TIME_WAIT** for 60 s, holding its local ephemeral port for
that destination. Making thousands of connections per second to the same server exhausts the ephemeral port range
(~28,000 ports by default), so `connect` can't find a free local port.

**Fixes:** reuse connections (HTTP keep-alive, connection pools), which is the real solution; enable
`net.ipv4.tcp_tw_reuse` (safe for outgoing connections); widen `net.ipv4.ip_local_port_range`. Don't use the removed
`tcp_tw_recycle`.
</details>

---

## 🟡 Medium

### M1. Request/response latency

A client sends a 10-byte header and then a 200-byte body as two `write` calls, and waits for a response. Each request takes
~40 ms extra on a LAN. Explain the interaction, and fix it.

<details>
<summary>Solution</summary>

**Nagle + delayed ACK:** the first small write (the header) goes out immediately. The second (the body) is small, and
data is still unacknowledged, so Nagle holds it until the ACK arrives. The server, waiting for the full request, delays
its ACK (delayed ACK, up to ~40 ms on Linux, hoping to piggyback it on a response). Both wait: ~40 ms per request.

**Fixes:** send the request in **one** write (`writev` for header + body), or set `TCP_NODELAY` on the client, or use
`TCP_CORK`/`MSG_MORE` around the two writes so they're sent as one segment.
</details>

### M2. Dropped connections under load

During a traffic spike, clients see connection timeouts, but the server's CPU is at 40%. `nstat` shows `TcpExtListenOverflows`
and `TcpExtListenDrops` increasing. Explain and fix.

<details>
<summary>Solution</summary>

The **accept queue** is full: the kernel completes handshakes, but the application isn't calling `accept` fast enough (or
the queue is too small), so new connections are dropped, and clients retransmit their SYNs after a timeout (1 s, 3 s...).

**Fixes:**

- A larger backlog: `listen(fd, 4096)` **and** `net.core.somaxconn` (the backlog is capped by it).
- Accept faster: an event loop that drains `accept` until `EAGAIN` (topic 27), more acceptor threads, or `SO_REUSEPORT`
  with one listener per worker.
- Find why the acceptor is slow (blocked on something else in the same thread?).
- Under SYN floods, the separate SYN queue matters too (`net.ipv4.tcp_max_syn_backlog`, SYN cookies).
</details>

### M3. UDP packet loss

A UDP metrics collector loses 5% of packets at 200,000 packets per second. `/proc/net/snmp` shows `RcvbufErrors`
increasing. Explain and fix.

<details>
<summary>Solution</summary>

`RcvbufErrors` means datagrams arrived but the socket's **receive buffer was full**, so the kernel dropped them: the
application isn't reading fast enough to absorb bursts.

**Fixes:**

- A bigger receive buffer: `SO_RCVBUF` (up to `net.core.rmem_max`, or `SO_RCVBUFFORCE` as root).
- Read faster: batch with `recvmmsg` (many datagrams per system call), use several sockets with `SO_REUSEPORT` (the kernel
  spreads datagrams across them by hash), one per core.
- Check NIC-level drops too (`ethtool -S`, `softnet_stat`), and RSS so interrupt load is spread.
- Remember UDP has no backpressure: if the sender can outpace the receiver for long, loss is inevitable.
</details>

---

## 🔴 Advanced

### A1. An XDP program

Describe an XDP program that drops all UDP packets to port 9999 and counts them, and how it's loaded. Why is it so much faster
than an iptables rule doing the same?

<details>
<summary>Solution</summary>

**Program** (restricted C compiled to eBPF with clang): parse the Ethernet header, check `h_proto == ETH_P_IP`, parse the IP
header (checking every access against `data_end`, or the verifier rejects the program), check `protocol == IPPROTO_UDP`,
parse the UDP header, and if `dest == htons(9999)`, increment a per-CPU array map entry and return `XDP_DROP`; otherwise
`XDP_PASS`.

**Loading:** `ip link set dev eth0 xdp obj prog.o sec xdp`, or libbpf in a loader program, then read the counter map with
`bpftool map dump`.

**Why it's faster:** it runs in the driver's NAPI poll, **before** the kernel allocates an `sk_buff`, before GRO, routing,
netfilter and conntrack, often on the DMA buffer itself. An iptables rule runs much later, after all that per-packet work
has been done. XDP can drop tens of millions of packets per second per server, which is why it's used against DDoS
attacks (Cloudflare, Facebook's Katran).
</details>

### A2. Tune a 10 Gb/s file server

A file server on a 10 Gb/s link serves large files to distant clients (RTT 80 ms) and only reaches 2 Gb/s per client.
List what you'd check and tune, from the socket to the NIC.

<details>
<summary>Solution</summary>

1. **Window size:** BDP = 10 Gb/s × 0.08 s = 100 MB. Check that `tcp_rmem`/`tcp_wmem` maximums allow buffers that large on
   both sides (the client's receive buffer limits throughput too), with window scaling on.
2. **Congestion control:** CUBIC reacts badly to occasional random loss on long paths; try **BBR** (with the `fq` qdisc for
   pacing), and check retransmits (`ss -ti`, `nstat`).
3. **Zero-copy sending:** `sendfile`, or io_uring send zero-copy, to avoid copying file data through user space.
4. **Offloads:** TSO/GSO and GRO enabled (`ethtool -k`), checksum offload, a suitable MTU (jumbo frames on the LAN
   segment if possible).
5. **CPU and interrupts:** multi-queue with RSS spreading interrupts, IRQ affinity close to the application threads
   (NUMA, topic 20), and no single CPU saturated in softirq (topic 21).
6. **Disk and page cache:** confirm the bottleneck isn't storage (readahead, `iostat`).

Measure with `iperf3` (pure network) and the application, and change one thing at a time.
</details>
