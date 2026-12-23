	.file	"work.c"
	.option nopic
	.attribute arch, "rv32i2p1_m2p0_a2p1_c2p0_zicsr2p0_zmmul1p0_zaamo1p0_zalrsc1p0_zca1p0"
	.attribute unaligned_access, 0
	.attribute stack_align, 16
	.text
.Ltext0:
	.cfi_sections	.debug_frame
	.file 0 "@DIR@" "work.c"
	.align	1
	.type	scale, @function
scale:
.LFB0:
	.file 1 "work.c"
	.loc 1 14 51
	.cfi_startproc
	.loc 1 14 62
	slli	a5,a0,1
	.loc 1 14 67
	add	a0,a5,a0
	ret
	.cfi_endproc
.LFE0:
	.size	scale, .-scale
	.align	1
	.type	limit, @function
limit:
.LFB1:
	.loc 1 16 51
	.cfi_startproc
	.loc 1 19 8
	li	a5,-20
	bge	a0,a5,.L3
	mv	a0,a5
.L3:
	.loc 1 17 8
	li	a5,20
	ble	a0,a5,.L4
	mv	a0,a5
.L4:
	.loc 1 22 1
	ret
	.cfi_endproc
.LFE1:
	.size	limit, .-limit
	.align	1
	.type	fold, @function
fold:
.LFB2:
	.loc 1 24 50
	.cfi_startproc
	addi	sp,sp,-16
	.cfi_def_cfa_offset 16
	sw	ra,12(sp)
	sw	s0,8(sp)
	.cfi_offset 1, -4
	.cfi_offset 8, -8
	mv	s0,a0
	.loc 1 25 8
	li	a5,1
	ble	a0,a5,.L5
	sw	s1,4(sp)
	.loc 1 27 12
	addi	a0,a0,-1
	.cfi_offset 9, -12
	call	fold
	mv	s1,a0
	.loc 1 27 26 discriminator 1
	addi	a0,s0,-2
	call	fold
	.loc 1 27 24 discriminator 2
	add	a0,s1,a0
	.loc 1 27 24 is_stmt 0
	lw	s1,4(sp)
	.cfi_restore 9
.L5:
	.loc 1 28 1 is_stmt 1
	lw	ra,12(sp)
	.cfi_restore 1
	lw	s0,8(sp)
	.cfi_restore 8
	addi	sp,sp,16
	.cfi_def_cfa_offset 0
	jr	ra
	.cfi_endproc
.LFE2:
	.size	fold, .-fold
	.align	1
	.type	kind, @function
kind:
.LFB3:
	.loc 1 30 50
	.cfi_startproc
	.loc 1 31 15
	andi	a5,a0,7
	.loc 1 31 5
	li	a4,5
	bgtu	a5,a4,.L10
	slli	a5,a5,2
	lla	a4,.L12
	add	a5,a5,a4
	lw	a5,0(a5)
	add	a5,a5,a4
	jr	a5
	.section	.rodata
	.align	2
	.align	2
.L12:
	.word	.L17-.L12
	.word	.L18-.L12
	.word	.L15-.L12
	.word	.L14-.L12
	.word	.L13-.L12
	.word	.L11-.L12
	.text
.L17:
	.loc 1 32 20
	li	a0,3
	ret
.L15:
	.loc 1 34 20
	li	a0,15
	ret
.L14:
	.loc 1 35 20
	li	a0,92
	ret
.L13:
	.loc 1 36 20
	li	a0,65
	ret
.L11:
	.loc 1 37 20
	li	a0,35
	ret
.L10:
	.loc 1 40 8
	slti	a0,a0,1001
	seqz	a0,a0
	neg	a0,a0
	ret
.L18:
	.loc 1 31 5
	li	a0,14
	.loc 1 43 1
	ret
	.cfi_endproc
.LFE3:
	.size	kind, .-kind
	.align	2
	.globl	handler
	.type	handler, @function
handler:
.LFB4:
	.loc 1 48 59
	.cfi_startproc
	addi	sp,sp,-16
	.cfi_def_cfa_offset 16
	sw	t0,12(sp)
	sw	a4,8(sp)
	sw	a5,4(sp)
	.cfi_offset 5, -4
	.cfi_offset 14, -8
	.cfi_offset 15, -12
	.loc 1 49 5
	lla	a4,asked
	lw	a5,0(a4)
	addi	a5,a5,1
	sw	a5,0(a4)
	.loc 1 50 5
 #APP
# 50 "work.c" 1
	csrr t0, mepc; addi t0, t0, 4; csrw mepc, t0
