# 36 · Containers

> A container is not a lightweight VM. It's an ordinary Linux process, with a **restricted view** of the system
> (namespaces), a **budget** (cgroups), **reduced privileges** (capabilities, seccomp, LSMs), and its own **root file
> system** (pivot_root onto layered images). This topic covers each mechanism and its kernel API, rootless containers
> with user namespaces, overlayfs image layers, container networking with veth pairs and bridges, the OCI runtime stack
> (runc, containerd, Kubernetes), and the security consequences of sharing one kernel: why gVisor and Kata Containers
> exist.
> Practical: `minicontainer`, a container runtime in ~100 lines: six namespaces, a pivot_root'ed root with a read-only
> /usr, a private /proc, and cgroup v2 limits. The tests show a fork bomb stopped by `pids.max`, an OOM kill confined to
> its group, and CPU throttled to 20%.

---

## 1. What a container is made of

```mermaid
flowchart TB
  P["an ordinary process (visible in the host's ps)"]
  P --> NS["namespaces: what it can SEE (PID, mount, network, UTS, IPC, user, cgroup, time)"]
  P --> CG["cgroups v2: how much it can USE (cpu, memory, io, pids)"]
  P --> FS["root file system: pivot_root onto an image (overlayfs layers)"]
  P --> SEC["privileges: capabilities dropped, seccomp filter, AppArmor/SELinux, no_new_privs"]
```

Docker (2013) didn't invent any of these. It packaged kernel features that took a decade to build (mount namespaces
2002, cgroups 2007, user namespaces completed 2013) behind an image format and a CLI. Earlier systems: chroot (1979),
FreeBSD jails (2000), Solaris Zones (2004), OpenVZ, LXC (2008).

## 2. Namespaces

| Namespace | Flag | Isolates | Since |
|---|---|---|---|
| Mount | `CLONE_NEWNS` | the mount table: what the file tree looks like | 2.4.19 (2002) |
| UTS | `CLONE_NEWUTS` | hostname, domain name | 2.6.19 |
| IPC | `CLONE_NEWIPC` | System V IPC, POSIX message queues | 2.6.19 |
| PID | `CLONE_NEWPID` | process IDs: the first process is PID 1 | 2.6.24 |
| Network | `CLONE_NEWNET` | interfaces, routes, firewall rules, sockets, ports | 2.6.29 |
| User | `CLONE_NEWUSER` | UIDs, GIDs and capabilities: root inside, unprivileged outside | 3.8 (2013) |
| Cgroup | `CLONE_NEWCGROUP` | the view of the cgroup hierarchy | 4.6 |
| Time | `CLONE_NEWTIME` | `CLOCK_MONOTONIC`/`BOOTTIME` offsets (for checkpoint/restore) | 5.6 |

* **APIs:** `clone(flags)` creates a process in new namespaces; `unshare(flags)` moves the caller into new ones;
  `setns(fd)` joins an existing one (`nsenter`, `docker exec`). Each process's namespaces are visible as
  `/proc/<pid>/ns/*`. Try `lsns`, and `unshare -Urpf --mount-proc sh`.
* **PID namespaces nest:** a container's PID 1 is an ordinary PID in the parent namespace (the practical prints both).
  PID 1 has special duties: it reaps orphans, and it ignores signals it has no handler for. A container whose PID 1 is
  an application that doesn't reap zombies needs a tiny init (`tini`, `docker run --init`).
* **User namespaces** map ranges of UIDs. "0 1000 1" means root inside is UID 1000 outside. Inside, the process has full
  capabilities *over resources its namespace owns*: it can mount, set the hostname and create devices in its other
  namespaces, but it's still UID 1000 to the host's files. This is what makes **rootless containers** (Podman, rootless
  Docker) possible. `newuidmap` and `/etc/subuid` grant larger ranges. The flip side: user namespaces expose a lot of
  kernel code to unprivileged users, so some distributions restrict them (Ubuntu 24.04's AppArmor
  `restrict_unprivileged_userns`).

## 3. The root file system

* **chroot** only changes how `/` is resolved for path lookups. A root process can escape (chroot into a subdirectory
  while keeping a file descriptor to the outside, then `fchdir` out), and the old mounts stay reachable.
