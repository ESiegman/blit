	.file	"dot.cpp"
	.option nopic
	.attribute arch, "rv64i2p1_m2p0_a2p1_f2p2_d2p2_c2p0_zicsr2p0_zifencei2p0_zmmul1p0_zaamo1p0_zalrsc1p0_zca1p0_zcd1p0"
	.attribute unaligned_access, 0
	.attribute stack_align, 16
	.text
.Ltext0:
	.file 0 "/src" "dot.cpp"
	.align	1
	.globl	_Z3dotPKiPVi
	.type	_Z3dotPKiPVi, @function
_Z3dotPKiPVi:
.LFB2:
	.file 1 "dot.cpp"
	.loc 1 7 42
	.cfi_startproc
.LVL0:
	.loc 1 8 5
	.loc 1 9 9
.LBB9:
	.loc 1 10 19 discriminator 2
	.loc 1 11 9
.LBB10:
.LBB11:
	.loc 1 4 5
	.loc 1 4 16 is_stmt 0 discriminator 32768
	lw	a5,0(a0)
	xori	a5,a5,5
.LVL1:
.LBE11:
.LBE10:
	.loc 1 11 14 discriminator 32769
	sw	a5,0(a1)
	.loc 1 10 19 is_stmt 1 discriminator 1
.LVL2:
	.loc 1 10 19 discriminator 2
	.loc 1 11 9
.LBB15:
.LBB12:
	.loc 1 4 5
	.loc 1 4 16 is_stmt 0 discriminator 65536
	lw	a4,4(a0)
	xori	a4,a4,5
.LBE12:
.LBE15:
	.loc 1 11 18 discriminator 65537
	addw	a4,a4,a5
.LVL3:
	.loc 1 11 14 discriminator 65537
	sw	a4,0(a1)
	.loc 1 10 19 is_stmt 1 discriminator 1
.LVL4:
	.loc 1 10 19 discriminator 2
	.loc 1 11 9
.LBB16:
.LBB13:
	.loc 1 4 5
	.loc 1 4 16 is_stmt 0 discriminator 98304
	lw	a5,8(a0)
	xori	a5,a5,5
.LBE13:
.LBE16:
	.loc 1 11 18 discriminator 98305
	addw	a5,a5,a4
.LVL5:
	.loc 1 11 14 discriminator 98305
	sw	a5,0(a1)
	.loc 1 10 19 is_stmt 1 discriminator 1
.LVL6:
	.loc 1 10 19 discriminator 2
	.loc 1 11 9
.LBB17:
.LBB14:
	.loc 1 4 5
	.loc 1 4 16 is_stmt 0 discriminator 131072
	lw	a0,12(a0)
.LVL7:
	xori	a0,a0,5
.LBE14:
.LBE17:
	.loc 1 11 18 discriminator 131073
	addw	a0,a0,a5
.LVL8:
	.loc 1 11 14 discriminator 131073
	sw	a0,0(a1)
	.loc 1 10 19 is_stmt 1 discriminator 1
.LVL9:
	.loc 1 10 19 discriminator 2
.LBE9:
	.loc 1 12 5
	.loc 1 13 1 is_stmt 0
	ret
	.cfi_endproc
.LFE2:
	.size	_Z3dotPKiPVi, .-_Z3dotPKiPVi
	.align	1
	.globl	_Z4bothii
	.type	_Z4bothii, @function
_Z4bothii:
.LFB3:
	.loc 1 15 24 is_stmt 1
	.cfi_startproc
.LVL10:
	.loc 1 16 5
.LBB18:
.LBB19:
	.loc 1 4 5
.LBE19:
.LBE18:
.LBB21:
.LBB22:
	.file 2 "../clip.hpp"
	.loc 2 1 26
	.loc 2 1 49 is_stmt 0
	li	a4,255
.LBE22:
.LBE21:
.LBB24:
.LBB20:
	.loc 1 4 16
	xori	a0,a0,5
.LVL11:
.LBE20:
.LBE24:
.LBB25:
.LBB23:
	.loc 2 1 49
	mv	a5,a1
	ble	a1,a4,.L4
	mv	a5,a4
.L4:
.LBE23:
.LBE25:
	.loc 1 17 1
	subw	a0,a0,a5
.LVL12:
	ret
	.cfi_endproc
.LFE3:
	.size	_Z4bothii, .-_Z4bothii
.Letext0:
	.ident	"GCC: (GNU) 16.2.0"