# 0 "" 2
	.loc 1 51 1
 #NO_APP
	lw	t0,12(sp)
	.cfi_restore 5
	lw	a4,8(sp)
	.cfi_restore 14
	lw	a5,4(sp)
	.cfi_restore 15
	addi	sp,sp,16
	.cfi_def_cfa_offset 0
	mret
	.cfi_endproc
.LFE4:
	.size	handler, .-handler
	.align	1
	.globl	work
	.type	work, @function
work:
.LFB5:
	.loc 1 58 16
	.cfi_startproc
	addi	sp,sp,-32
	.cfi_def_cfa_offset 32
	sw	ra,28(sp)
	sw	s0,24(sp)
	sw	s1,20(sp)
	sw	s2,16(sp)
	sw	s3,12(sp)
	sw	s4,8(sp)
	.cfi_offset 1, -4
	.cfi_offset 8, -8
	.cfi_offset 9, -12
	.cfi_offset 18, -16
	.cfi_offset 19, -20
	.cfi_offset 20, -24
	lla	s2,.LANCHOR0
	lla	s1,.LANCHOR1
	.loc 1 58 16
	li	s0,4
	.loc 1 59 9
	li	s3,0
.LBB2:
	.loc 1 60 23 discriminator 1
	li	s4,8
.L22:
	.loc 1 61 22
	lw	a5,0(s2)
	mv	a0,s0
	jalr	a5
	.loc 1 61 20 discriminator 1
	sw	a0,0(s1)
	.loc 1 62 13
	add	s3,s3,a0
	.loc 1 60 23 discriminator 1
	addi	s2,s2,4
	addi	s0,s0,1
	addi	s1,s1,4
	bne	s0,s4,.L22
.LBE2:
	.loc 1 64 5
 #APP
# 64 "work.c" 1
	ecall
# 0 "" 2
	.loc 1 65 16
 #NO_APP
	lw	a0,asked
	.loc 1 66 1
	add	a0,a0,s3
	lw	ra,28(sp)
	.cfi_restore 1
	lw	s0,24(sp)
	.cfi_restore 8
	lw	s1,20(sp)
	.cfi_restore 9
	lw	s2,16(sp)
	.cfi_restore 18
	lw	s3,12(sp)
	.cfi_restore 19
	lw	s4,8(sp)
	.cfi_restore 20
	addi	sp,sp,32
	.cfi_def_cfa_offset 0
	jr	ra
	.cfi_endproc
.LFE5:
	.size	work, .-work
	.align	1
	.globl	main
	.type	main, @function
main:
.LFB6:
	.loc 1 71 16
	.cfi_startproc
	addi	sp,sp,-16
	.cfi_def_cfa_offset 16
	sw	ra,12(sp)
	.cfi_offset 1, -4
	.loc 1 72 18
	call	work
	.loc 1 72 16 discriminator 1
	sw	a0,.LANCHOR1+20,a5
	.loc 1 73 5
	call	fill
	.loc 1 75 9 discriminator 1
	lla	a4,asked
.L26:
	lw	a5,0(a4)
	addi	a5,a5,1
	sw	a5,0(a4)
	j	.L26
	.cfi_endproc
.LFE6:
	.size	main, .-main
	.section	.start,"ax",@progbits
	.align	1
	.globl	_start
	.type	_start, @function
_start:
.LFB7:
	.loc 1 79 61
	.cfi_startproc
	.loc 1 79 63
 #APP
# 79 "work.c" 1
	la sp, _estack; la t0, handler; csrw mtvec, t0; j main
# 0 "" 2
	.loc 1 79 137
 #NO_APP
	.cfi_endproc
.LFE7:
	.size	_start, .-_start
	.globl	asked
	.globl	samples
	.bss
	.align	2
	.set	.LANCHOR1,. + 0
	.type	samples, @object
	.size	samples, 24
samples:
	.zero	24
	.section	.rodata
	.align	2
	.set	.LANCHOR0,. + 0
	.type	steps, @object
	.size	steps, 16
steps:
	.word	scale
	.word	limit
	.word	fold
	.word	kind
	.section	.sbss,"aw",@nobits
	.align	2
	.type	asked, @object
	.size	asked, 4
asked:
	.zero	4
	.text
.Letext0:
	.section	.debug_info,"",@progbits
