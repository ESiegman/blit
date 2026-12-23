// What the unit "recorded" (recorded.bin), where its pointer was left, and
// whether it had gone round.
    .section .rodata.recorded, "a"
    .global recorded, recorded_end, recorded_at, recorded_wrapped
    .balign 4
recorded_at: .word AT
recorded_wrapped: .word WRAPPED
recorded: .incbin "recorded.bin"
recorded_end:
