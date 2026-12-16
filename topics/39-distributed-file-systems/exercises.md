# 39 · Exercises — Distributed file systems

---

## 🟢 Basic

### B1. Idempotent or not?

Which NFS operations are idempotent, and what goes wrong when a non-idempotent one is retried? (a) `READ(fh, 0, 4096)`;
(b) `WRITE(fh, 8192, data)`; (c) `CREATE(dir, "x", EXCLUSIVE)`; (d) `REMOVE(dir, "x")`; (e) `GETATTR(fh)`.

<details>
<summary>Solution</summary>

**Idempotent:** (a), (b) and (e). Repeating them gives the same result, because the offset is explicit; there's no
server-side file position.

**Not idempotent:**

- (c) The first attempt creates the file, but the reply is lost. The retry fails with EEXIST, so the client reports an
  error for an operation that succeeded. NFSv3 handles this with a client-generated verifier stored with the file, so
  the server can recognise a retry.
- (d) The retry returns ENOENT.

Servers keep a **duplicate request cache** of recent non-idempotent requests (by transaction ID), and reply to retries
from the cache. That's best effort, and it's lost on reboot.
</details>

### B2. When does B see it?

Client A opens a file on NFS, writes "v2", and keeps it open. Client B, which has the file cached with "v1", opens it
and reads. Then A closes the file, and B reads again without reopening, then reopens and reads. What does B see each
time?

<details>
<summary>Solution</summary>

**First read: "v1".** A's write is cached on A until close (or until A's cache flushes). Even if it had reached the
server, B's open-time GETATTR might be satisfied from the attribute cache.

**Second read: probably still "v1".** Close-to-open consistency only revalidates at **open**. While B keeps the file
open, its cache is used (until attribute-cache timeouts trigger a revalidation).

**After reopening: "v2".** A's close flushed the data to the server; B's open checks the modification time, sees the
change, invalidates the cache and reads "v2" (barring attribute caching, which `-o noac` or `lookupcache=none` disable
at a performance cost).
</details>

### B3. Try it

Set up an NFS export between two machines or VMs (`/etc/exports`, `exportfs -ra`, `mount -t nfs4 server:/export /mnt`),
or use SSHFS (`sshfs host:/dir /mnt`). Observe the traffic with `nfsstat -c` while running `ls -l` in a directory of
1,000 files, then again a second time. What do you see?

<details>
<summary>Solution</summary>

**The first `ls -l`** produces many operations: `READDIR`/`READDIRPLUS` plus `GETATTR` (or the attributes come with
`READDIRPLUS`), for each file. A local `ls -l` touches only the cached inodes.

**A second run within the attribute-cache timeout** produces few or no RPCs: it's answered from the client's cache.
After the timeout, it revalidates with `GETATTR`s.

That's NFS's freshness/traffic trade-off in action. `mountstats` shows per-operation counts and latencies. SSHFS
(FUSE) shows similar behaviour through its own cache options (`cache_timeout`, `attr_timeout`).
</details>

---

## 🟡 Medium

### M1. Callback storm

An AFS server crashes and reboots. 5,000 clients hold callbacks on files from it. What must happen, and how could you
make recovery cheaper?

<details>
<summary>Solution</summary>

**What must happen:** the server's in-memory callback state is lost. It can't know which clients cache what, so it can't
promise to notify anyone. Clients must therefore **treat every callback from that server as broken**: on next use, each
file needs revalidation (fetch the status, compare versions). That's potentially a storm of 5,000 clients revalidating
at once when the server comes back.

**Options to make recovery cheaper:**

- **Persist callback state** on the server (costly on every grant).
- **Leases** (callbacks that expire after T seconds). After a reboot, the server waits T before allowing conflicting
  writes, so no persisted state is needed; clients revalidate lazily, only for files they actually use. NFSv4's grace
  period works this way.
- **Volume-level callbacks:** one callback per volume for read-only volumes.
- **Staggered revalidation:** clients add random jitter to their retries.
</details>

### M2. GFS record append

Three clients append records to the same GFS file concurrently. One append fails on one replica and is retried. Describe
what the file can contain, and how a reader copes.

<details>
<summary>Solution</summary>

**How appends work:** the primary picks the offset for each append and forwards it to the replicas. If any replica
fails, the client retries, and the primary picks a **new offset** for the retry.

**What the file can contain:**

- Successful replicas keep the failed attempt's data, so the region is inconsistent across replicas there, or padding.
  The record then appears again at the new offset.
- So the file may contain **duplicates**, **padding** and **inconsistent regions**. Each record is guaranteed to be
  written atomically, at least once, at some offset that's the same on all replicas.

**Readers cope with:**

- **Self-validating records:** length + checksum, to skip padding and garbage.
- **Unique record IDs,** to discard duplicates.

