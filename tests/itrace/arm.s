	.cpu cortex-m3
	.arch armv7-m
	.fpu softvfp
	.eabi_attribute 20, 1
	.eabi_attribute 21, 1
	.eabi_attribute 23, 3
	.eabi_attribute 24, 1
	.eabi_attribute 25, 1
	.eabi_attribute 26, 1
	.eabi_attribute 30, 1
	.eabi_attribute 34, 1
	.eabi_attribute 18, 4
	.file	"work.c"
	.text
.Ltext0:
	.cfi_sections	.debug_frame
	.file 1 "work.c"
	.align	1
	.syntax unified
	.thumb
	.thumb_func
	.type	scale, %function
scale:
.LFB0:
	.loc 1 14 51
	.cfi_startproc
	@ args = 0, pretend = 0, frame = 0
	@ frame_needed = 0, uses_anonymous_args = 0
	@ link register save eliminated.
	.loc 1 14 67
	add	r0, r0, r0, lsl #1
	bx	lr
	.cfi_endproc
.LFE0:
	.size	scale, .-scale
	.align	1
	.syntax unified
	.thumb
	.thumb_func
	.type	limit, %function
limit:
.LFB1:
	.loc 1 16 51
	.cfi_startproc
	@ args = 0, pretend = 0, frame = 0
	@ frame_needed = 0, uses_anonymous_args = 0
	@ link register save eliminated.
	.loc 1 19 8
	mvn	r3, #19
	cmp	r0, r3
	it	lt
	movlt	r0, r3
	.loc 1 22 1
	cmp	r0, #20
	it	ge
	movge	r0, #20
	bx	lr
	.cfi_endproc
.LFE1:
	.size	limit, .-limit
	.align	1
	.syntax unified
	.thumb
	.thumb_func
	.type	fold, %function
fold:
.LFB2:
	.loc 1 24 50
	.cfi_startproc
	@ args = 0, pretend = 0, frame = 0
	@ frame_needed = 0, uses_anonymous_args = 0
	push	{r3, r4, r5, lr}
	.cfi_def_cfa_offset 16
	.cfi_offset 3, -16
	.cfi_offset 4, -12
	.cfi_offset 5, -8
	.cfi_offset 14, -4
	mov	r4, r0
	.loc 1 25 8
	cmp	r0, #1
	ble	.L3
	.loc 1 27 12
	subs	r0, r0, #1
	bl	fold
	mov	r5, r0
	.loc 1 27 26 discriminator 1
	subs	r0, r4, #2
	bl	fold
	.loc 1 27 24 discriminator 2
	add	r5, r5, r0
	mov	r0, r5
.L3:
	.loc 1 28 1
	pop	{r3, r4, r5, pc}
	.cfi_endproc
.LFE2:
	.size	fold, .-fold
	.align	1
	.syntax unified
	.thumb
	.thumb_func
	.type	kind, %function
kind:
.LFB3:
	.loc 1 30 50
	.cfi_startproc
	@ args = 0, pretend = 0, frame = 0
	@ frame_needed = 0, uses_anonymous_args = 0
	@ link register save eliminated.
	.loc 1 31 15
	and	r3, r0, #7
	.loc 1 31 5
	cmp	r3, #5
	bhi	.L8
	tbb	[pc, r3]
.L10:
	.byte	(.L15-.L10)/2
	.byte	(.L16-.L10)/2
	.byte	(.L13-.L10)/2
	.byte	(.L12-.L10)/2
	.byte	(.L11-.L10)/2
	.byte	(.L9-.L10)/2
	.p2align 1
.L15:
	.loc 1 32 20
	movs	r0, #3
	bx	lr
.L13:
	.loc 1 34 20
	movs	r0, #15
	bx	lr
.L12:
	.loc 1 35 20
	movs	r0, #92
	bx	lr
.L11:
	.loc 1 36 20
	movs	r0, #65
	bx	lr
.L9:
	.loc 1 37 20
	movs	r0, #35
	bx	lr
.L8:
	.loc 1 40 8
	cmp	r0, #1000
	mov	r0, #-1
	it	le
	movle	r0, #0
	bx	lr
.L16:
	.loc 1 31 5
	movs	r0, #14
	.loc 1 43 1
	bx	lr
	.cfi_endproc
.LFE3:
	.size	kind, .-kind
	.align	1
	.global	handler
	.syntax unified
	.thumb
	.thumb_func
	.type	handler, %function
handler:
.LFB4:
	.loc 1 53 20
	.cfi_startproc
	@ args = 0, pretend = 0, frame = 0
	@ frame_needed = 0, uses_anonymous_args = 0
	@ link register save eliminated.
	.loc 1 54 5
	ldr	r2, .L18
	ldr	r3, [r2]
	adds	r3, r3, #1
	str	r3, [r2]
	.loc 1 55 1
	bx	lr
.L19:
	.align	2
.L18:
	.word	.LANCHOR0
	.cfi_endproc
