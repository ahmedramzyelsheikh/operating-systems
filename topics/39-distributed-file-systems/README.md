# 39 · Distributed file systems

> A distributed file system makes storage on other machines look like local files. Doing so means confronting what a
> single machine never has to: partial failure, network delays, and many clients caching the same data. This topic
> follows the classic designs and the trade-offs each made: RPC; **NFS** (stateless servers, idempotent operations,
> close-to-open consistency); **AFS** (whole-file caching with callbacks); Plan 9's 9P; **GFS/HDFS** (a single master,
> huge chunks, replication, relaxed semantics for big-data workloads); **Ceph** (no central metadata lookup, CRUSH
> placement, RADOS); parallel file systems (Lustre); object storage (S3); and the consensus and erasure-coding
> machinery underneath modern systems. It ends with how to choose among them.
> No practical: the ideas here build on topics 23–26 (file systems) and 31 (networking). Try them with an NFS
> export between two VMs, or SSHFS (FUSE), as described in the exercises.

---

## 1. Why it's hard

```mermaid
flowchart LR
  C1[client A: cache] <-->|RPC over the network| S[(file server)]
  C2[client B: cache] <-->|RPC| S
  X["failures: server crash, client crash, lost or delayed messages, network partition"] -.-> S
```

The **eight fallacies of distributed computing** (the network is reliable, latency is zero, bandwidth is infinite...)
are exactly what a local file system gets to assume. A distributed file system must decide:

* **Transparency:** how much it looks like a local POSIX file system (names, semantics, failures).
* **Caching and consistency:** when does B see A's write? Local file systems give "a read sees the latest write"; that's
  expensive across machines.
* **Failure handling:** what does a client do when the server doesn't answer? What does a rebooted server remember?
* **Scale:** how many clients, files and bytes, and does one metadata server become the bottleneck?

## 2. Remote procedure calls

Distributed file systems are built on **RPC** (Birrell and Nelson, 1984): a client stub marshals arguments, sends a
request, and waits; a server stub unmarshals, calls the function, and returns the reply. Sun RPC with XDR encoding
underlies NFS. Modern equivalents are gRPC with Protocol Buffers.

The hard part is failure. If no reply arrives, did the request get lost, or did the reply? **At-least-once** semantics
(retry until answered) is only safe for **idempotent** operations; **at-most-once** needs the server to remember request
IDs (a duplicate request cache).

## 3. NFS: a stateless server

Sun's **NFS** (1985) chose simplicity for crash recovery: the NFSv2/v3 server keeps **no state about clients** between
requests.

* **File handles** instead of open files: a handle (volume ID, inode number, generation number) is everything the server
  needs. There's no `open` or `close` on the server; each `READ` carries handle, offset and count.
* **Idempotent operations:** `READ(handle, offset, count)` and `WRITE(handle, offset, data)` can be retried safely. (Not
  everything is: a retried `REMOVE` can fail with ENOENT the second time.)
* **Crash recovery is trivial:** the server reboots, and clients simply retry; nothing was lost because nothing was
  held. But writes must be **committed to stable storage before replying**, or a crash loses acknowledged data (v3 added
  `UNSTABLE` writes plus `COMMIT` to batch this).
* **Client caching:** clients cache blocks and attributes. **Close-to-open consistency**: on `close`, flush dirty data
  to the server; on `open`, check the file's modification time with the server (GETATTR) and invalidate stale cache.
  Between those points, two clients can see different data. Attribute caching (`actimeo`, ~3–60 s) is a further
  window of staleness.

```mermaid
sequenceDiagram
  participant A as client A
  participant S as NFS server
  participant B as client B
  A->>S: open: GETATTR (mtime t1)
  A->>A: write (cached locally)
  B->>S: open: GETATTR (t1), READ → old data
  A->>S: close: WRITE + COMMIT (mtime t2)
  B->>S: next open: GETATTR → t2 ≠ t1 → invalidate, READ → new data
```

**NFSv4** (2000; 4.1 2010; 4.2 2016) gave up statelessness for features: `OPEN`/`CLOSE` and locking in the protocol,
with **leases** to recover from client crashes (a client that doesn't renew loses its state); **delegations** (the
server lets a client cache a file aggressively and calls it back on conflict, as AFS does); compound operations (fewer
round trips); Kerberos security (RPCSEC_GSS); pNFS (parallel data paths); and server-side copy.

## 4. AFS: callbacks and whole-file caching

The Andrew File System (CMU, 1980s) was designed to **scale** to thousands of clients per server:

