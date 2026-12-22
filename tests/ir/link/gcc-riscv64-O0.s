	.file	"dot.cpp"
	.option nopic
	.attribute arch, "rv64i2p1_m2p0_a2p1_f2p2_d2p2_c2p0_zicsr2p0_zifencei2p0_zmmul1p0_zaamo1p0_zalrsc1p0_zca1p0_zcd1p0"
	.attribute unaligned_access, 0
	.attribute stack_align, 16
	.text
.Ltext0:
	.file 0 "/src" "dot.cpp"
	.section	.text._Z4clipi,"axG",@progbits,_Z4clipi,comdat
	.align	1
	.weak	_Z4clipi
	.type	_Z4clipi, @function
_Z4clipi:
.LFB0:
	.file 1 "../clip.hpp"
	.loc 1 1 24
	.cfi_startproc
	addi	sp,sp,-32
	.cfi_def_cfa_offset 32
	sd	ra,24(sp)
	sd	s0,16(sp)
	.cfi_offset 1, -8
	.cfi_offset 8, -16
	addi	s0,sp,32
	.cfi_def_cfa 8, 0
	mv	a5,a0
	sw	a5,-20(s0)
	.loc 1 1 49
	lw	a5,-20(s0)
	sext.w	a3,a5
	li	a4,255
	ble	a3,a4,.L2
	li	a5,255
.L2:
	sext.w	a5,a5
	.loc 1 1 52
	mv	a0,a5
	ld	ra,24(sp)
	.cfi_restore 1
	ld	s0,16(sp)
	.cfi_restore 8
	.cfi_def_cfa 2, 32
	addi	sp,sp,32
	.cfi_def_cfa_offset 0
	jr	ra
	.cfi_endproc
.LFE0:
	.size	_Z4clipi, .-_Z4clipi
	.text
	.align	1
	.type	_ZL4flipi, @function
_ZL4flipi:
.LFB1:
	.file 2 "dot.cpp"
	.loc 2 3 24
	.cfi_startproc
	addi	sp,sp,-32
	.cfi_def_cfa_offset 32
	sd	ra,24(sp)
	sd	s0,16(sp)
	.cfi_offset 1, -8
	.cfi_offset 8, -16
	addi	s0,sp,32
	.cfi_def_cfa 8, 0
	mv	a5,a0
	sw	a5,-20(s0)
	.loc 2 4 16
	lw	a5,-20(s0)
	xori	a5,a5,5
	sext.w	a5,a5
	.loc 2 5 1
	mv	a0,a5
	ld	ra,24(sp)
	.cfi_restore 1
	ld	s0,16(sp)
	.cfi_restore 8
	.cfi_def_cfa 2, 32
	addi	sp,sp,32
	.cfi_def_cfa_offset 0
	jr	ra
	.cfi_endproc
.LFE1:
	.size	_ZL4flipi, .-_ZL4flipi
	.align	1
	.globl	_Z3dotPKiPVi
	.type	_Z3dotPKiPVi, @function
_Z3dotPKiPVi:
.LFB2:
	.loc 2 7 42
	.cfi_startproc
	addi	sp,sp,-48
	.cfi_def_cfa_offset 48
	sd	ra,40(sp)
	sd	s0,32(sp)
	.cfi_offset 1, -8
	.cfi_offset 8, -16
	addi	s0,sp,48
	.cfi_def_cfa 8, 0
	sd	a0,-40(s0)
	sd	a1,-48(s0)
	.loc 2 8 9
	sw	zero,-20(s0)
.LBB2:
	.loc 2 10 14
	sw	zero,-24(s0)
	.loc 2 10 19
	j	.L7
.L8:
	.loc 2 11 28
	lw	a5,-24(s0)
	.loc 2 11 29
	slli	a5,a5,2
	ld	a4,-40(s0)
	add	a5,a4,a5
	.loc 2 11 25
	lw	a5,0(a5)
	mv	a0,a5
	call	_ZL4flipi
	mv	a5,a0
	.loc 2 11 18 discriminator 1
	lw	a4,-20(s0)
	addw	a5,a4,a5
	sw	a5,-20(s0)
	.loc 2 11 14 discriminator 1
	ld	a5,-48(s0)
	lw	a4,-20(s0)
	sw	a4,0(a5)
	.loc 2 10 19 discriminator 1
	lw	a5,-24(s0)
	addiw	a5,a5,1
	sw	a5,-24(s0)
.L7:
	.loc 2 10 19 is_stmt 0 discriminator 2
	lw	a5,-24(s0)
	sext.w	a4,a5
	li	a5,3
	sgt	a5,a4,a5
	seqz	a5,a5
	andi	a5,a5,0xff
	.loc 2 10 19 discriminator 3
	bne	a5,zero,.L8
.LBE2:
	.loc 2 12 12 is_stmt 1
	lw	a5,-20(s0)
	.loc 2 13 1
	mv	a0,a5
	ld	ra,40(sp)
	.cfi_restore 1
	ld	s0,32(sp)
	.cfi_restore 8
	.cfi_def_cfa 2, 48
	addi	sp,sp,48
	.cfi_def_cfa_offset 0
	jr	ra
	.cfi_endproc
.LFE2:
	.size	_Z3dotPKiPVi, .-_Z3dotPKiPVi
	.align	1
	.globl	_Z4bothii
	.type	_Z4bothii, @function
_Z4bothii:
.LFB3:
	.loc 2 15 24
	.cfi_startproc
	addi	sp,sp,-48
	.cfi_def_cfa_offset 48
	sd	ra,40(sp)
	sd	s0,32(sp)
	sd	s1,24(sp)
	.cfi_offset 1, -8
	.cfi_offset 8, -16
	.cfi_offset 9, -24
	addi	s0,sp,48
	.cfi_def_cfa 8, 0
	mv	a5,a0
	mv	a4,a1
	sw	a5,-36(s0)
	mv	a5,a4
	sw	a5,-40(s0)
	.loc 2 16 16
	lw	a5,-36(s0)
	mv	a0,a5
	call	_ZL4flipi
	mv	a5,a0
	mv	s1,a5
	.loc 2 16 26 discriminator 1
	lw	a5,-40(s0)
	mv	a0,a5
	call	_Z4clipi
	mv	a5,a0
	.loc 2 16 28 discriminator 2
	subw	a5,s1,a5
	sext.w	a5,a5
	.loc 2 17 1
	mv	a0,a5
	ld	ra,40(sp)
	.cfi_restore 1
	ld	s0,32(sp)
	.cfi_restore 8
	.cfi_def_cfa 2, 48
	ld	s1,24(sp)
	.cfi_restore 9
	addi	sp,sp,48
	.cfi_def_cfa_offset 0
	jr	ra
	.cfi_endproc
.LFE3:
	.size	_Z4bothii, .-_Z4bothii
.Letext0:
	.ident	"GCC: (GNU) 16.2.0"
