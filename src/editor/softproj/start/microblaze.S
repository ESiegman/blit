// Startup for a MicroBlaze: its vectors, at address 0, main() called with
// the interrupts still masked (irq_on() lets them in).
    .section .vectors, "ax"
    .org 0x00
    brai _start
    .org 0x08
    brai _start
    .org 0x10
    brai interrupt
    .org 0x18
    brai _start
    .org 0x20
    brai broken
    .org 0x28

    .section .init, "ax"
    .align 2
    .global _start
_start:
    addik r3, r0, 0x100              // faults are told of, interrupts masked, no caches
    mts rmsr, r3
    nop
    addik r1, r0, __stack_end - 32
    addik r5, r0, __bss_start
    addik r6, r0, __bss_end
1:  cmpu r7, r6, r5
    bgei r7, 2f
    swi r0, r5, 0
    brid 1b
    addik r5, r5, 4
2:  brlid r15, board_run
    nop
3:  bri 3b

broken:
    mfs r5, resr
    andi r5, r5, 0x1f
    addk r6, r17, r0
    mfs r7, rear
    addik r1, r1, -32
    brlid r15, board_trap
    nop
4:  bri 4b

interrupt:
    addik r1, r1, -96
    swi r3, r1, 28
    swi r4, r1, 32
    swi r5, r1, 36
    swi r6, r1, 40
    swi r7, r1, 44
    swi r8, r1, 48
    swi r9, r1, 52
    swi r10, r1, 56
    swi r11, r1, 60
    swi r12, r1, 64
    swi r14, r1, 68
    swi r15, r1, 72
    swi r17, r1, 76
    swi r18, r1, 80
    mfs r3, rmsr
    brlid r15, board_irq
    swi r3, r1, 84
    lwi r3, r1, 84
    mts rmsr, r3
    lwi r3, r1, 28
    lwi r4, r1, 32
    lwi r5, r1, 36
    lwi r6, r1, 40
    lwi r7, r1, 44
    lwi r8, r1, 48
    lwi r9, r1, 52
    lwi r10, r1, 56
    lwi r11, r1, 60
    lwi r12, r1, 64
    lwi r14, r1, 68
    lwi r15, r1, 72
    lwi r17, r1, 76
    lwi r18, r1, 80
    rtid r14, 0
    addik r1, r1, 96