.LFE4:
	.size	handler, .-handler
	.align	1
	.global	work
	.syntax unified
	.thumb
	.thumb_func
	.type	work, %function
work:
.LFB5:
	.loc 1 58 16
	.cfi_startproc
	@ args = 0, pretend = 0, frame = 0
	@ frame_needed = 0, uses_anonymous_args = 0
	push	{r3, r4, r5, r6, r7, lr}
	.cfi_def_cfa_offset 24
	.cfi_offset 3, -24
	.cfi_offset 4, -20
	.cfi_offset 5, -16
	.cfi_offset 6, -12
	.cfi_offset 7, -8
	.cfi_offset 14, -4
	ldr	r7, .L24
	ldr	r6, .L24+4
	.loc 1 58 16
	movs	r4, #4
	.loc 1 59 9
	movs	r5, #0
.L21:
.LBB2:
	.loc 1 61 27
	ldr	r3, [r7], #4
	.loc 1 61 22
	mov	r0, r4
	blx	r3
	.loc 1 61 20 discriminator 1
	str	r0, [r6], #4
	.loc 1 62 13
	add	r5, r5, r0
	.loc 1 60 23 discriminator 1
	adds	r4, r4, #1
	cmp	r4, #8
	bne	.L21
.LBE2:
	.loc 1 64 5
	.syntax unified
@ 64 "work.c" 1
	svc 0
@ 0 "" 2
	.loc 1 65 16
	.thumb
	.syntax unified
	ldr	r3, .L24+8
	ldr	r0, [r3]
	.loc 1 66 1
	add	r0, r0, r5
	pop	{r3, r4, r5, r6, r7, pc}
.L25:
	.align	2
.L24:
	.word	.LANCHOR1
	.word	.LANCHOR0+4
	.word	.LANCHOR0
	.cfi_endproc
.LFE5:
	.size	work, .-work
	.align	1
	.global	main
	.syntax unified
	.thumb
	.thumb_func
	.type	main, %function
