/*
 * tinykvm — boot a 25-byte guest in a real hardware-virtualized VM and print what it writes to its "serial port".
 * Needs an x86-64 host with /dev/kvm access (root, or membership of the kvm group).
 */
#include "vmm.h"
#include "guests.h"

int main(void)
{
#if defined(__x86_64__)
    struct vm v;
    int rc = vm_open(&v);
    if (rc < 0) {
        fprintf(stderr, "tinykvm: KVM unavailable: %s (need /dev/kvm read/write access)\n", strerror(-rc));
        return 1;
    }
    struct vm_trace t;
    vm_load(&v, guest_hello, sizeof guest_hello, GUEST_LOAD, 0);
    printf("guest> ");
    fflush(stdout);
    if (vm_run(&v, &t, 1) < 0) return 1;
    printf("guest halted after %ld I/O exits (one per byte)\n", t.io_exits);
    vm_load(&v, guest_sum, sizeof guest_sum, GUEST_LOAD, 100);
    vm_run(&v, &t, 0);
    printf("guest computed 1 + 2 + ... + 100 = %ld\n", t.result);
    vm_close(&v);
    return 0;
#else
    fprintf(stderr, "tinykvm: this example is for x86-64 hosts\n");
    return 1;
#endif
}
