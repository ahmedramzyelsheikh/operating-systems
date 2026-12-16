# 31 · The networking stack

> The kernel's network stack turns `send` and `recv` on a socket into packets on a wire and back, implementing TCP's
> reliability and congestion control, IP routing, and the driver interface, while sharing the CPU fairly with
> everything else. This topic follows a packet down and up the Linux stack: sockets and their buffers, TCP (the
> handshake, stream semantics, flow and congestion control, TIME_WAIT), UDP, `sk_buff`, the driver layer (NAPI, GRO/GSO,
> multi-queue NICs with RSS), netfilter, and the fast paths that bypass parts of it (**XDP**, AF_XDP, kernel bypass).
> Practical: tests on loopback showing that TCP is a byte stream (three sends arrive as one read) and how framing fixes
> it, half-close, `ECONNREFUSED`, UDP datagram boundaries and truncation, `SO_SNDBUF` doubling, and `TCP_INFO`.

---

## 1. Down the stack

```mermaid
flowchart TB
  APP["application: send(fd, buf, len)"] --> SOCK["socket layer: copy into the socket's send buffer (sk_buffs)"]
  SOCK --> TCP["TCP: segment, sequence numbers, retransmit timers,<br/>congestion window, checksums (often offloaded)"]
  TCP --> IP["IP: routing (FIB lookup), fragmentation, netfilter OUTPUT/POSTROUTING"]
  IP --> NEIGH["neighbour (ARP/NDP): next hop's MAC"]
  NEIGH --> QDISC["traffic control (qdisc: fq, fq_codel) — queueing, pacing"]
  QDISC --> DRV["driver: map to a TX ring descriptor (DMA), ring the doorbell"]
  DRV --> NIC[(NIC → wire)]
```

On receive, the path reverses: the NIC DMAs the frame into a ring buffer and raises an interrupt; the driver's **NAPI**
poll function pulls frames off the ring in batches (topic 21); **GRO** merges consecutive TCP segments into bigger ones;
IP validates and routes (netfilter PREROUTING/INPUT); TCP processes acknowledgements, reorders, and appends data to the
socket's receive queue; and the application's `recv` copies it out (waking it if it was blocked).