* **pivot_root** (in a new mount namespace) makes the new root the root of the mount namespace, and moves the old root
  to a subdirectory, which is then unmounted. The host's tree is gone from this namespace entirely. The practical does
  exactly that, and checks that the host's `/etc` is invisible.
* **Images and overlayfs:** an image is a stack of read-only layers (tarballs: base OS, packages, app). **overlayfs**
  merges them with a writable upper layer per container:

```mermaid
flowchart BT
  L1["lower: base layer (ubuntu)"] --> M
  L2["lower: + python packages"] --> M
  L3["lower: + app code"] --> M
  U["upper: this container's writes (copy-up on modify, whiteouts on delete)"] --> M
  M["merged view = the container's /"]
```

  Layers are shared between containers and between images, so 100 containers from one image store it once. Modifying a
  lower file copies it up whole first (**copy-up**), which makes writes to big files expensive. Put data in **volumes**
  (bind mounts), not the container layer.
* **/dev, /sys, /proc:** runtimes mount a fresh `/proc`, a read-only `/sys`, and a minimal `/dev` tmpfs with a few nodes
  (null, zero, random, urandom, tty, pts), and mask sensitive `/proc` paths (`/proc/kcore`, `/proc/sys`).

## 4. cgroups v2

A single hierarchy under `/sys/fs/cgroup`. Each directory is a group; writing a PID to `cgroup.procs` moves a process;
`cgroup.subtree_control` enables controllers for children.

| Controller | Key files | Effect |
|---|---|---|
| `cpu` | `cpu.max` ("quota period"), `cpu.weight` | hard cap (throttling), or proportional share under contention |
| `memory` | `memory.max`, `memory.high`, `memory.min`/`low`, `memory.swap.max` | above `high`: reclaim and throttle; at `max`: OOM kill **within the group** |
| `io` | `io.max` (bps/iops per device), `io.weight`, `io.latency` | throttle or share block I/O |
| `pids` | `pids.max` | limit the number of tasks (stops fork bombs) |
| `cpuset` | `cpuset.cpus`, `cpuset.mems` | pin to CPUs and NUMA nodes |

* **Statistics:** `cpu.stat` (usage, `nr_throttled`), `memory.current`, `memory.stat`, `memory.events` (`oom_kill`,
  `high`), `pids.events`, per-group PSI (`cpu.pressure`, `memory.pressure`, `io.pressure`; topic 34).
* **cgroup v1** had a separate hierarchy per controller, and it's now deprecated. systemd (every service is a cgroup),
  Docker, Kubernetes (pod and container limits) and Android all use cgroup v2.
* **Throttling pitfall:** `cpu.max` enforces quota per period. A multithreaded app can burn the whole 100 ms quota in
  10 ms on 10 CPUs, then stall for 90 ms. That's the source of latency spikes in containers with CPU limits.

## 5. Networking

```mermaid
flowchart LR
  subgraph C1[container A netns]
    E1[eth0 10.0.0.2]
  end
  subgraph C2[container B netns]
    E2[eth0 10.0.0.3]
  end
  E1 --- V1[veth-a]
  E2 --- V2[veth-b]
  V1 --- BR[bridge docker0 10.0.0.1]
  V2 --- BR
  BR --> NAT["host: routing + NAT (nftables MASQUERADE) → eth0"]
```

A new network namespace has only a loopback interface, and it's down (the practical's test sees just `lo`). Runtimes
create a **veth pair** (a virtual cable), move one end into the container, and attach the other to a bridge. NAT and
port forwarding come from netfilter rules. Kubernetes delegates this to CNI plugins: Cilium, for example, replaces
iptables with eBPF (topics 31 and 33).

## 6. The container stack

| Layer | Examples | Job |
|---|---|---|
| Orchestrator | Kubernetes | schedule pods on nodes, desired state |
| CRI runtime | containerd, CRI-O | pull images, manage containers' lifecycles |
| OCI runtime | runc, crun, youki; gVisor (runsc), Kata | create namespaces, cgroups and rootfs from an OCI bundle (`config.json` + rootfs), and exec the process |
| Kernel | Linux | the mechanisms above |

The **OCI** specifications standardise the image format, the runtime bundle and distribution. `minicontainer` is a
(very) small OCI runtime without the JSON.

## 7. Security: one shared kernel

Containers share the host kernel, so a kernel bug reachable from inside is a container escape. Defence in depth:

* **Capabilities:** root's powers split into ~40 capabilities. Runtimes drop most of them (keeping, e.g.,
  `CAP_NET_BIND_SERVICE`, `CAP_CHOWN`), and `--privileged` gives them all back (don't).
* **seccomp-bpf:** Docker's default profile blocks ~50 dangerous system calls (topic 37).
* **LSMs:** AppArmor or SELinux profiles confine file and capability use; **no_new_privs** prevents gaining privileges
  through setuid binaries.
* **Rootless and user namespaces:** root inside isn't root outside.
* **Stronger isolation:** **gVisor** reimplements Linux system calls in a user-space kernel (Sentry), so the container
  rarely touches the host kernel. **Kata Containers** and **Firecracker** run each container or pod in a lightweight VM
  (topic 35).
* Notable escapes: runc CVE-2019-5736 (overwriting the host's runc binary through `/proc/self/exe`), "Leaky Vessels"
  CVE-2024-21626 (a leaked file descriptor to the host's cgroup directory).

## 8. Pitfalls

* **Running as root inside without user namespaces:** UID 0 inside is UID 0 on the host's files if anything leaks
  (volumes, escapes).
* **Mounting the Docker socket** (`/var/run/docker.sock`) into a container gives it root on the host.
* **PID 1 that doesn't reap or forward signals:** zombies accumulate; `docker stop` waits 10 s and then SIGKILLs.
* **Memory limits vs runtimes that size themselves by the host** (old JVMs, Go before GOMEMLIMIT): they read the host's
  RAM and CPU counts, not the cgroup limits, and get OOM-killed or throttled.
* **Writing heavily to the container layer** (overlayfs copy-up): use volumes.
* **Assuming containers are a security boundary as strong as VMs:** for untrusted code, use gVisor, Kata or VMs.

## 9. Check your understanding

1. Name the eight namespaces and what each isolates.
2. How can root inside a user namespace be unprivileged outside? What can it do inside?
3. Why is pivot_root safer than chroot?
4. What happens when a container exceeds `memory.max`? And `memory.high`?
5. How does a container get network access?
6. Why do containers provide weaker isolation than VMs, and what closes the gap?

## 10. Practical

`practical/` (`make test`; namespaces run unprivileged through a user namespace where allowed; the cgroup checks need
root, and test.sh reruns as root via sudo where available, as on CI):

| File | Shows |
|---|---|
| `container.h` | `uid_map`/`gid_map` for a rootless user namespace; a root directory with merged-/usr symlinks; `enter_rootfs`: private mounts, a read-only bind of /usr, `pivot_root`, detaching the old root, a fresh /proc and /tmp; cgroup v2 helpers |
| `minicontainer.c` | the runtime: `clone` with PID, UTS, mount, net, IPC (+ user) namespaces, optional `-m` memory / `-p` pids / `-c` CPU limits |
| `test_container.c` | PID 1 inside vs a normal PID outside; hostname changed inside only; root inside = our UID outside; only `lo`; after pivot_root the host's `/etc` is invisible, /proc lists one process, `/bin/true` runs; as root: `pids.max=5` allows 4 forks of 20, `memory.max=32M` OOM-kills a 256 MiB child (`oom_kill=1`), `cpu.max` 20% gives ~0.2 s CPU per wall second |
| `test.sh` | a shell command inside the container (hostname, uid, processes, `ls /`) |

```bash
make -C topics/36-containers/practical test
topics/36-containers/practical/bin/minicontainer                      # an interactive shell in the container
sudo topics/36-containers/practical/bin/minicontainer -m 64 -p 20 -c 50 /bin/sh
```

## References

* `man 7 namespaces`, `user_namespaces`, `pid_namespaces`, `network_namespaces`, `cgroups`; `man 2 clone`, `unshare`,
  `setns`, `pivot_root`.
* docs.kernel.org: "Control Group v2", "Overlay Filesystem".
* Michael Kerrisk, "Namespaces in operation" (LWN series, 2013).
* Liz Rice, *Container Security*, 2nd ed. (O'Reilly, 2025), and her talk "Containers from Scratch".
* The OCI runtime and image specifications (opencontainers.org); the runc source code.
* Young et al., "The True Cost of Containing: A gVisor Case Study" (HotCloud 2019); Burns et al., "Borg, Omega, and
  Kubernetes" (ACM Queue, 2016).