* **Whole-file caching** on the client's local disk: `open` fetches the entire file (if not cached); reads and writes
  are local; `close` sends it back if modified.
* **Callbacks:** the server promises to notify the client if the file changes. While a callback is held, the client
  uses its cache **without asking the server**. That eliminates the constant GETATTR traffic NFS needs, and is the key
  to AFS's scalability.
* **Semantics:** last writer (closer) wins, and other clients see changes at their next open after the callback break.
* **A global namespace** (`/afs/cellname/...`), volumes that can move between servers, and Kerberos authentication.

Callbacks make the server stateful, so crash recovery is harder: after a server reboot, clients must treat all
callbacks as broken and revalidate. Leases and delegations (NFSv4), and the token management of DCE/DFS and modern
systems, descend from this idea.

## 5. Plan 9 and 9P

Plan 9 (Bell Labs) took "everything is a file" across the network: every resource (windows, the network stack,
processes) is a file server speaking one small protocol, **9P**, and each process has its own **namespace** assembled with
`mount` and `bind`. Linux's per-process mount namespaces (topic 36) and `/proc` echo it; 9P itself lives on in v9fs,
QEMU's and WSL's file sharing (virtio-9p, Plan 9 shares).

## 6. GFS and HDFS: built for big data

The Google File System (2003), and HDFS (Hadoop) modelled on it, threw away POSIX compatibility to fit one workload:
huge files, written once by appending and read sequentially by batch jobs, on thousands of cheap machines where
failure is constant.

```mermaid
flowchart TB
  CL[client] -->|"1. which chunks / servers for file X, chunk i?"| M["master (NameNode): namespace, file → chunk map, chunk locations, leases (all in RAM, + operation log)"]
  M -->|2. chunk handle + replica locations| CL
  CL -->|3. read/write data directly| CS1[chunkserver 1]
  CL --> CS2[chunkserver 2]
  CL --> CS3[chunkserver 3]
  CS1 -.->|heartbeats, chunk reports| M
```

* **A single master** holds all metadata in memory, and logs operations, which keeps the design simple. Clients get
  chunk locations from it once, then move data directly to and from chunkservers, so it isn't on the data path.
* **Big chunks** (64 MB; HDFS blocks 128 MB): little metadata, few master interactions.
* **Replication** (3 copies, across racks); the master re-replicates when a chunkserver dies.
* **Leases and a primary:** the master grants a lease to one replica, the primary, which orders all mutations to the
  chunk. Data is pushed along a chain of replicas, separating data flow from control flow.
* **Relaxed consistency:** **record append** is atomic *at least once*. Retries can leave duplicates or padding, which
  applications must tolerate (checksums, unique IDs).
* **Limits that showed later:** the single master's RAM caps the number of files; it's a single point of failure (HDFS
  added standby NameNodes with a shared edit log); and big chunks suit batch jobs, not latency-sensitive ones. Google's
  successor **Colossus** distributes metadata in Bigtable and uses Reed-Solomon erasure coding.

## 7. Ceph: no central lookup

**Ceph** (Weil et al., 2006) removes the central allocation table:

* **RADOS:** a reliable object store made of many **OSDs** (object storage daemons, one per disk) that replicate,
  detect failures, and recover among themselves.
* **CRUSH:** a deterministic, pseudo-random placement function. Any client computes `object → placement group → list of
  OSDs` from the object's name and the **cluster map**: no lookup table, and no metadata server on the data path. When
  disks are added, CRUSH moves only a proportional share of data.
* **Monitors** (a small Paxos cluster) maintain the cluster map.
* Three interfaces on RADOS: **RBD** (block devices for VMs), **RGW** (an S3/Swift-compatible object gateway), and
  **CephFS** (POSIX, with a cluster of metadata servers that partition the directory tree dynamically).
* **BlueStore** stores objects directly on raw devices, not on a local file system, avoiding double journaling (topic 25).

## 8. Parallel file systems and object storage

* **HPC parallel file systems** (Lustre, IBM Storage Scale/GPFS, BeeGFS): files are **striped** across many object
  storage targets, so thousands of compute nodes can read and write one file at hundreds of GB/s. Metadata servers are
  separate. They offer POSIX semantics with distributed lock managers.
* **Object storage** (Amazon S3, Google Cloud Storage, Azure Blob, MinIO, Ceph RGW): a flat namespace of buckets and keys,
  whole-object PUT/GET over HTTP, no partial overwrite, and no rename. S3 became **strongly consistent** for reads after
  writes in December 2020. It's cheap and massively scalable, and it's now the storage layer underneath data lakes
  (Parquet, Iceberg, Delta) and many databases. "S3 as a file system" (s3fs, Mountpoint for S3) emulates POSIX partially.