Every packet is an **`sk_buff`**: a buffer plus metadata (protocol headers' offsets, the device, timestamps), designed so
headers can be added or stripped by moving pointers instead of copying data.

## 2. Sockets

| Type | Protocol | Semantics |
|---|---|---|
| `SOCK_STREAM` | TCP (or UNIX) | Reliable, ordered **byte stream**; connection-oriented |
| `SOCK_DGRAM` | UDP (or UNIX) | **Datagrams**: boundaries preserved; unreliable and unordered over IP |
| `SOCK_SEQPACKET` | SCTP, UNIX | Reliable, ordered messages |
| `SOCK_RAW` | IP, ICMP | Build headers yourself (ping, traceroute; needs `CAP_NET_RAW`) |

The server sequence is `socket` → `bind` → `listen` → `accept`, and the client's is `socket` → `connect`. The kernel
does the three-way handshake: completed connections wait in the **accept queue** (sized by `listen`'s backlog and
`net.core.somaxconn`) until the application accepts them.

## 3. TCP semantics

**A byte stream, not messages.** TCP delivers bytes in order, with no boundaries: the practical sends "one", "two", "three",
and one `read` returns "onetwothree". Conversely, one large send can arrive in several reads. Applications must **frame**
their messages (a length prefix, as in the practical's `send_msg`/`recv_msg`, or delimiters like HTTP/1.1's headers).

**Connection lifecycle:**

```mermaid
stateDiagram-v2
  [*] --> SYN_SENT: connect()
  SYN_SENT --> ESTABLISHED: SYN+ACK received
  [*] --> LISTEN: listen()
  LISTEN --> ESTABLISHED: SYN, SYN+ACK, ACK
  ESTABLISHED --> FIN_WAIT: close()/shutdown (we send FIN)
  ESTABLISHED --> CLOSE_WAIT: peer's FIN received
  CLOSE_WAIT --> LAST_ACK: close()
  FIN_WAIT --> TIME_WAIT: peer's FIN received
  TIME_WAIT --> [*]: after 2×MSL (60 s on Linux)
  LAST_ACK --> [*]
```

* **Half-close:** `shutdown(fd, SHUT_WR)` sends a FIN ("I'm done sending") but keeps receiving: the practical's server
  reads EOF, then still sends "bye" to the client (its socket is in `CLOSE_WAIT`, state 8 in `TCP_INFO`).
* **TIME_WAIT:** the side that closes first keeps the connection's 4-tuple for 60 s, so delayed packets from the old
  connection can't be mistaken for a new one. Servers set `SO_REUSEADDR` so they can restart and bind while old
  connections are in TIME_WAIT.
* **RST:** a SYN to a port with no listener gets a reset, so `connect` fails with `ECONNREFUSED` (checked in the
  practical). Writing to a connection the peer has reset gives `EPIPE`/`SIGPIPE` (topic 06).

**Flow control:** the receiver advertises a **window** (free space in its receive buffer); the sender never has more
unacknowledged data in flight than that. **Congestion control:** the sender also limits itself to a **congestion
window** (cwnd) that grows while the network delivers and shrinks on loss or delay. Linux's default is **CUBIC**; **BBR**
(Google) models bandwidth and RTT instead of reacting to loss (`sysctl net.ipv4.tcp_congestion_control`). `TCP_INFO`
exposes the RTT, cwnd, retransmits and more per socket (`ss -ti` shows it for all connections).

**Nagle's algorithm** delays small writes while earlier data is unacknowledged, which can add latency for
request/response protocols: `TCP_NODELAY` disables it. `TCP_CORK`/`MSG_MORE` do the opposite (batch on purpose).

## 4. Buffers

Each socket has a **send buffer** and a **receive buffer**. `send` blocks (or returns `EAGAIN`) when the send buffer is
full, which is how backpressure from a slow receiver reaches the application. Linux **doubles** the value set with
`SO_SNDBUF`/`SO_RCVBUF`, to account for its bookkeeping overhead (the practical sets 64 KiB, and reads back 128 KiB), and
auto-tunes buffers within `net.ipv4.tcp_rmem`/`tcp_wmem`. For high bandwidth × delay paths, buffers must hold at least
bandwidth × RTT (10 Gb/s × 50 ms = 62.5 MB).

## 5. UDP

UDP keeps **datagram boundaries** (each `send` is one `recv`) and adds only ports and a checksum: no connection, no
ordering, no retransmission, no congestion control. A datagram larger than the receive buffer is **truncated** (the rest
is discarded); `MSG_TRUNC` reports the real size (the practical's 15-byte datagram read into 6 bytes). DNS, real-time
media, games, and **QUIC** (HTTP/3, which implements reliability and congestion control in user space over UDP) use it.

## 6. Making it fast

| Technique | Where | What |
|---|---|---|
| **NAPI** | Driver | Interrupt once, then poll the RX ring in batches (topic 21) |
| **RSS / multi-queue** | NIC | Hash flows to per-CPU queues with their own interrupts, so CPUs work in parallel |
| **GRO / GSO / TSO** | Stack + NIC | Merge received segments / let the NIC split large sends into segments: fewer per-packet costs |
| **Checksum offload** | NIC | Hardware computes TCP/IP checksums |
| **Zero-copy** | Socket | `sendfile`, `MSG_ZEROCOPY`, io_uring zero-copy send/receive (topic 27) |
| **busy polling** | Socket | `SO_BUSY_POLL`: spin on the device queue for the lowest latency |
| **XDP** | Driver | Run an eBPF program on each packet **before** an `sk_buff` is allocated: drop, redirect or rewrite at tens of millions of packets per second (DDoS mitigation, load balancers like Katran and Cilium) |
| **AF_XDP** | Socket | Deliver selected packets straight to user space through shared rings |
| **Kernel bypass** | User space | DPDK drivers poll the NIC directly from user space (topic 21), at the cost of all kernel services |

## 7. Netfilter, namespaces and tools

* **Netfilter** hooks (PREROUTING, INPUT, FORWARD, OUTPUT, POSTROUTING) implement firewalls and NAT (`nftables`, the
  older `iptables`), and connection tracking (`conntrack`).
* **Network namespaces** give containers their own interfaces, routing tables and firewall rules, connected by `veth`
  pairs and bridges (topic 36).
* **Tools:** `ss -tanpi` (sockets with TCP info), `ip addr`/`ip route`/`ip -s link`, `ethtool -S` (NIC statistics, drops),
  `nstat`/`netstat -s` (protocol counters: retransmits, overflows), `tcpdump`/`wireshark`, `/proc/net/softnet_stat`
  (per-CPU drops), and BPF tools such as `tcpretrans` and `tcplife`.

## 8. Pitfalls

* **Assuming one `recv` per `send`** on TCP.
* **Ignoring partial `send`s** on non-blocking sockets (topic 27).
* **Small writes with Nagle on** in latency-sensitive request/response protocols, or the opposite: `TCP_NODELAY` everywhere
  causing many tiny packets.
* **A full accept queue** under load (SYNs dropped: check `nstat` for `ListenOverflows`).
* **Undersized buffers** on high-latency links, which limits throughput to window / RTT.
* **Running out of ephemeral ports** with many short outgoing connections (TIME_WAIT on the client side): reuse
  connections (keep-alive, pools).

## 9. Check your understanding

1. Trace a `send` from the socket buffer to the NIC, naming each layer.
2. Why can three `send`s arrive in one `recv`? How do applications delimit messages?
3. What do half-close and TIME_WAIT do?
4. What's the difference between flow control and congestion control?
5. What does XDP change about packet processing, and why is it fast?
6. Which counters would you check if a server is dropping incoming connections?

## 10. Practical

`practical/` (`make test`):

| File | Shows |
|---|---|
| `test_net.c` | an ephemeral port from `bind(0)`; three sends read as "onetwothree"; length-prefixed framing; `shutdown(SHUT_WR)` with a reply after EOF; `TCP_INFO` (state, RTT, cwnd, MSS); `ECONNREFUSED`; `SO_SNDBUF` doubled; UDP boundaries and `MSG_TRUNC` |

```bash
make -C topics/31-networking-stack/practical test
ss -tanpi | head; nstat -az | grep -i -e retrans -e overflow
```

## References

* W. Richard Stevens, Bill Fenner & Andrew Rudoff, *UNIX Network Programming, Vol. 1*, 3rd ed.; Kerrisk, *TLPI*, ch. 56–61.
* packagecloud, "Monitoring and Tuning the Linux Networking Stack: Receiving Data / Sending Data" (based on older kernel
  code, still the best end-to-end walkthrough).
* docs.kernel.org: "Networking" (NAPI, scaling: RSS/RPS/RFS/XPS, segmentation offloads), "AF_XDP".
* Toke Høiland-Jørgensen et al., "The eXpress Data Path" (CoNEXT 2018).
* Neal Cardwell et al., "BBR: Congestion-Based Congestion Control" (*ACM Queue*, 2016).
* Cloudflare blog: posts on SYN floods, TIME_WAIT, and XDP-based DDoS mitigation.
* `man 7 tcp`, `man 7 udp`, `man 7 socket`, `man 8 ss`.
