/* guests.h — tiny 16-bit real-mode guest programs, assembled by hand (the listing is beside each byte), loaded at
 * guest physical address 0x1000 with CS = DS = 0. They talk to the "hardware" only through I/O ports and memory, which
 * is all a guest can do: every port access, and every access to memory the host didn't map, is a VM exit. */
#ifndef GUESTS_H
#define GUESTS_H

#include <stdint.h>

#define GUEST_LOAD 0x1000
#define PORT_SERIAL 0x3f8
#define PORT_RESULT 0x10
#define PORT_TICK 0x20

/* print a NUL-terminated string to the "serial port", one OUT per byte, then halt */
static const uint8_t guest_hello[] = {
    0xBA, 0xF8, 0x03,       /* 0:  mov dx, 0x3f8                        */
    0xBE, 0x0F, 0x10,       /* 3:  mov si, 0x100f   ; msg               */
    0xAC,                   /* 6:  lodsb            ; al = [si++]       */
    0x84, 0xC0,             /* 7:  test al, al                          */
    0x74, 0x03,             /* 9:  jz 14                                */
    0xEE,                   /* 11: out dx, al       ; → VM exit (I/O)   */
    0xEB, 0xF8,             /* 12: jmp 6                                */
    0xF4,                   /* 14: hlt              ; → VM exit (HLT)   */
    'H', 'e', 'l', 'l', 'o', ' ', 'f', 'r', 'o', 'm', ' ', 'a', ' ', 'K', 'V', 'M', ' ', 'g', 'u', 'e', 's', 't',
    '!', '\n', 0            /* 15: msg                                  */
};

/* sum 1..BX (BX is set by the host before the run), report the result on port 0x10, halt */
static const uint8_t guest_sum[] = {
    0x31, 0xC0,             /* 0:  xor ax, ax                           */
    0x01, 0xD8,             /* 2:  add ax, bx                           */
    0x4B,                   /* 4:  dec bx                               */
    0x75, 0xFB,             /* 5:  jnz 2                                */
    0xBA, 0x10, 0x00,       /* 7:  mov dx, 0x10                         */
    0xEF,                   /* 10: out dx, ax       ; 16-bit OUT        */
    0xF4,                   /* 11: hlt                                  */
};

/* write 0x42 to guest-physical 0x9000, outside the RAM the host mapped → an MMIO exit, as for a device register */
static const uint8_t guest_mmio[] = {
    0xC6, 0x06, 0x00, 0x90, 0x42, /* 0: mov byte [0x9000], 0x42          */
    0xF4,                         /* 5: hlt                              */
};

/* 10,000 OUTs in a loop: each one is a round trip guest → KVM → our process → back */
static const uint8_t guest_ticks[] = {
    0xB9, 0x10, 0x27,       /* 0: mov cx, 10000                         */
    0xBA, 0x20, 0x00,       /* 3: mov dx, 0x20                          */
    0xEE,                   /* 6: out dx, al                            */
    0xE2, 0xFD,             /* 7: loop 6            ; dec cx, jnz       */
    0xF4,                   /* 9: hlt                                   */
};

#endif
