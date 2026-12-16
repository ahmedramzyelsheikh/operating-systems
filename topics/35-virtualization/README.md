# 35 · Virtualization

> A virtual machine monitor (hypervisor) gives each guest operating system the illusion of owning a whole computer:
> CPUs, memory, devices. This topic covers what that requires (Popek and Goldberg's conditions), how x86 got there
> (trap-and-emulate, binary translation, paravirtualization, then hardware support with VT-x/AMD-V), how memory is
> virtualized (shadow page tables, then nested paging with EPT/NPT), how I/O is virtualized (emulation, virtio, vhost,
> passthrough), how KVM and QEMU divide the work, and newer directions: microVMs (Firecracker), live migration and
> confidential computing (SEV-SNP, TDX).
> Practical: a VMM in ~150 lines of C on the KVM API that boots hand-assembled guests and handles their I/O and MMIO
> exits, then measures what an exit costs.

---

## 1. The idea

```mermaid
flowchart TB
  subgraph T1["Type 1 (bare metal): Xen, Hyper-V, ESXi"]
    H1[hypervisor] --> HW1[hardware]
    G1[guest OS] --> H1
    G2[guest OS] --> H1
  end
  subgraph T2["Type 2 (hosted) / KVM: the host kernel is the hypervisor"]
    Q[QEMU / Firecracker: device models, VMM] --> K[Linux + kvm.ko]
    GA[guest OS] -.runs on CPU via VT-x.-> K
    K --> HW2[hardware]
  end
```

**Popek and Goldberg (1974):** an architecture can be virtualized by **trap-and-emulate** if every **sensitive**
instruction (one that reads or changes machine state, such as page-table registers or interrupt flags) is also
**privileged** (traps when run in user mode). Run the guest kernel deprivileged; each sensitive instruction traps to the
hypervisor, which emulates it against the guest's virtual state.

**Classic x86 failed this test.** About 17 instructions were sensitive but not privileged. `popf`, for example, silently
ignores changes to the interrupt flag in user mode instead of trapping. Three solutions followed:

| Approach | How | Example |
|---|---|---|
| **Binary translation** | Scan guest kernel code before it runs, and rewrite problem instructions into safe sequences; user code runs directly | VMware (1999), QEMU TCG (full emulation) |
| **Paravirtualization** | Modify the guest kernel to call the hypervisor (**hypercalls**) instead of using sensitive instructions | Xen (2003), "Xen and the Art of Virtualization" |
| **Hardware support** | A new CPU mode for guests: sensitive operations cause **VM exits** to the hypervisor | Intel VT-x (2005), AMD-V (2006); Arm EL2; RISC-V H extension |

## 2. CPU virtualization with VT-x

* The CPU gains **VMX root** mode (the hypervisor) and **non-root** mode (guests), each with all four rings: the guest
  kernel runs in ring 0, but non-root.
* The **VMCS** (VM control structure) holds guest state, host state, and controls saying which events cause exits.
* `VMLAUNCH`/`VMRESUME` enter the guest (**VM entry**); a configured event (I/O instruction, `CPUID`, `HLT`, some MSR
  accesses, EPT violation, external interrupt) causes a **VM exit**, saving guest state into the VMCS.
* The cost of an exit is the key performance number: hundreds of cycles for the hardware transition, plus handling time. An exit handled in the kernel (KVM) costs ~1 µs, and
  one forwarded to user space (QEMU, or the practical's VMM) a few µs (6 µs measured in the practical under nested
  virtualization). Good virtualization means **few exits**: the practical's sum loop runs natively and exits once.

## 3. Memory virtualization

There are now three address spaces: guest virtual → guest physical → host physical.

```mermaid
flowchart LR
  GVA[guest virtual] -->|guest page tables, guest-managed| GPA[guest physical]
  GPA -->|EPT / NPT, hypervisor-managed| HPA[host physical]
  GVA -.->|"shadow page tables (old): hypervisor merges both"| HPA
```

* **Shadow page tables** (before hardware support): the hypervisor write-protects guest page tables, traps every update,
  and maintains combined GVA → HPA tables that the real MMU uses. That's correct, but page-table-heavy workloads (fork,
  exec) cause a storm of exits.