.Ldebug_info0:
	.4byte	0xd1
	.2byte	0x5
	.byte	0x1
	.byte	0x4
	.4byte	.Ldebug_abbrev0
	.uleb128 0x4
	.4byte	.LASF11
	.byte	0x1d
	.byte	0x3
	.4byte	0x31647
	.4byte	.LASF0
	.4byte	.LASF1
	.4byte	.LLRL0
	.4byte	0
	.4byte	.Ldebug_line0
	.uleb128 0x2
	.4byte	.LASF2
	.byte	0xb
	.byte	0x5
	.uleb128 0x5
	.byte	0x3
	.4byte	samples
	.uleb128 0x2
	.4byte	.LASF3
	.byte	0xc
	.byte	0xe
	.uleb128 0x5
	.byte	0x3
	.4byte	asked
	.uleb128 0x5
	.4byte	.LASF12
	.byte	0x1
	.byte	0x44
	.byte	0x6
	.uleb128 0x6
	.4byte	.LASF4
	.byte	0x1
	.byte	0x4f
	.byte	0x30
	.4byte	.LFB7
	.4byte	.LFE7-.LFB7
	.uleb128 0x1
	.byte	0x9c
	.uleb128 0x3
	.4byte	.LASF5
	.byte	0x47
	.4byte	.LFB6
	.4byte	.LFE6-.LFB6
	.uleb128 0x1
	.byte	0x9c
	.uleb128 0x3
	.4byte	.LASF6
	.byte	0x3a
	.4byte	.LFB5
	.4byte	.LFE5-.LFB5
	.uleb128 0x1
	.byte	0x9c
	.uleb128 0x7
	.4byte	.LASF13
	.byte	0x1
	.byte	0x30
	.byte	0x2d
	.byte	0x4
	.4byte	.LFB4
	.4byte	.LFE4-.LFB4
	.uleb128 0x1
	.byte	0x9c
	.uleb128 0x1
	.4byte	.LASF7
	.byte	0x1e
	.4byte	.LFB3
	.4byte	.LFE3-.LFB3
	.uleb128 0x1
	.byte	0x9c
	.uleb128 0x8
	.4byte	.LASF8
	.byte	0x1
	.byte	0x18
	.byte	0x26
	.4byte	.LFB2
	.4byte	.LFE2-.LFB2
	.uleb128 0x1
	.byte	0x9c
	.uleb128 0x1
	.4byte	.LASF9
	.byte	0x10
	.4byte	.LFB1
	.4byte	.LFE1-.LFB1
	.uleb128 0x1
	.byte	0x9c
	.uleb128 0x1
	.4byte	.LASF10
	.byte	0xe
	.4byte	.LFB0
	.4byte	.LFE0-.LFB0
	.uleb128 0x1
	.byte	0x9c
	.byte	0
	.section	.debug_abbrev,"",@progbits
