// Startup for an Armv8-A core in 64 bits (a Zynq UltraScale+'s Cortex-A53),
// at whichever exception level it was started in: one core runs, the MMU
// and the caches are off, main() is called with the interrupts still masked
// (irq_on() lets them in).
    .section .init, "ax"
    .global _start
_start:
    msr daifset, #0xf
    mrs x0, mpidr_el1               // (the other cores wait)
    and x0, x0, #0xff
    cbnz x0, park
    ldr x1, =vectors
    mrs x0, CurrentEL
    cmp x0, #0xc
    b.eq at_el3
    cmp x0, #0x8
    b.eq at_el2
    msr vbar_el1, x1
    mrs x0, sctlr_el1
    bl plain
    msr sctlr_el1, x0
    b ready
at_el2:
    msr vbar_el2, x1
    mov x0, #0x33ff
    msr cptr_el2, x0                // (floating point is not trapped)
    mov x0, #0x38
    msr hcr_el2, x0                 // interrupts come here
    mrs x0, sctlr_el2
    bl plain
    msr sctlr_el2, x0
    b ready
at_el3:
    msr vbar_el3, x1
    msr cptr_el3, xzr
    mov x0, #0x40e                  // interrupts come here; what is below runs in 64 bits
    msr scr_el3, x0
    mrs x0, sctlr_el3
    bl plain
    msr sctlr_el3, x0
ready:
    mov x0, #(3 << 20)
    msr cpacr_el1, x0
    ic iallu
    dsb sy
    isb
    ldr x0, =__stack_end
    mov sp, x0
    ldr x0, =__bss_start
    ldr x1, =__bss_end
1:  cmp x0, x1
    b.hs 2f
    str xzr, [x0], #8
    b 1b
2:  bl board_run
park:
    wfe
    b park

plain:                              // no MMU, no caches
    mov x2, #0x1005
    bic x0, x0, x2
    ret

    .macro fault code
    .align 7
    mov x0, #\code
    b broken
    .endm

    .align 11
vectors:
    fault 1
    fault 2
    fault 2
    fault 2
    fault 1
    .align 7
    b interrupt
    .align 7
    b interrupt
    fault 2
    .rept 8
    fault 1
    .endr

broken:
    mrs x3, CurrentEL
    cmp x3, #0xc
    b.eq 3f
    cmp x3, #0x8
    b.eq 2f
    mrs x1, elr_el1
    mrs x2, far_el1
    b board_trap
2:  mrs x1, elr_el2
    mrs x2, far_el2
    b board_trap
3:  mrs x1, elr_el3
    mrs x2, far_el3
    b board_trap

interrupt:
    sub sp, sp, #560
    stp x0, x1, [sp, #0]
    stp x2, x3, [sp, #16]
    stp x4, x5, [sp, #32]
    stp x6, x7, [sp, #48]
    stp x8, x9, [sp, #64]
    stp x10, x11, [sp, #80]
    stp x12, x13, [sp, #96]
    stp x14, x15, [sp, #112]
    stp x16, x17, [sp, #128]
    stp x18, x30, [sp, #144]
    stp q0, q1, [sp, #160]
    stp q2, q3, [sp, #192]
    stp q4, q5, [sp, #224]
    stp q6, q7, [sp, #256]
    stp q16, q17, [sp, #288]
    stp q18, q19, [sp, #320]
    stp q20, q21, [sp, #352]
    stp q22, q23, [sp, #384]
    stp q24, q25, [sp, #416]
    stp q26, q27, [sp, #448]
    stp q28, q29, [sp, #480]
    stp q30, q31, [sp, #512]
    mrs x0, fpsr
    mrs x1, fpcr
    str x0, [sp, #544]
    str x1, [sp, #552]
    bl board_irq
    ldr x0, [sp, #544]
    ldr x1, [sp, #552]
    msr fpsr, x0
    msr fpcr, x1
    ldp q0, q1, [sp, #160]
    ldp q2, q3, [sp, #192]
    ldp q4, q5, [sp, #224]
    ldp q6, q7, [sp, #256]
    ldp q16, q17, [sp, #288]
    ldp q18, q19, [sp, #320]
    ldp q20, q21, [sp, #352]
    ldp q22, q23, [sp, #384]
    ldp q24, q25, [sp, #416]
    ldp q26, q27, [sp, #448]
    ldp q28, q29, [sp, #480]
    ldp q30, q31, [sp, #512]
    ldp x2, x3, [sp, #16]
    ldp x4, x5, [sp, #32]
    ldp x6, x7, [sp, #48]
    ldp x8, x9, [sp, #64]
    ldp x10, x11, [sp, #80]
    ldp x12, x13, [sp, #96]
    ldp x14, x15, [sp, #112]
    ldp x16, x17, [sp, #128]
    ldp x18, x30, [sp, #144]
    ldp x0, x1, [sp, #0]
    add sp, sp, #560
    eret
