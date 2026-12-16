# 35 · Exercises — Virtualization

---

## 🟢 Basic

### B1. Which ones exit?

A guest under KVM with EPT runs: (a) `add rax, rbx` in a loop; (b) `out 0x3f8, al`; (c) writes to its own page tables;
(d) `cpuid`; (e) `hlt`; (f) a store to a virtio-net doorbell (MMIO). Which cause VM exits?

<details>
<summary>Solution</summary>

(a) No: ordinary instructions run natively. (b) Yes: port I/O (an I/O exit, unless the port is configured to pass
through). (c) No with EPT: guest page tables are ordinary guest memory (with shadow paging, yes). (d) Yes: `CPUID`
always exits on VT-x so the hypervisor controls which features the guest sees. (e) Yes (configurable): the vCPU has
nothing to do, so the host can run something else. (f) Yes: an EPT violation or misconfiguration on an MMIO address
becomes an MMIO exit; that notification is the one exit virtio needs per batch of packets.
</details>

### B2. Type 1 or type 2?

Classify Xen, VMware ESXi, VirtualBox, Hyper-V and KVM, and explain why KVM is hard to classify.

<details>
<summary>Solution</summary>

**Type 1 (bare metal):** Xen, ESXi and Hyper-V. Hyper-V runs beneath Windows, which becomes a privileged "root
partition", much as Xen's dom0 is.

**Type 2 (hosted):** VirtualBox runs as an application on a host OS.

**KVM** blurs the line. The hypervisor is the Linux kernel itself (with kvm.ko), running directly on hardware, which
makes it type 1. But Linux is also a general-purpose OS, and each VM is an ordinary process (QEMU) that you see in `ps`
and can schedule, limit with cgroups and kill, which feels like type 2. The classification matters less than where
the trusted code and the device emulation live.
</details>

### B3. Three address spaces

With EPT, the guest's 4-level page tables and the host's 4-level EPT tables, how many memory references can a single TLB
miss cost, in the worst case?

<details>
<summary>Solution</summary>

**24.**

- Each of the guest's 4 page-table entries is at a guest-physical address, which needs a full 4-level EPT walk (4
  references) plus the read of the entry itself (1): 4 × 5 = 20.
- The final guest-physical address of the data needs one more EPT walk: 4.
- Total: 20 + 4 = 24, versus 4 natively.

Page-walk caches and large TLBs avoid most of these, and huge pages in the guest and in EPT shorten both walks.
</details>

---

## 🟡 Medium

### M1. Extend tinykvm

Add an `IN` port: the guest executes `in al, 0x60` to read a "keyboard" byte that the VMM supplies. How do you return
the value to the guest with the KVM API?

<details>
<summary>Solution</summary>

On `KVM_EXIT_IO` with `run->io.direction == KVM_EXIT_IO_IN`, write the value into the `kvm_run` page at `(uint8_t
*)run + run->io.data_offset` (`size` bytes per item, `count` items for string instructions), and call `KVM_RUN` again.
KVM completes the `IN` instruction by copying that data into the guest's AL. The guest side is `E4 60` (`in al, 0x60`),
for example followed by `out 0x3f8, al` to echo it. This is how QEMU emulates every legacy device: each register read
is an exit, a lookup in the device model, and data placed for KVM to finish the instruction.
</details>

### M2. Why virtio?

Emulating an e1000 network card, sending one packet takes about six MMIO register accesses. Estimate the cost at 1M
packets/s with exits costing ~2 µs in user space, and explain how virtio reduces it.

<details>
<summary>Solution</summary>

**Emulated e1000:** 6 exits × 2 µs = 12 µs of exit handling per packet. At 1M packets/s, that's 12 CPU-seconds per
second, i.e. 12 cores just for exits.

**What virtio changes:**

- The guest puts packet descriptors in a **shared ring** in its own memory (no exits), and **notifies** with one MMIO
  write per batch.
- The host can suppress notifications while it's already polling (`VIRTIO_F_EVENT_IDX`), so under load it's often far
  fewer than one exit per batch.
