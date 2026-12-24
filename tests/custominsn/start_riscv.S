/* PicoRV32's reset at 0 and its interrupts' handler at 0x10. */
#include "custom_insn.h"

    .section .init, "ax"
    .globl _start
_start:
    j reset
    .balign 16
irq_entry:
    picorv32.setq q2, sp
    la sp, irq_stack
    sw ra, 0(sp)
    sw a4, 4(sp)
    sw a5, 8(sp)
    call timer_isr
    lw ra, 0(sp)
    lw a4, 4(sp)
    lw a5, 8(sp)
    picorv32.getq sp, q2
    picorv32.retirq
reset:
    la sp, stack_top
    picorv32.maskirq zero, zero
    call main

    .bss
    .balign 16
irq_stack:
    .skip 32
    .skip 512
stack_top:
