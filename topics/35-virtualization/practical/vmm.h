/* vmm.h — a minimal virtual machine monitor on the KVM API (x86-64 hosts):
 *   open /dev/kvm → KVM_CREATE_VM → give it RAM (KVM_SET_USER_MEMORY_REGION) → KVM_CREATE_VCPU → mmap the shared
 *   kvm_run structure → set registers (real mode, IP = 0x1000) → loop on KVM_RUN, handling each VM exit.
 * The guest runs natively on the CPU (VT-x/AMD-V) until it does something only the host can handle. */
#ifndef VMM_H
#define VMM_H

#define _GNU_SOURCE
#include <errno.h>
#include <fcntl.h>
#include <stdint.h>
#include <stdio.h>
#include <string.h>
#include <sys/ioctl.h>
#include <sys/mman.h>
#include <unistd.h>
#include "guests.h"
#if defined(__x86_64__)
#include <linux/kvm.h>
#endif

#define VM_MEM_SIZE 0x8000 /* 32 KiB of guest RAM at guest-physical 0 */

struct vm {
    int kvm, vm, vcpu;
    uint8_t *mem;
    struct kvm_run *run;
    size_t run_size;
};

/* what the guest did, collected while it runs */
struct vm_trace {
    char out[256];          /* bytes written to the serial port */
    size_t out_len;
    long result;            /* last value written to the result port, -1 if none */
    long io_exits, mmio_exits, ticks;
    uint64_t mmio_addr;
    uint8_t mmio_data;
    int halted;
};

#if defined(__x86_64__)

/* 0 on success; -errno if KVM is unavailable (no /dev/kvm, no permission) */
static inline int vm_open(struct vm *v)
{
    memset(v, 0, sizeof *v);
    v->kvm = open("/dev/kvm", O_RDWR | O_CLOEXEC);
    if (v->kvm < 0) return -errno;
    if (ioctl(v->kvm, KVM_GET_API_VERSION, 0) != KVM_API_VERSION) return -ENOTSUP;
    v->vm = ioctl(v->kvm, KVM_CREATE_VM, 0);
    if (v->vm < 0) return -errno;
    v->mem = mmap(NULL, VM_MEM_SIZE, PROT_READ | PROT_WRITE, MAP_SHARED | MAP_ANONYMOUS, -1, 0);
    if (v->mem == MAP_FAILED) return -errno;
    struct kvm_userspace_memory_region region = {
        .slot = 0, .guest_phys_addr = 0, .memory_size = VM_MEM_SIZE, .userspace_addr = (uint64_t)(uintptr_t)v->mem};
    if (ioctl(v->vm, KVM_SET_USER_MEMORY_REGION, &region) < 0) return -errno;
    v->vcpu = ioctl(v->vm, KVM_CREATE_VCPU, 0);
    if (v->vcpu < 0) return -errno;
    int sz = ioctl(v->kvm, KVM_GET_VCPU_MMAP_SIZE, 0);
    if (sz < 0) return -errno;
    v->run_size = (size_t)sz;
    v->run = mmap(NULL, v->run_size, PROT_READ | PROT_WRITE, MAP_SHARED, v->vcpu, 0);
    if (v->run == MAP_FAILED) return -errno;
    return 0;
}

/* copy a guest program to GUEST_LOAD and reset the vCPU to real mode at that address, with BX = bx */
static inline int vm_load(struct vm *v, const uint8_t *code, size_t len, uint16_t load, uint64_t bx)
{
    memset(v->mem, 0, VM_MEM_SIZE);
    memcpy(v->mem + load, code, len);
    struct kvm_sregs s;
    if (ioctl(v->vcpu, KVM_GET_SREGS, &s) < 0) return -errno;
    s.cs.base = 0; s.cs.selector = 0;  /* flat real mode: linear address = offset */
    s.ds.base = 0; s.ds.selector = 0;
    s.es.base = 0; s.es.selector = 0;
    s.ss.base = 0; s.ss.selector = 0;
    if (ioctl(v->vcpu, KVM_SET_SREGS, &s) < 0) return -errno;
    struct kvm_regs r = {0};
    r.rip = load;
    r.rflags = 0x2; /* bit 1 is reserved and must be set */
    r.rsp = 0x7000;
    r.rbx = bx;
    if (ioctl(v->vcpu, KVM_SET_REGS, &r) < 0) return -errno;
    return 0;
}

/* run until HLT, handling exits. Returns 0, or -1 with a message on an unexpected exit. */
static inline int vm_run(struct vm *v, struct vm_trace *t, int echo)
{
    memset(t, 0, sizeof *t);
    t->result = -1;
    for (;;) {
        if (ioctl(v->vcpu, KVM_RUN, 0) < 0) {
            if (errno == EINTR) continue;
            perror("KVM_RUN");
            return -1;
        }
        struct kvm_run *run = v->run;
        switch (run->exit_reason) {
        case KVM_EXIT_HLT:
            t->halted = 1;
            return 0;
        case KVM_EXIT_IO: {
            t->io_exits++;
            uint8_t *data = (uint8_t *)run + run->io.data_offset; /* the bytes live in the shared kvm_run page */
            if (run->io.direction != KVM_EXIT_IO_OUT) break;      /* IN: the guest would read data we leave here */
            for (uint32_t i = 0; i < run->io.count; i++, data += run->io.size) {
                if (run->io.port == PORT_SERIAL && run->io.size == 1) {
                    if (t->out_len < sizeof t->out - 1) t->out[t->out_len++] = (char)*data;
                    if (echo) putchar(*data);
                } else if (run->io.port == PORT_RESULT) {
                    t->result = run->io.size == 2 ? *(uint16_t *)data : *data;
                } else if (run->io.port == PORT_TICK) {
                    t->ticks++;
                }
            }
            break;
        }
        case KVM_EXIT_MMIO:
            t->mmio_exits++;
            t->mmio_addr = run->mmio.phys_addr;
            if (run->mmio.is_write) t->mmio_data = run->mmio.data[0];
            break;
        case KVM_EXIT_FAIL_ENTRY:
            fprintf(stderr, "KVM_EXIT_FAIL_ENTRY: reason 0x%llx\n",
                    (unsigned long long)run->fail_entry.hardware_entry_failure_reason);
            return -1;
        case KVM_EXIT_INTERNAL_ERROR:
            fprintf(stderr, "KVM_EXIT_INTERNAL_ERROR: suberror %u\n", run->internal.suberror);
            return -1;
        default:
            fprintf(stderr, "unexpected exit reason %u\n", run->exit_reason);
            return -1;
        }
    }
}

static inline void vm_close(struct vm *v)
{
    if (v->run && v->run != MAP_FAILED) munmap(v->run, v->run_size);
    if (v->mem && v->mem != MAP_FAILED) munmap(v->mem, VM_MEM_SIZE);
    if (v->vcpu > 0) close(v->vcpu);
    if (v->vm > 0) close(v->vm);
    if (v->kvm > 0) close(v->kvm);
}

#endif /* __x86_64__ */
#endif
