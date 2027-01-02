# Each of RV32I's instructions, on values where a slip in a sign, a shift or
# a comparison shows.
        .section .rodata
bytes:  .byte   0x80, 0x7f, -1, 'A'
halfs:  .half   0x8001, 0x7ffe
        .align  3
text:   .asciz  "hi\n\x21\041"
        .set    SIZE, 4 * 2
        .equ    HIGH, 0x12345678

        .text
        .globl  _start
_start:
        li      s0, HIGH
        li      s1, -1
        li      a7, 2047
        li      a6, 0x80000000
        la      a0, bytes
        lb      t0, 0(a0)
        lbu     t1, 0(a0)
        lb      t2, 3(a0)
        lh      t0, 4(a0)
        lhu     t1, 4(a0)
        lh      t2, halfs + 2
        lw      t0, text
        sub     t3, zero, s0
        sll     t4, s1, a0
        slt     t5, a6, s0
        sltu    t6, a6, s0
        xor     t3, t3, s1
        srl     t4, a6, a7
        sra     t5, a6, a7
        or      t6, t5, s0
        and     t6, t6, s0
        slti    a1, a6, -1
        sltiu   a2, a6, -1
        xori    a3, s0, -1
        ori     a4, s0, 0x7f
        andi    a5, s0, 0xf0
        slli    a1, s0, 31
        srli    a2, s1, 31
        srai    a3, s1, 31
        srai    a3, a6, SIZE
        lui     s2, 0xfffff
        lui     s3, %hi(word + 4)
        addi    s3, s3, %lo(word + 4)
        sw      s0, word + 4, t0
        sb      s1, 0(s3)
        sh      a6, 2(s3)
        lw      s4, 0(s3)
        sb      s0, -1(s3)
        lw      s5, -4(s3)
1:      addi    s6, s6, 1
        blt     s6, t2, 2f
        bge     s6, s1, 2f
        nop
2:      bltu    s6, s1, 3f
        nop
3:      bgeu    s1, s6, 4f
        nop
4:      bne     s6, zero, 5f
        nop
5:      beq     s6, zero, 1b
        bgeu    s6, s1, 1b
        bltu    s1, s6, 1b
        not     s7, s6
        neg     s8, s6
        seqz    s9, zero
        snez    s10, s6
        sltz    s11, s1
        sgtz    t0, s1
        bgtz    s6, 6f
6:      blez    s6, 1b
        bgez    s1, 1b
        bgt     s1, s6, 1b
        ble     s6, s1, 1b
        bgtu    s6, s1, 1b
        bleu    s1, s6, 1b
        jal     t1, over
        nop
over:   jalr    t2, 12(t1)
        nop
        fence
        fence   rw, w
        tail    end
        nop
end:    j       end

        .bss
        .balign 4
word:   .space  8