.Ldebug_abbrev0:
	.uleb128 0x1
	.uleb128 0x2e
	.byte	0
	.uleb128 0x3
	.uleb128 0xe
	.uleb128 0x3a
	.uleb128 0x21
	.sleb128 1
	.uleb128 0x3b
	.uleb128 0xb
	.uleb128 0x39
	.uleb128 0x21
	.sleb128 38
	.uleb128 0x11
	.uleb128 0x1
	.uleb128 0x12
	.uleb128 0x6
	.uleb128 0x40
	.uleb128 0x18
	.uleb128 0x7a
	.uleb128 0x19
	.byte	0
	.byte	0
	.uleb128 0x2
	.uleb128 0x34
	.byte	0
	.uleb128 0x3
	.uleb128 0xe
	.uleb128 0x3a
	.uleb128 0x21
	.sleb128 1
	.uleb128 0x3b
	.uleb128 0xb
	.uleb128 0x39
	.uleb128 0xb
	.uleb128 0x3f
	.uleb128 0x19
	.uleb128 0x2
	.uleb128 0x18
	.byte	0
	.byte	0
	.uleb128 0x3
	.uleb128 0x2e
	.byte	0
	.uleb128 0x3f
	.uleb128 0x19
	.uleb128 0x3
	.uleb128 0xe
	.uleb128 0x3a
	.uleb128 0x21
	.sleb128 1
	.uleb128 0x3b
	.uleb128 0xb
	.uleb128 0x39
	.uleb128 0x21
	.sleb128 5
	.uleb128 0x11
	.uleb128 0x1
	.uleb128 0x12
	.uleb128 0x6
	.uleb128 0x40
	.uleb128 0x18
	.uleb128 0x7c
	.uleb128 0x19
	.byte	0
	.byte	0
	.uleb128 0x4
	.uleb128 0x11
	.byte	0x1
	.uleb128 0x25
	.uleb128 0xe
	.uleb128 0x13
	.uleb128 0xb
	.uleb128 0x90
	.uleb128 0xb
	.uleb128 0x91
	.uleb128 0x6
	.uleb128 0x3
	.uleb128 0x1f
	.uleb128 0x1b
	.uleb128 0x1f
	.uleb128 0x55
	.uleb128 0x17
	.uleb128 0x11
	.uleb128 0x1
	.uleb128 0x10
	.uleb128 0x17
	.byte	0
	.byte	0
	.uleb128 0x5
	.uleb128 0x2e
	.byte	0
	.uleb128 0x3f
	.uleb128 0x19
	.uleb128 0x3
	.uleb128 0xe
	.uleb128 0x3a
	.uleb128 0xb
	.uleb128 0x3b
	.uleb128 0xb
	.uleb128 0x39
	.uleb128 0xb
	.uleb128 0x3c
	.uleb128 0x19
	.byte	0
	.byte	0
	.uleb128 0x6
	.uleb128 0x2e
	.byte	0
	.uleb128 0x3f
	.uleb128 0x19
	.uleb128 0x3
	.uleb128 0xe
	.uleb128 0x3a
	.uleb128 0xb
	.uleb128 0x3b
	.uleb128 0xb
	.uleb128 0x39
	.uleb128 0xb
	.uleb128 0x11
	.uleb128 0x1
	.uleb128 0x12
	.uleb128 0x6
	.uleb128 0x40
	.uleb128 0x18
	.uleb128 0x7a
	.uleb128 0x19
	.byte	0
	.byte	0
	.uleb128 0x7
	.uleb128 0x2e
	.byte	0
	.uleb128 0x3f
	.uleb128 0x19
	.uleb128 0x3
	.uleb128 0xe
	.uleb128 0x3a
	.uleb128 0xb
	.uleb128 0x3b
	.uleb128 0xb
	.uleb128 0x39
	.uleb128 0xb
	.uleb128 0x88
	.uleb128 0xb
	.uleb128 0x11
	.uleb128 0x1
	.uleb128 0x12
	.uleb128 0x6
	.uleb128 0x40
	.uleb128 0x18
	.uleb128 0x7a
	.uleb128 0x19
	.byte	0
	.byte	0
	.uleb128 0x8
	.uleb128 0x2e
	.byte	0
	.uleb128 0x3
	.uleb128 0xe
	.uleb128 0x3a
	.uleb128 0xb
	.uleb128 0x3b
	.uleb128 0xb
	.uleb128 0x39
	.uleb128 0xb
	.uleb128 0x11
	.uleb128 0x1
	.uleb128 0x12
	.uleb128 0x6
	.uleb128 0x40
	.uleb128 0x18
	.uleb128 0x7c
	.uleb128 0x19
	.byte	0
	.byte	0
	.byte	0
	.section	.debug_aranges,"",@progbits
	.4byte	0x24
	.2byte	0x2
	.4byte	.Ldebug_info0
	.byte	0x4
	.byte	0
	.2byte	0
	.2byte	0
	.4byte	.Ltext0
	.4byte	.Letext0-.Ltext0
	.4byte	.LFB7
	.4byte	.LFE7-.LFB7
	.4byte	0
	.4byte	0
	.section	.debug_rnglists,"",@progbits
.Ldebug_ranges0:
	.4byte	.Ldebug_ranges3-.Ldebug_ranges2
.Ldebug_ranges2:
	.2byte	0x5
	.byte	0x4
	.byte	0
	.4byte	0
.LLRL0:
	.byte	0x7
	.4byte	.Ltext0
	.uleb128 .Letext0-.Ltext0
	.byte	0x7
	.4byte	.LFB7
	.uleb128 .LFE7-.LFB7
	.byte	0
.Ldebug_ranges3:
	.section	.debug_line,"",@progbits
.Ldebug_line0:
	.section	.debug_str,"MS",@progbits,1
.LASF4:
	.string	"_start"
.LASF13:
	.string	"handler"
.LASF12:
	.string	"fill"
.LASF3:
	.string	"asked"
.LASF11:
	.string	"GNU C23 15.3.0 -ftls-model=local-exec -mabi=ilp32 -mcmodel=medany -misa-spec=20191213 -march=rv32imac_zicsr_zmmul_zaamo_zalrsc_zca -g1 -O1 -fno-asynchronous-unwind-tables -fno-inline -ffreestanding"
.LASF6:
	.string	"work"
.LASF7:
	.string	"kind"
.LASF9:
	.string	"limit"
.LASF5:
	.string	"main"
.LASF10:
	.string	"scale"
.LASF2:
	.string	"samples"
.LASF8:
	.string	"fold"
	.section	.debug_line_str,"MS",@progbits,1
.LASF0:
	.string	"work.c"
.LASF1:
	.string	"@DIR@"
	.ident	"GCC: (15.3.0-24) 15.3.0"
	.section	.note.GNU-stack,"",@progbits
