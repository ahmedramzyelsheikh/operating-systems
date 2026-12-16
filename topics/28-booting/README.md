# 28 · Booting

> Part 6 goes inside the Linux kernel, starting at the very beginning: what happens between pressing the power button
> and seeing a login prompt. This topic follows the chain of trust and control: firmware (**UEFI** or legacy BIOS),
> the bootloader (GRUB, systemd-boot), the kernel image and its command line, early kernel initialisation
> (decompression, memory, the first processes), the **initramfs** that finds and mounts the real root file system, and
> **PID 1** (systemd) bringing up services. It ends with Secure Boot, measured boot, and how to debug a machine that
> doesn't boot. No practical: the commands are the lab, best run in a VM.

---

## 1. The chain

```mermaid
flowchart LR
  P[power on] --> FW["firmware (UEFI)<br/>POST, init RAM & devices"]
  FW --> BL["bootloader (EFI app)<br/>shim → GRUB / systemd-boot"]
  BL --> K["kernel (vmlinuz)<br/>+ initramfs + command line"]
  K --> I["initramfs /init<br/>load drivers, find & mount root"]
  I --> S["switch_root → /sbin/init<br/>systemd = PID 1"]
  S --> T["targets & services<br/>→ getty / display manager"]
```

Each stage loads the next, passes it information, and hands over control. Each can fail in its own way, which is why
knowing the chain is the key to debugging boot problems.

## 2. Firmware: UEFI (and legacy BIOS)

On reset, the CPU starts in a fixed state (x86: real mode, executing from a fixed address in flash) and runs the
**firmware**, which tests and initialises the hardware: memory controllers (DRAM training), PCIe enumeration, USB,
storage.

| | Legacy BIOS (1981–) | UEFI (2005–) |
|---|---|---|
| Boot code location | First 446 bytes of the MBR (sector 0) | An EFI application (`.efi` file) on the **EFI System Partition** (FAT32) |
| Partitioning | MBR (4 primary partitions, 2 TiB) | GPT (128+ partitions, huge disks) |
| CPU mode handed to the loader | 16-bit real mode | 32/64-bit, with firmware services (boot and runtime) |
| Configuration | Boot order only | Boot entries in NVRAM (`efibootmgr -v`) |
| Security | None | **Secure Boot** (signature checks) |

UEFI passes the OS an **ACPI** description of the hardware (devices, power management, interrupt routing) and a memory
map. Arm and RISC-V boards often use U-Boot with a **device tree** instead (topic 30), or UEFI on servers.

```bash
ls /sys/firmware/efi && echo "booted with UEFI"
efibootmgr -v                    # boot entries in NVRAM
lsblk -f                         # find the vfat EFI System Partition, usually mounted at /boot/efi
```

## 3. The bootloader

**GRUB 2** (most distributions) or **systemd-boot** (Arch, and others with UEFI):

* Shows a menu, reads its configuration (`/boot/grub/grub.cfg`, generated from `/etc/default/grub`).
* Loads the **kernel image** (`/boot/vmlinuz-<version>`) and the **initramfs** (`/boot/initrd.img-<version>`) into memory.
* Passes the **kernel command line** (`root=UUID=... ro quiet splash`) and boot information, then jumps into the kernel.

With UEFI, the kernel can also be its own EFI application (**EFI stub**), and a **unified kernel image** (UKI) bundles
kernel + initramfs + command line into one signed `.efi` file. `cat /proc/cmdline` shows what your kernel received.

Useful command-line parameters: `root=`, `ro`/`rw`, `init=/bin/bash` (emergency shell instead of systemd), `single` or
`systemd.unit=rescue.target`, `systemd.unit=emergency.target`, `quiet`, `loglevel=7`, `nomodeset`, `mem=`, `maxcpus=`,
`mitigations=off`, `console=ttyS0,115200` (serial console), `rd.break` (stop in the initramfs).

## 4. Kernel start-up

1. **Decompression:** `vmlinuz` is a compressed kernel (zstd, xz, lz4) with a small decompressor in front.
2. **Architecture setup** (`arch/x86/boot`, `arch/x86/kernel/head_64.S`): switch to 64-bit long mode if needed, set up
   early page tables, the GDT and IDT, and find the memory map.
3. **`start_kernel()`** (`init/main.c`), the C entry point: initialise memory management (the buddy allocator, slab,
   topics 18), scheduling, interrupts, timers, the console (you see `dmesg` from here), RCU, and parse the command line.
4. **The first tasks:** PID 0 becomes the idle task; the kernel creates **PID 1** (`kernel_init`) and **PID 2**
   (`kthreadd`, the parent of all kernel threads).
5. **`kernel_init`:** bring up the other CPUs (SMP), initialise built-in drivers and subsystems (`do_initcalls`, in levels),
   unpack the initramfs into a tmpfs root, and execute `/init` from it, which becomes user-space PID 1.

```bash
dmesg | head -50                 # the kernel's own boot log
dmesg | grep -i -e "Command line" -e "Memory:" -e smpboot
systemd-analyze                  # time spent in firmware, loader, kernel, initrd, user space
```

## 5. The initramfs