* **Nested paging** (Intel EPT, AMD NPT, 2008): the MMU walks both levels in hardware. There are no exits for guest
  page-table updates, but a TLB miss now costs a **2D walk**: up to 24 memory references with 4-level tables (each of the
  guest's 4 levels needs a full host walk, plus the final one). **Huge pages** on both levels, and large TLBs, cut that cost.
* **Memory overcommit:** ballooning (a guest driver hands pages back), KSM (merging identical pages), swapping guest
  memory, and free page reporting.

In KVM, guest RAM is **ordinary memory of the VMM process** (`mmap`, then `KVM_SET_USER_MEMORY_REGION`): the practical's
VMM reads and writes it directly. Guest-physical addresses without memory behind them are where devices live: an access
there is an **MMIO exit**.

## 4. I/O virtualization

| Technique | How | Speed |
|---|---|---|
| **Full emulation** | The VMM emulates a real device (e1000 NIC, IDE disk) register by register; every register access is an exit | Slow, but needs no guest drivers |
| **virtio** (paravirtual) | Guest and host share **virtqueues** (rings of buffer descriptors) in guest memory; the guest notifies with one exit per batch | Fast, standard (virtio-net, -blk, -fs, -gpu, -vsock) |
| **vhost** | The virtio backend runs in the host kernel (vhost-net) or a separate process (vhost-user, e.g. DPDK), avoiding a trip through QEMU | Faster |
| **Passthrough** (VFIO) | Give the guest a physical device directly; the **IOMMU** (VT-d, AMD-Vi) translates and isolates its DMA | Native speed, one guest per device |
| **SR-IOV** | One physical device presents many virtual functions, each passed through to a guest | Native speed, shared |

Interrupts: posted interrupts and APIC virtualization (APICv, AVIC) deliver interrupts to a running guest without an
exit.

## 5. KVM and its user-space VMMs

**KVM** (2007) turned Linux into a hypervisor: `kvm.ko` (+ `kvm-intel`/`kvm-amd`) handles VM entry and exit, the
MMU (EPT), and in-kernel emulation of hot devices (APIC, timers). A user-space VMM makes the policy decisions:

```mermaid
sequenceDiagram
  participant V as VMM (QEMU / Firecracker / tinykvm)
  participant K as kvm.ko
  participant G as guest (on the CPU, non-root)
  V->>K: ioctl(KVM_CREATE_VM), SET_USER_MEMORY_REGION, CREATE_VCPU
  V->>K: ioctl(vcpu, KVM_RUN)
  K->>G: VM entry
  G->>K: VM exit (OUT to port 0x3f8)
  K-->>V: KVM_RUN returns: exit_reason = KVM_EXIT_IO, data in the kvm_run page
  V->>V: emulate the device (print the byte)
  V->>K: KVM_RUN again
```

* **QEMU** is the full-featured VMM: many emulated devices, every architecture, migration.
* **Firecracker** (AWS Lambda, Fargate) is a minimal VMM in Rust, with a handful of virtio devices: a **microVM** boots
  in ~125 ms with <5 MiB overhead. **Cloud Hypervisor** and **crosvm** (ChromeOS) are similar Rust VMMs (rust-vmm crates).
* **Kata Containers** and **gVisor** use VMs or a user-space kernel to isolate containers more strongly (topic 36).

## 6. Beyond the basics

* **Live migration** (pre-copy): copy memory while the guest runs, re-copy pages dirtied meanwhile (tracked with dirty
  logging), then stop briefly and copy the rest plus device state. Downtime is typically tens of milliseconds.
* **Nested virtualization:** a hypervisor in a guest (like this practical under WSL2's Hyper-V). Exits multiply.
* **Confidential computing:** AMD **SEV-SNP** and Intel **TDX** encrypt guest memory with keys the hypervisor can't access,
  and protect its integrity, so the cloud provider can't read a guest's memory. Arm CCA does the same for Arm. Remote
  attestation proves what's running.
* **Unikernels** (MirageOS, Unikraft): an application linked with just the OS pieces it needs, run as a VM.
* **Containers vs VMs:** containers share the host kernel (topic 36: lighter, weaker isolation); VMs each run their own
  kernel (stronger isolation, the hardware-enforced boundary).

## 7. Pitfalls

* **Exit-heavy workloads** (port I/O, frequent timer reprogramming, emulated devices) run far slower than native: use
  virtio and in-kernel emulation.
* **Overcommitting vCPUs:** a guest holding a spinlock can be descheduled by the host ("lock-holder preemption"); pause-loop
  exiting and paravirtual spinlocks mitigate it. Watch **steal time** (`st` in `top`) inside guests.
* **Forgetting the 2D page walk:** TLB-miss-heavy workloads suffer most; use huge pages.
* **Side channels between VMs** sharing a core (Spectre, L1TF, MDS): mitigations include core scheduling and disabling
  SMT.

## 8. Check your understanding

1. State Popek and Goldberg's condition, and explain why classic x86 failed it.
2. Compare binary translation, paravirtualization and hardware-assisted virtualization.
3. What happens on a VM exit, and why do VMMs try to avoid them?
4. Compare shadow page tables and EPT. What does a TLB miss cost with EPT?
5. Why is virtio faster than emulating a real network card?
6. What does Firecracker give up compared with QEMU, and why?

## 9. Practical

`practical/` (`make test`; needs x86-64 and `/dev/kvm`: the test reruns itself with sudo where needed, as on CI):

| File | Shows |
|---|---|
| `vmm.h` | a VMM on the KVM API: `KVM_CREATE_VM`, guest RAM from `mmap` via `KVM_SET_USER_MEMORY_REGION`, `KVM_CREATE_VCPU`, the mmapped `kvm_run` page, real-mode registers, and the `KVM_RUN` exit loop (HLT, IO, MMIO, entry failures) |
| `guests.h` | four hand-assembled 16-bit guests, with listings: serial "hello", a sum loop, an MMIO store, 10,000 port writes |
| `tinykvm.c` | boots the hello guest and prints its serial output, then has a guest compute 1 + … + 100 |
| `test_kvm.c` | serial output = one I/O exit per byte (24); the sum loop runs natively with a single exit; an MMIO store reports address 0x9000 and data 0x42; guest RAM is shared with the VMM; a user-space exit round trip costs microseconds |
| `test.sh` | runs the test and demo as root when `/dev/kvm` needs it |

```bash
make -C topics/35-virtualization/practical test
sudo topics/35-virtualization/practical/bin/tinykvm
```

## References

* OSTEP appendix "Virtual Machine Monitors"; Bugnion, Nieh and Tsafrir, *Hardware and Software Support for
  Virtualization* (Morgan & Claypool, 2017).
* Popek and Goldberg, "Formal Requirements for Virtualizable Third Generation Architectures" (CACM, 1974).
* Barham et al., "Xen and the Art of Virtualization" (SOSP 2003); Adams and Agesen, "A Comparison of Software and
  Hardware Techniques for x86 Virtualization" (ASPLOS 2006); Bugnion et al., "Bringing Virtualization to the x86
  Architecture with the Original VMware Workstation" (TOCS 2012).
* Kivity et al., "kvm: the Linux Virtual Machine Monitor" (OLS 2007); Agache et al., "Firecracker: Lightweight
  Virtualization for Serverless Applications" (NSDI 2020); Russell, "virtio: Towards a De-Facto Standard for Virtual
  I/O Devices" (2008).
* docs.kernel.org: "The Definitive KVM API Documentation"; LWN, "Using the KVM API" (2015); the OASIS virtio
  specification v1.3; Intel SDM vol. 3C (VMX).
