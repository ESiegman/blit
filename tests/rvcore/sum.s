# The sum of the numbers in a list that are not negative, by a function.
        .data
list:   .word   7, -3, 12
count:  .word   3
total:  .word   0

        .text
        .globl  main
main:
        addi    sp, sp, -16
        sw      ra, 12(sp)
        la      a0, list
        lw      a1, count
        call    sum
        la      t0, total
        sw      a0, 0(t0)
        lw      ra, 12(sp)
        addi    sp, sp, 16
        ret

# a0: the list, a1: how many. Their sum in a0.
sum:
        li      t1, 0
loop:
        beqz    a1, done
        lw      t2, 0(a0)
        bltz    t2, skip
        add     t1, t1, t2
skip:
        addi    a0, a0, 4
        addi    a1, a1, -1
        j       loop
done:
        mv      a0, t1
        ret