main:
.LFB6:
	.loc 1 71 16
	.cfi_startproc
	@ Volatile: function does not return.
	@ args = 0, pretend = 0, frame = 0
	@ frame_needed = 0, uses_anonymous_args = 0
	push	{r3, lr}
	.cfi_def_cfa_offset 8
	.cfi_offset 3, -8
	.cfi_offset 14, -4
	.loc 1 72 18
	bl	work
	.loc 1 72 16 discriminator 1
	ldr	r3, .L29
	str	r0, [r3, #24]
	.loc 1 73 5
	bl	fill
	.loc 1 75 9 discriminator 1
	ldr	r2, .L29
.L27:
	ldr	r3, [r2]
	adds	r3, r3, #1
	str	r3, [r2]
	b	.L27
.L30:
	.align	2
.L29:
	.word	.LANCHOR0
	.cfi_endproc
.LFE6:
	.size	main, .-main
	.align	1
	.global	reset
	.syntax unified
	.thumb
	.thumb_func
	.type	reset, %function
reset:
.LFB7:
	.loc 1 81 18
	.cfi_startproc
	@ Volatile: function does not return.
	@ args = 0, pretend = 0, frame = 0
	@ frame_needed = 0, uses_anonymous_args = 0
	push	{r3, lr}
	.cfi_def_cfa_offset 8
	.cfi_offset 3, -8
	.cfi_offset 14, -4
	.loc 1 81 20
	bl	main
	.cfi_endproc
.LFE7:
	.size	reset, .-reset
	.global	vectors
	.global	asked
	.global	samples
	.section	.rodata
	.align	2
	.set	.LANCHOR1,. + 0
	.type	steps, %object
	.size	steps, 16
steps:
	.word	scale
	.word	limit
	.word	fold
	.word	kind
	.bss
	.align	2
	.set	.LANCHOR0,. + 0
	.type	asked, %object
	.size	asked, 4
asked:
	.space	4
	.type	samples, %object
	.size	samples, 24
samples:
	.space	24
	.section	.vectors,"a"
	.align	2
	.type	vectors, %object
	.size	vectors, 64
vectors:
	.word	_estack
	.word	reset
	.space	36
	.word	handler
	.space	16
	.text
.Letext0:
	.section	.debug_info,"",%progbits
.Ldebug_info0:
	.4byte	0xe6
	.2byte	0x5
	.byte	0x1
	.byte	0x4
	.4byte	.Ldebug_abbrev0
	.uleb128 0x4
	.4byte	.LASF12
	.byte	0x1d
	.byte	0x3
	.4byte	0x31647
	.4byte	.LASF13
	.4byte	.LASF14
	.4byte	.Ltext0
	.4byte	.Letext0-.Ltext0
	.4byte	.Ldebug_line0
	.uleb128 0x1
	.4byte	.LASF0
	.byte	0xb
	.byte	0x5
	.uleb128 0x5
	.byte	0x3
	.4byte	samples
	.uleb128 0x1
	.4byte	.LASF1
	.byte	0xc
	.byte	0xe
	.uleb128 0x5
	.byte	0x3
	.4byte	asked
	.uleb128 0x5
	.4byte	.LASF2
	.byte	0x1
	.byte	0x45
	.byte	0x11
	.uleb128 0x1
	.4byte	.LASF3
	.byte	0x52
	.byte	0x39
	.uleb128 0x5
	.byte	0x3
	.4byte	vectors
	.uleb128 0x6
	.4byte	.LASF15
	.byte	0x1
	.byte	0x44
	.byte	0x6
	.uleb128 0x2
	.4byte	.LASF4
	.byte	0x51
	.byte	0x6
	.4byte	.LFB7
	.4byte	.LFE7-.LFB7
	.uleb128 0x1
	.byte	0x9c
	.uleb128 0x2
	.4byte	.LASF5
	.byte	0x47
	.byte	0x5
	.4byte	.LFB6
	.4byte	.LFE6-.LFB6
	.uleb128 0x1
	.byte	0x9c
	.uleb128 0x2
	.4byte	.LASF6
	.byte	0x3a
	.byte	0x5
	.4byte	.LFB5
	.4byte	.LFE5-.LFB5
	.uleb128 0x1
	.byte	0x9c
	.uleb128 0x7
	.4byte	.LASF7
	.byte	0x1
	.byte	0x35
	.byte	0x6
	.4byte	.LFB4
	.4byte	.LFE4-.LFB4
	.uleb128 0x1
	.byte	0x9c
	.uleb128 0x3
	.4byte	.LASF8
	.byte	0x1e
	.4byte	.LFB3
	.4byte	.LFE3-.LFB3
	.uleb128 0x1
	.byte	0x9c
	.uleb128 0x8
	.4byte	.LASF9
	.byte	0x1
	.byte	0x18
	.byte	0x26
	.4byte	.LFB2
	.4byte	.LFE2-.LFB2
	.uleb128 0x1
	.byte	0x9c
	.uleb128 0x3
	.4byte	.LASF10
	.byte	0x10
	.4byte	.LFB1
	.4byte	.LFE1-.LFB1
	.uleb128 0x1
	.byte	0x9c
	.uleb128 0x3
	.4byte	.LASF11
	.byte	0xe
	.4byte	.LFB0
	.4byte	.LFE0-.LFB0
	.uleb128 0x1
	.byte	0x9c
	.byte	0
	.section	.debug_abbrev,"",%progbits
.Ldebug_abbrev0:
	.uleb128 0x1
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
	.uleb128 0x2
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
	.uleb128 0x3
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
	.uleb128 0xe
	.uleb128 0x1b
	.uleb128 0xe
	.uleb128 0x11
	.uleb128 0x1
	.uleb128 0x12
	.uleb128 0x6
	.uleb128 0x10
	.uleb128 0x17
	.byte	0
	.byte	0
	.uleb128 0x5
	.uleb128 0x34
	.byte	0
	.uleb128 0x3
	.uleb128 0xe
	.uleb128 0x3a
	.uleb128 0xb
	.uleb128 0x3b
	.uleb128 0xb
	.uleb128 0x39
	.uleb128 0xb
	.uleb128 0x3f
	.uleb128 0x19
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
	.uleb128 0x3c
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
	.section	.debug_aranges,"",%progbits
	.4byte	0x1c
	.2byte	0x2
	.4byte	.Ldebug_info0
	.byte	0x4
	.byte	0
	.2byte	0
	.2byte	0
	.4byte	.Ltext0
	.4byte	.Letext0-.Ltext0
	.4byte	0
	.4byte	0
	.section	.debug_line,"",%progbits
.Ldebug_line0:
	.section	.debug_str,"MS",%progbits,1
.LASF7:
	.ascii	"handler\000"
.LASF2:
	.ascii	"_estack\000"
.LASF6:
	.ascii	"work\000"
.LASF13:
	.ascii	"work.c\000"
.LASF15:
	.ascii	"fill\000"
.LASF9:
	.ascii	"fold\000"
.LASF1:
	.ascii	"asked\000"
.LASF12:
	.ascii	"GNU C23 15.3.1 20260627 -ftls-model=local-exec -mcp"
	.ascii	"u=cortex-m3 -mthumb -mfloat-abi=soft -march=armv7-m"
	.ascii	" -g1 -O1 -fno-asynchronous-unwind-tables -fno-inlin"
	.ascii	"e -ffreestanding\000"
.LASF4:
	.ascii	"reset\000"
.LASF8:
	.ascii	"kind\000"
.LASF10:
	.ascii	"limit\000"
.LASF5:
	.ascii	"main\000"
.LASF11:
	.ascii	"scale\000"
.LASF0:
	.ascii	"samples\000"
.LASF3:
	.ascii	"vectors\000"
.LASF14:
	.ascii	"@DIR@\000"
	.ident	"GCC: (15:15.3.rel1-1) 15.3.1 20260627"
