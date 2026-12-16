# 36 · Exercises — Containers

---

## 🟢 Basic

### B1. Explore with unshare

Run `unshare -Urpf --mount-proc sh`, then `id`, `ps -e`, `echo $$`, `hostname box && hostname`, and in another
terminal `hostname` and `ps -ef | grep 'sh$'`. Explain each result.

<details>
<summary>Solution</summary>

**The flags:** `-U` creates a user namespace and `-r` maps your UID to 0. `-p -f` creates a PID namespace and forks, so
the shell is PID 1 in it. `--mount-proc` mounts a new /proc (in a new mount namespace).

**Inside:**

- `id` shows uid=0(root).
- `ps -e` lists only the namespace's processes (sh and ps).
- `echo $$` prints 1.
- `hostname box` fails (unshare didn't add `-u`, so you're in the host's UTS namespace, which your user namespace doesn't
  own). With `-u` added it works, and the host is unaffected.

**From the host:**

- `hostname` is unchanged.
- `ps` shows the shell with an ordinary PID, owned by your normal user, not root.
</details>

### B2. Which mechanism?

Which mechanism provides each: (a) a container can't see host processes; (b) a container can't use more than 2 CPUs'
worth of time; (c) a container can't load kernel modules; (d) a container can't call `keyctl`; (e) the container's `/`
is its image.

<details>
<summary>Solution</summary>

(a) The PID namespace (plus a new /proc). (b) cgroup v2 `cpu.max = "200000 100000"`. (c) Capabilities: `CAP_SYS_MODULE`
is dropped (and the user namespace means even "root" lacks it over the host). (d) seccomp: Docker's default profile
blocks `keyctl`, `add_key` and others. (e) A mount namespace plus pivot_root onto an overlayfs of the image layers.
</details>

### B3. Copy-up

A container image includes a 2 GiB database file in a lower layer. The application updates 4 KiB of it. What happens,
and what should you do instead?

<details>
<summary>Solution</summary>

overlayfs copies the **entire 2 GiB file** to the container's upper layer before the first write (copy-up), which takes
time and doubles the disk usage, and the changes vanish when the container is deleted. Data that changes belongs in a
**volume** (a bind mount or named volume, outside overlayfs), which gives native file-system performance and survives
the container.
</details>

---

## 🟡 Medium

### M1. Add networking to minicontainer

The container has only a down `lo`. Describe the steps (and commands, or netlink calls) to give it an `eth0` with
Internet access through the host.

<details>
<summary>Solution</summary>

All of this needs root, or a helper like slirp4netns or pasta for rootless containers.

- **Create a veth pair:** `ip link add veth-host type veth peer name veth-box`.
- **Move one end into the container's network namespace:** `ip link set veth-box netns <child pid>`.
- **Configure the host side:** `ip addr add 10.200.0.1/24 dev veth-host; ip link set veth-host up` (or attach it to a
  bridge, for several containers).
- **Configure inside the container** (`nsenter -t <pid> -n`, or in the child before exec):
  `ip link set lo up; ip link set veth-box name eth0; ip addr add 10.200.0.2/24 dev eth0; ip link set eth0 up;
  ip route add default via 10.200.0.1`.
- **Configure host forwarding and NAT:** `sysctl net.ipv4.ip_forward=1`, plus
  `nft add rule ip nat postrouting ip saddr 10.200.0.0/24 masquerade` (or the iptables equivalent).
- **DNS:** bind-mount a `resolv.conf` into the container's `/etc`.

**Synchronisation:** the parent must finish moving the veth into the namespace before the child configures it. Use the
same sync pipe that already guards the uid_map.
</details>

### M2. memory.high vs memory.max

A service in a cgroup has `memory.max = 1G`. It occasionally spikes to 1.1 GB and gets OOM-killed. What would setting
`memory.high = 900M` change? What do you monitor?

<details>
<summary>Solution</summary>

**`memory.high` is a soft limit.** Above it, the kernel reclaims the group's memory aggressively (dropping page cache,
swapping if allowed) and **throttles** its allocations, slowing the group down instead of killing it. Short spikes are
absorbed with a performance hit. `memory.max` stays as the hard limit, so a runaway process still gets killed.

**Monitor:**