This application-level work buys high-throughput concurrent appends without distributed locking, which suited
MapReduce's producer/consumer files.
</details>

### M3. Replication vs erasure coding

You store 1 PB of user data. Compare 3-way replication with RS(10,4) erasure coding on raw capacity, tolerated
failures, and the cost of repairing one failed 20 TB disk.

<details>
<summary>Solution</summary>

**Raw capacity:**

- 3× replication: 3 PB.
- RS(10,4): 1.4 PB (10 data + 4 parity fragments).

**Tolerated losses** (per object):

- Replication: 2 (any 2 copies).
- RS(10,4): 4 (any 4 of 14 fragments).

**Repairing a 20 TB disk:**

- **Replication:** read 20 TB from surviving copies (spread across many disks), write 20 TB.
- **RS(10,4):** each lost fragment needs **10** fragments read to reconstruct: ~200 TB of reads over the network, plus
  decoding CPU. Local reconstruction codes (Azure's LRC), or Clay codes, reduce this.

**Latency:** replicas serve reads directly. EC reads need ≥10 fragments for a full object (or a degraded read with
reconstruction).

**Typical choice:** replicate hot data (fast, simple repair), and erasure-code warm and cold data (cheap). That's why
Colossus, Ceph and S3 tiers mix both.
</details>

---

## 🔴 Advanced

### A1. Split brain

An HDFS cluster runs an active and a standby NameNode. The network partitions so that both believe they're active.
What can go wrong, and how do real systems prevent it?

<details>
<summary>Solution</summary>

**What goes wrong (split brain):** two masters accept conflicting metadata updates. For example, both allocate the
same block ID, or one deletes a file that the other extends. Clients and DataNodes act on contradictory instructions,
and data is lost or corrupted when the partition heals.

**Prevention:**

- **A single source of truth for who's active,** decided by consensus: ZooKeeper (ZKFC holds an ephemeral lock), or a
  Raft group. Only a quorum majority can elect a leader, so the minority side can't.
- **Shared, fenced storage for the edit log:** the Quorum Journal Manager accepts edits only from the writer with the
  highest **epoch** number. A deposed NameNode's writes are rejected, even if it still thinks it's active.
- **Fencing the old active:** kill its process over SSH, or cut its power (STONITH), before the new one takes over.
- **Leases with bounded clocks:** an old leader stops serving when its lease expires, before a new leader's lease can
  begin.

The general principle: **every leader action carries an epoch or term,** and storage rejects stale terms. That's
exactly Raft's term mechanism, and Chubby's sequencers.
</details>

### A2. Design a POSIX DFS for a 2,000-node ML training cluster

Training jobs read a 500 TB dataset of 100 million files (images, ~5 MB each) at random, and write checkpoints of 2 TB
every hour from all nodes at once. Propose a design and justify the choices.

<details>
<summary>Solution</summary>

**Workload analysis:**

- **Reads:** random, whole-file, read-mostly, small to medium files. The metadata rate is high: 100M files, and opens at
  tens of thousands per second.
- **Checkpoints:** bursty, large, sequential parallel writes (2 TB in minutes means tens of GB/s); they must be durable
  before the old checkpoint is deleted.

**Design:**

1. **Storage:** an object store (or Ceph RADOS / a parallel FS's object targets) on NVMe servers, with erasure coding for
   capacity efficiency on the dataset, and replication for the checkpoint tier (fast writes).
2. **Metadata:**
   - Don't do 100M POSIX opens through one metadata server. Either use a **distributed metadata service** (sharded by
     directory, like CephFS's MDS cluster, or a DB-backed namespace like Colossus/Tectonic), or, better, **pack the
     dataset into large shard files** (WebDataset/TFRecord tar shards of ~1 GB). That turns 100M small reads into
     sequential reads of 500K shards, which is what most large training setups do.
3. **Client caching:** the dataset is immutable during a job, so cache aggressively on local NVMe on each node (or use
   a distributed cache like Alluxio). No invalidation is needed.
4. **Checkpoints:** a parallel file system path (Lustre-style striping, every node writing its shard of model state in
   parallel), with an atomic "commit" (write to a new directory, fsync, then atomically update a pointer file) so a crash
   mid-write never corrupts the last good checkpoint (topic 25's rule: write new, then switch).
5. **Network:** RDMA (RoCE/InfiniBand) for the storage traffic, separate from the gradient all-reduce if possible.
6. **Semantics:** relax POSIX where the workload allows (immutable dataset, write-once checkpoints); keep strong
   consistency only for the checkpoint pointer, through a small consensus-backed metadata store.

**Validate** with the real access pattern (I/O traces), measure the open rate and p99 read latency, and make sure GPUs
never wait on data (a data-loader stall shows up as low GPU utilization).
</details>
