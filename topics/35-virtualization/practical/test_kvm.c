/*
 * test_kvm — run guests under KVM and check what the VMM observes: the guest's serial output arrives one byte per I/O
 * exit; a computation runs natively inside the guest (only the result crosses to the host); a store to unmapped
 * guest-physical memory becomes an MMIO exit carrying the address and data (how emulated devices work); and each
 * exit costs microseconds (measured over 10,000 exits).
 */
#include <time.h>
#include "check.h"
#include "vmm.h"
#include "guests.h"

int main(void)
{
#if !defined(__x86_64__)
    SKIP("the KVM example targets x86-64 hosts");
#else
    struct vm v;
    int rc = vm_open(&v);
    if (rc == -ENOENT || rc == -ENXIO || rc == -ENODEV) SKIP("no /dev/kvm (no hardware virtualization here)");
    if (rc == -EACCES || rc == -EPERM) SKIP("no permission on /dev/kvm (run as root or join the kvm group)");
    CHECK(rc == 0, "KVM VM and vCPU created (%s)", strerror(-rc));
    if (rc) return check_done();
    struct vm_trace t;

    vm_load(&v, guest_hello, sizeof guest_hello, GUEST_LOAD, 0);
    CHECK(vm_run(&v, &t, 0) == 0 && t.halted, "the hello guest runs to HLT");
    CHECK(strcmp(t.out, "Hello from a KVM guest!\n") == 0, "its serial output reaches the host (\"%.*s\")",
          (int)t.out_len - 1, t.out);
    CHECK_EQ_INT(t.io_exits, 24); /* one exit per byte written */

    vm_load(&v, guest_sum, sizeof guest_sum, GUEST_LOAD, 10);
    vm_run(&v, &t, 0);
    CHECK_EQ_INT(t.result, 55);
    CHECK_EQ_INT(t.io_exits, 1); /* the loop ran natively: no exits until the result is reported */
    vm_load(&v, guest_sum, sizeof guest_sum, GUEST_LOAD, 300);
    vm_run(&v, &t, 0);
    CHECK_EQ_INT(t.result, 45150);

    vm_load(&v, guest_mmio, sizeof guest_mmio, GUEST_LOAD, 0);
    CHECK(vm_run(&v, &t, 0) == 0 && t.halted, "the MMIO guest runs to HLT");
    CHECK(t.mmio_exits == 1 && t.mmio_addr == 0x9000 && t.mmio_data == 0x42,
          "a store outside guest RAM became an MMIO exit (addr 0x%llx, data 0x%x)", (unsigned long long)t.mmio_addr,
          t.mmio_data);
    CHECK(v.mem[GUEST_LOAD + 7] == 0, "guest RAM is ordinary host memory, shared with the VMM");
    v.mem[0x2000] = 0x99;
    CHECK(v.mem[0x2000] == 0x99, "and the VMM can read and write it directly");

    struct timespec a, b;
    vm_load(&v, guest_ticks, sizeof guest_ticks, GUEST_LOAD, 0);
    clock_gettime(CLOCK_MONOTONIC, &a);
    vm_run(&v, &t, 0);
    clock_gettime(CLOCK_MONOTONIC, &b);
    double ns = ((b.tv_sec - a.tv_sec) * 1e9 + (b.tv_nsec - a.tv_nsec)) / (double)t.ticks;
    CHECK_EQ_INT(t.ticks, 10000);
    printf("  a VM exit round trip to user space: %.2f µs (10,000 exits)\n", ns / 1e3);
    CHECK(ns > 50 && ns < 1e6, "each exit costs between 50 ns and 1 ms (%.0f ns)", ns);
    vm_close(&v);
    return check_done();
#endif
}