- `memory.events` (`high`: how often the group hit the threshold; `oom_kill`).
- `memory.pressure` (PSI: how much time the group stalls on memory).
- `memory.current` and `memory.stat` (anon vs file).

A tool like systemd-oomd or a supervisor can act on sustained pressure before the kernel OOM killer does.
</details>

### M3. PID 1

Your container runs `python app.py` directly as PID 1. `docker stop` always takes 10 seconds, and `ps` shows zombie
processes accumulating. Explain both, and fix them.

<details>
<summary>Solution</summary>

**Why `docker stop` takes 10 s:** it sends SIGTERM to PID 1. The kernel doesn't apply default signal actions to a
namespace's init: a signal that PID 1 has no handler for is ignored. Python doesn't install a SIGTERM handler, so nothing
happens until the 10-second timeout and then SIGKILL.

**Why zombies accumulate:** orphaned grandchildren are re-parented to PID 1, which must `wait()` for them. Python never
does, so they remain zombies.

**Fixes:**

- Run a minimal init as PID 1 (`docker run --init`, or `tini`/`dumb-init` as the ENTRYPOINT). It forwards signals to
  the app and reaps orphans.
- Or handle SIGTERM in the app (and reap children it creates).
- Use exec-form CMD (`["python", "app.py"]`) so no shell sits in between swallowing signals.
</details>

---

## 🔴 Advanced

### A1. Escape analysis

Explain why each of these configurations lets a container compromise the host: (a) `--privileged`; (b) mounting
`/var/run/docker.sock`; (c) a host path volume of `/`; (d) `--pid=host` with `CAP_SYS_PTRACE`.

<details>
<summary>Solution</summary>

**(a) `--privileged`** gives all capabilities, no seccomp or AppArmor, and access to every device. Mount the host's disk
(`mount /dev/sda1 /mnt`) and edit anything, or load a kernel module.

**(b) The Docker socket** gives full control of the Docker daemon, which runs as root. `docker run -v /:/host
--privileged ...` starts a new container with the host's root mounted.

**(c) A volume of `/`** with root inside (without user namespaces) means the container can write `/host/etc/shadow`,
`/host/root/.ssh/authorized_keys`, or a cron job.

**(d) `--pid=host` with `CAP_SYS_PTRACE`** lets the container see host processes and ptrace them (topic 33): inject code
into a root process on the host. Even without ptrace, `/proc/<pid>/root` of host processes gives access to their file
systems.

In each case the namespaces were opted out of, or bypassed through an interface with root on the other side.
</details>

### A2. Design gVisor-style isolation

You must run untrusted customer code in containers on shared hosts. Compare a hardened runc configuration, gVisor and
Kata/Firecracker in terms of attack surface, performance and compatibility, and recommend one.

<details>
<summary>Solution</summary>

**Hardened runc:** user namespaces, a strict seccomp allowlist, dropped capabilities, read-only rootfs, AppArmor or
SELinux, no_new_privs.

- **Attack surface:** the host kernel's allowed system calls; still hundreds of calls and much kernel code (file
  systems, networking).
- **Performance:** native.
- **Compatibility:** excellent.
- One kernel bug reachable through an allowed system call means escape.

**gVisor:** the Sentry, a Go user-space kernel, implements the Linux ABI and intercepts system calls via seccomp traps or
KVM. It uses only ~70 host system calls itself, under a strict seccomp filter.

- **Attack surface:** much smaller host-kernel exposure; a memory-safe implementation.
- **Performance:** overhead on system-call-heavy and I/O workloads (improved with the systrap platform and direct
  file system access).
- **Compatibility:** good, but not every system call or `/proc` file is implemented.

**Kata / Firecracker:** each pod gets its own kernel in a lightweight VM.

- **Attack surface:** the hypervisor (KVM plus a small VMM, Firecracker written in Rust); a guest kernel bug stays in the
  VM.
- **Performance:** near native CPU; startup ~100–200 ms; memory overhead per VM; I/O through virtio.
- **Compatibility:** a full Linux kernel inside, so excellent.

**Recommendation for hostile multi-tenant code:** VM-based isolation (Firecracker/Kata), as AWS Lambda and Fargate use,
with gVisor as an alternative where VMs aren't available (for example, no nested virtualization). Keep the runc
hardening inside regardless (defence in depth), and don't place different tenants' containers in the same VM.
</details>
