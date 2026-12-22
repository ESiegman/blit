	.arch armv8.5-a
	.build_version macos,  27, 0
	.text
Ltext0:
	.file 1 "dot.cpp"
	.align	2
	.globl __Z4clipi
	.weak_definition __Z4clipi
__Z4clipi:
LFB0:
	.file 2 "../clip.hpp"
	.loc 2 1 24
	sub	sp, sp, #16
LCFI0:
	str	w0, [sp, 12]
	.loc 2 1 49
	ldr	w2, [sp, 12]
	ldr	w1, [sp, 12]
	mov	w0, 255
	cmp	w2, 255
	csel	w0, w1, w0, le
	.loc 2 1 52
	add	sp, sp, 16
LCFI1:
	ret
LFE0:
	.align	2
__ZL4flipi:
LFB1:
	.loc 1 3 24
	sub	sp, sp, #16
LCFI2:
	str	w0, [sp, 12]
	.loc 1 4 16
	ldr	w1, [sp, 12]
	mov	w0, 5
	eor	w0, w1, w0
	.loc 1 5 1
	add	sp, sp, 16
LCFI3:
	ret
LFE1:
	.align	2
	.globl __Z3dotPKiPVi
__Z3dotPKiPVi:
LFB2:
	.loc 1 7 42
	stp	x29, x30, [sp, -48]!
LCFI4:
	mov	x29, sp
LCFI5:
	str	x0, [x29, 24]
	str	x1, [x29, 16]
	.loc 1 8 9
	str	wzr, [x29, 44]
LBB2:
	.loc 1 10 14
	str	wzr, [x29, 40]
	.loc 1 10 19
	b	L6
L7:
	.loc 1 11 28
	ldrsw	x0, [x29, 40]
	.loc 1 11 29
	lsl	x0, x0, 2
	ldr	x1, [x29, 24]
	add	x0, x1, x0
	.loc 1 11 25
	ldr	w0, [x0]
	bl	__ZL4flipi
	mov	w1, w0
	.loc 1 11 18 discriminator 1
	ldr	w0, [x29, 44]
	add	w0, w0, w1
	str	w0, [x29, 44]
	.loc 1 11 14 discriminator 1
	ldr	x0, [x29, 16]
	ldr	w1, [x29, 44]
	str	w1, [x0]
	.loc 1 10 19 discriminator 1
	ldr	w0, [x29, 40]
	add	w0, w0, 1
	str	w0, [x29, 40]
L6:
	.loc 1 10 19 is_stmt 0 discriminator 2
	ldr	w0, [x29, 40]
	cmp	w0, 3
	cset	w0, le
	and	w0, w0, 255
	.loc 1 10 19 discriminator 3
	and	w0, w0, 1
	cmp	w0, 0
	bne	L7
LBE2:
	.loc 1 12 12 is_stmt 1
	ldr	w0, [x29, 44]
	.loc 1 13 1
	ldp	x29, x30, [sp], 48
LCFI6:
	ret
LFE2:
	.align	2
	.globl __Z4bothii
__Z4bothii:
LFB3:
	.loc 1 15 24
	stp	x29, x30, [sp, -48]!
LCFI7:
	mov	x29, sp
LCFI8:
	str	x19, [sp, 16]
LCFI9:
	str	w0, [x29, 44]
	str	w1, [x29, 40]
	.loc 1 16 16
	ldr	w0, [x29, 44]
	bl	__ZL4flipi
	mov	w19, w0
	.loc 1 16 26 discriminator 1
	ldr	w0, [x29, 40]
	bl	__Z4clipi
	.loc 1 16 28 discriminator 2
	sub	w0, w19, w0
	.loc 1 17 1
	ldr	x19, [sp, 16]
	ldp	x29, x30, [sp], 48
LCFI10:
	ret
LFE3:
	.section __TEXT,__eh_frame,coalesced,no_toc+strip_static_syms+live_support
EH_frame1:
	.set L$set$24,LECIE1-LSCIE1
	.long L$set$24
LSCIE1:
	.long	0
	.byte	0x3
	.ascii "zR\0"
	.uleb128 0x1
	.sleb128 -8
	.uleb128 0x1e
	.uleb128 0x1
	.byte	0x10
	.byte	0xc
	.uleb128 0x1f
	.uleb128 0
	.align	3
LECIE1:
LSFDE9:
	.set L$set$25,LEFDE9-LASFDE9
	.long L$set$25
LASFDE9:
	.long	LASFDE9-EH_frame1
	.quad	LFB0-.
	.set L$set$26,LFE0-LFB0
	.quad L$set$26
	.uleb128 0
	.byte	0x4
	.set L$set$27,LCFI0-LFB0
	.long L$set$27
	.byte	0xe
	.uleb128 0x10
	.byte	0x4
	.set L$set$28,LCFI1-LCFI0
	.long L$set$28
	.byte	0xe
	.uleb128 0
	.align	3
LEFDE9:
	.text
Letext0:
	.ident	"GCC: (Homebrew GCC 16.2.0) 16.2.0"
