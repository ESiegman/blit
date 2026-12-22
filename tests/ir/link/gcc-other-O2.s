	.arch armv8.5-a
	.build_version macos,  27, 0
	.text
Ltext0:
	.file 1 "dot.cpp"
	.align	2
	.p2align 5,,15
	.globl __Z3dotPKiPVi
__Z3dotPKiPVi:
LFB2:
	.loc 1 7 42
LVL0:
	.loc 1 8 5
	.loc 1 9 9
LBB9:
	.loc 1 10 19 discriminator 2
	.loc 1 11 9
LBB10:
LBB11:
	.loc 1 4 5
	.loc 1 4 16 is_stmt 0 discriminator 32768
	ldr	w2, [x0]
	mov	w4, 5
	eor	w2, w2, w4
LVL1:
LBE11:
LBE10:
	.loc 1 11 14 discriminator 32769
	str	w2, [x1]
	.loc 1 10 19 is_stmt 1 discriminator 1
LVL2:
	.loc 1 10 19 discriminator 2
	.loc 1 11 9
LBB15:
LBB12:
	.loc 1 4 5
	.loc 1 4 16 is_stmt 0 discriminator 65536
	ldr	w3, [x0, 4]
	eor	w3, w3, w4
LBE12:
LBE15:
	.loc 1 11 18 discriminator 65537
	add	w3, w3, w2
LVL3:
	.loc 1 11 14 discriminator 65537
	str	w3, [x1]
	.loc 1 10 19 is_stmt 1 discriminator 1
LVL4:
	.loc 1 10 19 discriminator 2
	.loc 1 11 9
LBB16:
LBB13:
	.loc 1 4 5
	.loc 1 4 16 is_stmt 0 discriminator 98304
	ldr	w2, [x0, 8]
	eor	w2, w2, w4
LBE13:
LBE16:
	.loc 1 11 18 discriminator 98305
	add	w2, w2, w3
LVL5:
	.loc 1 11 14 discriminator 98305
	str	w2, [x1]
	.loc 1 10 19 is_stmt 1 discriminator 1
LVL6:
	.loc 1 10 19 discriminator 2
	.loc 1 11 9
LBB17:
LBB14:
	.loc 1 4 5
	.loc 1 4 16 is_stmt 0 discriminator 131072
	ldr	w0, [x0, 12]
LVL7:
	eor	w0, w0, w4
LBE14:
LBE17:
	.loc 1 11 18 discriminator 131073
	add	w0, w0, w2
LVL8:
	.loc 1 11 14 discriminator 131073
	str	w0, [x1]
	.loc 1 10 19 is_stmt 1 discriminator 1
LVL9:
	.loc 1 10 19 discriminator 2
LBE9:
	.loc 1 12 5
	.loc 1 13 1 is_stmt 0
	ret
LFE2:
	.align	2
	.p2align 5,,15
	.globl __Z4bothii
__Z4bothii:
LFB3:
	.loc 1 15 24 is_stmt 1
LVL10:
	.loc 1 16 5
LBB18:
LBB19:
	.loc 1 4 5
LBE19:
LBE18:
LBB22:
LBB23:
	.file 2 "../clip.hpp"
	.loc 2 1 26
LBE23:
LBE22:
LBB26:
LBB20:
	.loc 1 4 16 is_stmt 0
	mov	w2, 5
LBE20:
LBE26:
LBB27:
LBB24:
	.loc 2 1 49
	cmp	w1, 255
LBE24:
LBE27:
LBB28:
LBB21:
	.loc 1 4 16
	eor	w0, w0, w2
LVL11:
LBE21:
LBE28:
LBB29:
LBB25:
	.loc 2 1 49
	mov	w2, 255
	csel	w1, w1, w2, le
LVL12:
LBE25:
LBE29:
	.loc 1 17 1
	sub	w0, w0, w1
LVL13:
	ret
LFE3:
	.text
Letext0:
	.ident	"GCC: (Homebrew GCC 16.2.0) 16.2.0"
