// Startup for an Armv7-A core (a Zynq-7000's Cortex-A9): one core runs, the
// MMU and the caches are off, main() is called in system mode with the
// interrupts still masked (irq_on() lets them in).
    .syntax unified
    .arm
    .section .init, "ax"
    .global _start
_start:
    cpsid if, #0x13
    mrc p15, 0, r0, c0, c0, 5       // (the second core waits)
    ands r0, r0, #3
    bne park
    mrc p15, 0, r0, c1, c0, 0
    bic r0, r0, #0x5                // no MMU, no data cache
    bic r0, r0, #0x3000             // no instruction cache; the vectors where VBAR says
    mcr p15, 0, r0, c1, c0, 0
    mov r0, #0
    mcr p15, 0, r0, c7, c5, 0       // what the instruction cache held is an older program's
    mcr p15, 0, r0, c7, c5, 6
    dsb
    isb
    ldr r0, =vectors
    mcr p15, 0, r0, c12, c0, 0
    // A stack each: 1 KB for interrupts, 256 bytes for each kind of fault, the rest main()'s.
    ldr r0, =__stack_end
    cps #0x12
    mov sp, r0
    sub r0, r0, #1024
    cps #0x17
    mov sp, r0
    sub r0, r0, #256
    cps #0x1b
    mov sp, r0
    sub r0, r0, #256
    cps #0x11
    mov sp, r0
    sub r0, r0, #256
    cps #0x13
    mov sp, r0
    sub r0, r0, #256
    cps #0x1f
    mov sp, r0
    mrc p15, 0, r0, c1, c0, 2       // the floating point unit on
    orr r0, r0, #0xf00000
    mcr p15, 0, r0, c1, c0, 2
    isb
    mov r0, #0x40000000
    vmsr fpexc, r0
    ldr r0, =__bss_start
    ldr r1, =__bss_end
    mov r2, #0
1:  cmp r0, r1
    strlo r2, [r0], #4
    blo 1b
    bl board_run
park:
    wfe
    b park

    .align 5
vectors:
    b _start
    b undefined
    b call
    b prefetch
    b data
    b park
    b interrupt
    b park

undefined:
    sub r1, lr, #4
    mov r0, #1
    mov r2, #0
    b board_trap
call:
    sub r1, lr, #4
    mov r0, #2
    mov r2, #0
    b board_trap
prefetch:
    sub r1, lr, #4
    mov r0, #3
    mrc p15, 0, r2, c6, c0, 2
    b board_trap
data:
    sub r1, lr, #8
    mov r0, #4
    mrc p15, 0, r2, c6, c0, 0
    b board_trap

interrupt:
    sub lr, lr, #4
    push {r0-r3, r12, lr}
    vpush {d0-d7}
    vpush {d16-d31}
    vmrs r0, fpscr
    push {r0, r1}
    bl board_irq
    pop {r0, r1}
    vmsr fpscr, r0
    vpop {d16-d31}
    vpop {d0-d7}
    ldm sp!, {r0-r3, r12, pc}^