- With **vhost-net**, the backend runs in the host kernel, which avoids the trip to user space.
- With **interrupt coalescing** and posted interrupts, the receive side avoids exits too.

The result is a cost near native, which is why every cloud guest uses virtio (or SR-IOV passthrough).
</details>

### M3. Live migration

A VM with 16 GiB of RAM dirties 200 MiB/s. The network transfers 1 GiB/s. Does pre-copy migration converge? Roughly how
long does it take, and what if the guest dirtied 1.5 GiB/s?

<details>
<summary>Solution</summary>

**At 200 MiB/s, it converges.**

- Round 1 copies 16 GiB in ~16 s, during which ~3.2 GiB gets dirtied.
- Round 2 copies 3.2 GiB in ~3.2 s, during which ~640 MiB gets dirtied.
- Then ~640 MiB (0.64 s), 128 MiB, and so on. Each round shrinks by the ratio 0.2.
- Once the remainder is small enough (a few tens of MiB), the VM pauses, the rest copies in milliseconds, and it resumes on
  the target. Total about 20 s, with downtime in the milliseconds.

**At 1.5 GiB/s dirtying, it never converges:** the guest dirties pages faster than the network sends them. Remedies:

- **Auto-converge:** throttle the guest's vCPUs to slow dirtying.
- Compression, or a faster network.
- **Post-copy:** switch to the target immediately, and fetch pages on demand over the network as the guest faults. That
  always converges, but a network failure mid-migration loses the VM.
</details>

---

## 🔴 Advanced

### A1. Long mode for tinykvm

The practical's guests run in 16-bit real mode. List what the VMM must set up to start a guest directly in 64-bit long
mode.

<details>
<summary>Solution</summary>

**Page tables in guest memory:** long mode requires paging. Build a PML4 → PDPT → PD with 2 MiB pages identity-mapping
the low memory.

**Special registers** (`KVM_SET_SREGS`):

- `cr3` = the PML4's guest-physical address.
- `cr4.PAE = 1`.
- `cr0.PE | cr0.PG` (protected mode, paging).
- `efer.LME | efer.LMA` (long mode enable and active).

**Segments:** a 64-bit code segment (`cs.l = 1`, `cs.db = 0`, `dpl = 0`, `present`, type execute/read), and data
segments. Strictly, a real CPU loads segments from a GDT in memory; KVM accepts the hidden segment state directly from
`KVM_SET_SREGS`, but a GDT is needed if the guest reloads segments.

**Registers:** `rip` at the 64-bit entry point, a stack (`rsp`), and `rflags = 2`.

**CPUID** (`KVM_SET_CPUID2`), to expose long mode and other features, which a real kernel will check.

The Linux boot protocol for a bzImage additionally needs `boot_params` (the zero page) and a command line. That's what
Firecracker sets up to boot a kernel directly (no BIOS) in ~125 ms.
</details>

### A2. What protects whom?

Compare the trust model of a classic VM with an SEV-SNP or TDX confidential VM. What can a malicious hypervisor still do
to a confidential guest?

<details>
<summary>Solution</summary>

**Classic VM:** the guest trusts the hypervisor and host completely. They can read and modify guest memory (it's just
host memory, as in the practical), registers and disk.

**Confidential VM:**

- Guest memory is encrypted with a key held by the CPU's security processor. Reads by the hypervisor return ciphertext.
- **Integrity protection** (SNP's reverse map table, TDX's protections) stops the host remapping or replaying guest pages.
- Register state is encrypted on VM exit.
- **Remote attestation** lets the guest owner verify the firmware and initial image before releasing secrets.

**What a malicious hypervisor can still do:**

- **Deny service:** don't schedule the guest, or drop its I/O.
- **Observe metadata:** timing, I/O sizes and patterns, which pages are accessed (page-fault side channels, partly
  mitigated).
- **Tamper with untrusted inputs:** everything virtio delivers, which the guest must validate and encrypt (TLS, disk
  encryption).
- **Attack the guest's interface with the host:** the "hardened guest" problem: guest drivers must treat the host as an
  adversary, a big change for Linux drivers that assumed devices are trustworthy.
</details>