## 9. The machinery underneath

* **Consensus** (Paxos, Raft) keeps replicated metadata consistent: Chubby (GFS's lock service) and ZooKeeper (HDFS HA),
  Ceph monitors, etcd. Quorums of 2f+1 nodes tolerate f failures.
* **Leases:** time-bounded locks that expire if the holder crashes, so the system can recover without waiting forever.
  They need bounded clock drift.
* **Erasure coding:** instead of 3 replicas (200% overhead), Reed-Solomon RS(6,3) stores 6 data and 3 parity fragments
  (50% overhead) and survives any 3 losses, at the cost of more network and CPU to reconstruct (topic 22's RAID 6, across
  machines).
* **CAP and PACELC:** during a partition, choose consistency or availability; otherwise, choose latency or consistency.
  NFS with hard mounts chooses consistency (clients hang); weakly consistent systems choose availability.
* **Failure detection:** heartbeats and timeouts can't distinguish a dead node from a slow one, so systems fence the old
  node (STONITH, lease expiry, epoch numbers) before handing its work to another.

## 10. Choosing

| Need | Choose |
|---|---|
| Shared home directories, POSIX, a LAN | NFSv4.x (or SMB 3 in Windows environments) |
| Analytics on huge files, append-mostly | HDFS, or object storage + a table format |
| VM and container block storage, plus objects, plus files | Ceph |
| HPC: one huge file, thousands of writers | Lustre, GPFS |
| Internet-scale, cheap, immutable blobs | S3-style object storage |
| Mounting remote files casually | SSHFS (FUSE), rclone mount |

## 11. Pitfalls

* **Assuming local semantics:** `rename` atomicity, `O_APPEND`, file locks, `mmap` coherence, and `fsync` behaviour
  differ on NFS and FUSE file systems. SQLite on NFS is a famous source of corruption (lock and cache semantics).
* **Soft mounts** (NFS returns EIO after a timeout) can silently corrupt data in applications that don't check errors;
  hard mounts hang instead.
* **Metadata-heavy workloads** (millions of small files, `ls -l` on huge directories) hammer metadata servers.
* **Stale caches:** attribute caching hides updates for seconds; build systems comparing mtimes across clients get
  confused.
* **Clock skew** breaks leases, Kerberos, and mtime comparisons: run NTP/PTP everywhere.

## 12. Check your understanding

1. Why did NFSv2/v3 choose a stateless server, and what did that require of operations and writes?
2. Explain close-to-open consistency. What can a second client observe while a file is open elsewhere?
3. How do AFS callbacks reduce server load compared with NFS, and what do they cost?
4. Why does GFS separate the control path (master) from the data path, and why are chunks so large?
5. How does CRUSH let a Ceph client find data without asking a metadata server?
6. Compare 3-way replication with RS(6,3) erasure coding.

## References

* OSTEP chapters "Distributed Systems", "Sun's Network File System (NFS)", "The Andrew File System (AFS)".
* Birrell and Nelson, "Implementing Remote Procedure Calls" (TOCS, 1984); Sandberg et al., "Design and Implementation of
  the Sun Network Filesystem" (USENIX 1985); Howard et al., "Scale and Performance in a Distributed File System" (TOCS
  1988, AFS); Pike et al., "Plan 9 from Bell Labs" (1995).
* Ghemawat, Gobioff and Leung, "The Google File System" (SOSP 2003); Shvachko et al., "The Hadoop Distributed File
  System" (MSST 2010); Weil et al., "Ceph: A Scalable, High-Performance Distributed File System" (OSDI 2006) and "CRUSH"
  (SC 2006); Aghayev et al., "File Systems Unfit as Distributed Storage Backends: Lessons from 10 Years of Ceph
  Evolution" (SOSP 2019).
* Burrows, "The Chubby Lock Service" (OSDI 2006); Ongaro and Ousterhout, "In Search of an Understandable Consensus
  Algorithm" (Raft, USENIX ATC 2014); Gray and Cheriton, "Leases" (SOSP 1989).
* RFC 1813 (NFSv3), RFC 8881 (NFSv4.1), RFC 7862 (NFSv4.2); Kleppmann, *Designing Data-Intensive Applications*, 2nd ed.
  (2025); MIT 6.5840 (Distributed Systems) lectures and labs.
