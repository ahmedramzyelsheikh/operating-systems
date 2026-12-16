# 28 · Exercises — Booting

---

## 🟢 Basic

### B1. Order the stages

Put in order: systemd starts `sshd`; GRUB loads `vmlinuz`; the initramfs assembles LVM; DRAM training; the kernel runs
`start_kernel`; `switch_root`; the firmware reads the EFI boot entries.

<details>
<summary>Solution</summary>

DRAM training (firmware) → the firmware reads the EFI boot entries → GRUB loads `vmlinuz` (and the initramfs) → the kernel
runs `start_kernel` → the initramfs assembles LVM → `switch_root` → systemd starts `sshd`.
</details>

### B2. Read the command line

`BOOT_IMAGE=/vmlinuz-6.12.0 root=UUID=1f2e... ro quiet splash mitigations=auto console=ttyS0,115200`. What does each part
do?

<details>
<summary>Solution</summary>

- `BOOT_IMAGE=`: set by GRUB, informational.
- `root=UUID=...`: the root file system to mount, by UUID (stable across device renames).
- `ro`: mount it read-only at first (so it can be checked), later remounted read-write by systemd.
- `quiet`: fewer kernel messages on the console. `splash`: show a graphical splash screen (Plymouth).
- `mitigations=auto`: the default CPU vulnerability mitigations (topic 37).
- `console=ttyS0,115200`: send the console to the first serial port at 115,200 baud (VMs, servers).
</details>

### B3. Where did the time go?

`systemd-analyze` reports: `Startup finished in 12s (firmware) + 3s (loader) + 1.5s (kernel) + 2s (initrd) + 25s
(userspace)`. What do you look at next?

<details>
<summary>Solution</summary>

User space dominates: run `systemd-analyze blame` and `systemd-analyze critical-chain` to find slow units, typically
`NetworkManager-wait-online`, slow disks or network mounts, or services with long timeouts. The 12 s of firmware is
worth checking too (fast boot settings, disabled unused controllers, a network boot ROM timing out).
</details>

---

## 🟡 Medium

### M1. Unable to mount root

After moving a disk from a SATA controller to an NVMe adapter, the system panics with "VFS: Unable to mount root fs on
unknown-block(0,0)". Explain, and fix it.

<details>
<summary>Solution</summary>

The kernel couldn't find the root device: the **NVMe driver** isn't built into the kernel, and isn't in the initramfs
(which was generated for a SATA system, possibly with "host-only" module selection). `unknown-block(0,0)` means no block
device matched `root=`.

**Fix:** boot a live system, mount the root (and `/boot`), `chroot` into it, add the `nvme` module to the initramfs
configuration (or switch to a generic, not host-only, initramfs), regenerate it (`update-initramfs -u -k all`, or
`dracut --force`), and reboot. Also check that `root=` uses a UUID rather than a device name like `/dev/sda2`.
</details>

### M2. Emergency mode

After adding a line for a USB backup disk to `/etc/fstab`, the server boots into emergency mode when the disk isn't
plugged in. Why, and what's the right fstab line?

<details>
<summary>Solution</summary>

systemd turns each fstab entry into a `.mount` unit that's required by `local-fs.target`. A missing device makes the mount
fail after a timeout, `local-fs.target` fails, and systemd drops into emergency mode.

**Fix:** mark it optional, and don't wait long:
`UUID=... /mnt/backup ext4 defaults,nofail,x-systemd.device-timeout=5s 0 2`, or mount it on demand with
`noauto,x-systemd.automount`.
</details>

### M3. init=/bin/bash

You forgot the root password on a machine you own. Explain how `init=/bin/bash` on the kernel command line gets you in,
and what security measures would prevent this.

<details>
<summary>Solution</summary>

The kernel runs `/bin/bash` as PID 1 instead of systemd, with root privileges and no login. Remount the root read-write
(`mount -o remount,rw /`), run `passwd`, sync, and reboot (`exec /sbin/init`, or force a reboot).

**Prevention:** a GRUB password (so the command line can't be edited), Secure Boot with a locked-down bootloader
configuration (UKIs with an embedded, signed command line), **full-disk encryption** (without the key, the root file
system can't be read or modified at all, so physical access no longer means root access), and firmware passwords to stop
booting from other media.
</details>

---

## 🔴 Advanced

### A1. Boot a kernel in QEMU without a disk

Describe how to boot a Linux kernel in QEMU with a tiny initramfs that you build yourself (one static program as
`/init`), with output on a serial console. What does this teach about the boot process?

<details>
<summary>Solution</summary>

1. Write a static program (`gcc -static -o init init.c`) that prints "hello from PID $(getpid())" and then loops or
   powers off (`reboot(RB_POWER_OFF)`).
2. Build the initramfs: `mkdir -p root && cp init root/ && (cd root && find . | cpio -o -H newc | gzip > ../initramfs.gz)`.
3. Boot: `qemu-system-x86_64 -kernel /boot/vmlinuz-$(uname -r) -initrd initramfs.gz -append "console=ttyS0" -nographic -m 512`.

**Lessons:** the firmware and bootloader are optional (QEMU loads the kernel directly); the kernel unpacks the cpio
archive into a tmpfs and runs `/init` as **PID 1**; if `/init` exits, the kernel panics ("Attempted to kill init!");
there's no `/dev`, `/proc` or `/sys` until PID 1 mounts them; and everything a distribution does at boot is ordinary
user-space code. Adding busybox gives a shell, and modules let you see driver loading.
</details>

### A2. Design a secure boot chain for a laptop

Design the boot configuration for a company laptop so that a thief can't read the disk, and modified boot components are
detected. Include firmware, bootloader, kernel, disk encryption and recovery.

<details>
<summary>Solution</summary>

- **Firmware:** UEFI with Secure Boot enabled, a firmware password, booting from external media disabled.
- **Boot components:** signed **unified kernel images** (kernel + initramfs + command line in one signed EFI binary), so
  the command line and initramfs can't be altered; signed with the company's keys (enrolled in the firmware or as MOK).
  The kernel in lockdown mode, with module signature enforcement.
- **Disk:** full-disk encryption (LUKS2) with the key **sealed to the TPM** against the PCRs measuring the firmware, Secure
  Boot state and UKI (`systemd-cryptenroll --tpm2-device=auto --tpm2-pcrs=7+11`), plus a **TPM PIN** so a stolen powered-off
  laptop can't auto-unlock.
- **Detection:** if any measured component changes (a modified bootloader, Secure Boot disabled), the PCRs differ, and the
  TPM refuses to unseal the key. Remote attestation can report it to the company.
- **Recovery:** a recovery key (stored centrally) for legitimate changes (firmware updates require re-sealing, which
  tools like systemd-pcrlock handle), and a signed recovery image.
</details>