The kernel can't always mount the real root file system by itself: it might be on an NVMe drive whose driver is a
module, inside LVM, encrypted with LUKS, on software RAID, or on the network. The **initramfs** is a small cpio archive
containing a minimal user space (busybox or systemd, udev, and just the modules and tools needed):

1. Load storage drivers, assemble RAID/LVM, ask for the LUKS passphrase, wait for the root device to appear.
2. Mount the real root (`root=UUID=...`, read-only at first).
3. **`switch_root`** to it: free the initramfs memory, and `exec /sbin/init` on the real root, keeping PID 1.

Generators: `update-initramfs` (Debian/Ubuntu, initramfs-tools), `dracut` (Fedora/RHEL), `mkinitcpio` (Arch). Inspect one
with `lsinitramfs /boot/initrd.img-$(uname -r)` or `lsinitrd`.

## 6. PID 1: systemd

systemd starts as PID 1 and brings the system to its **default target** (`graphical.target` or `multi-user.target`):

* Units (`.service`, `.socket`, `.mount`, `.target`, `.timer`, `.device`) declare their dependencies and ordering
  (`Wants=`, `Requires=`, `After=`).
* It starts everything it can **in parallel**, and uses socket activation and on-demand starting.
* It mounts file systems from `/etc/fstab`, starts `udevd` (device nodes, topic 21), `journald` (logs), networking,
  `getty` on consoles, and the display manager.
* As PID 1, it also reaps orphaned processes (topic 05), and supervises and restarts services.

```bash
systemctl get-default
systemd-analyze blame             # slowest units
systemd-analyze critical-chain    # the dependency chain that determined boot time
systemctl list-units --failed
journalctl -b -p err              # errors from this boot
```

## 7. Secure Boot and measured boot

* **Secure Boot:** the firmware only runs EFI binaries signed by keys in its database (normally Microsoft's). Linux
  distributions ship **shim** (signed by Microsoft), which carries the distribution's key and verifies GRUB and the
  kernel. The kernel then enforces signatures on modules (`module.sig_enforce`, lockdown mode).
* **Measured boot:** each stage **hashes** the next into the **TPM**'s PCR registers before running it. Software can
  then prove what booted (remote attestation), and secrets (disk keys) can be sealed so the TPM only releases them if the
  measurements match (`systemd-cryptenroll --tpm2-device=auto`).

## 8. When it doesn't boot

| Symptom | Stage | Try |
|---|---|---|
| No firmware screen, beeps | Firmware/hardware | RAM, power, firmware reset |
| "No bootable device" | Firmware → loader | Boot order, EFI entries (`efibootmgr`), the ESP's contents |
| GRUB prompt or "file not found" | Bootloader | Paths and UUIDs in `grub.cfg`, reinstall GRUB from a live system |
| Kernel panic: "VFS: Unable to mount root fs" | Kernel/initramfs | Missing storage driver in the initramfs, a wrong `root=`; rebuild the initramfs |
| Dropped to `(initramfs)` shell | Initramfs | Root device not found (UUID changed, RAID/LVM/LUKS failed) |
| Emergency mode | systemd | A failed `/etc/fstab` mount (`nofail` for non-essential mounts), `journalctl -xb` |
| Hangs with a blank screen | Graphics/display manager | `nomodeset`, `systemd.unit=multi-user.target` |

A serial console (`console=ttyS0`) and a VM (QEMU with `-kernel`, `-initrd`, `-append`) make boot experiments safe.

## 9. Pitfalls

* **Editing `grub.cfg` directly** (regenerated on updates). Edit `/etc/default/grub` and run `update-grub`/`grub2-mkconfig`.
* **Removing the old kernel** before checking the new one boots.
* **A missing driver in the initramfs** after moving a disk to a new controller.
* **Non-essential mounts without `nofail`** in fstab, which send the system to emergency mode.
* **Disabling Secure Boot** to get an unsigned module working, instead of enrolling a key (MOK).

## 10. Check your understanding

1. List the stages from power-on to a login prompt, and what each hands to the next.
2. Compare legacy BIOS/MBR booting with UEFI/GPT.
3. What does the kernel do in `start_kernel`, and how do PIDs 0, 1 and 2 come about?
4. Why is an initramfs needed, and what does `switch_root` do?
5. What do Secure Boot and measured boot each protect against?
6. Where would you look if the system drops to an `(initramfs)` prompt?

## References

* Linux Insides (0xAX), "Kernel booting process" (updated for recent kernels) and "Initialization".
* docs.kernel.org: "The kernel's command-line parameters", "Ramfs, rootfs and initramfs", "The Linux/x86 Boot Protocol".
* Arch Wiki: "Arch boot process", "Unified kernel image", "Secure Boot".
* UEFI Specification 2.11 (uefi.org); the systemd documentation (`man bootup`, `man systemd.unit`, `systemd-analyze`).
* Brian Ward, *How Linux Works*, 3rd ed., ch. 5 "How the Linux Kernel Boots" and ch. 6 "How User Space Starts".
* Gustavo Duarte, "How Computers Boot Up" and "The Kernel Boot Process" (2008, still accurate in outline).
