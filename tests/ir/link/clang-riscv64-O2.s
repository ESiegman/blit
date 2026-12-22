	.attribute	4, 16
	.attribute	5, "rv64i2p1_m2p0_a2p1_c2p0_zmmul1p0_zaamo1p0_zalrsc1p0_zca1p0"
	.file	"dot.cpp"
	.text
	.globl	_Z3dotPKiPVi                    # -- Begin function _Z3dotPKiPVi
	.p2align	1
	.type	_Z3dotPKiPVi,@function
_Z3dotPKiPVi:                           # @_Z3dotPKiPVi
.Lfunc_begin0:
	.file	0 "/src" "dot.cpp" md5 0x281d6668ad3d26cc8fd4648ce1487d63
	.cfi_sections .debug_frame
	.cfi_startproc
# %bb.0:
	#DEBUG_VALUE: dot:a <- $x10
	#DEBUG_VALUE: dot:out <- $x11
	#DEBUG_VALUE: i <- 0
	#DEBUG_VALUE: dot:s <- 0
	.loc	0 11 26 prologue_end            # dot.cpp:11:26
	lw	a2, 0(a0)
.Ltmp0:
	#DEBUG_VALUE: flip:x <- $x12
	.loc	0 4 14                          # dot.cpp:4:14 @[ dot.cpp:11:21 ]
	xori	a2, a2, 5
.Ltmp1:
	#DEBUG_VALUE: dot:s <- $x12
	.loc	0 11 14                         # dot.cpp:11:14
	sw	a2, 0(a1)
.Ltmp2:
	#DEBUG_VALUE: i <- 1
	.loc	0 11 26 is_stmt 0               # dot.cpp:11:26
	lw	a3, 4(a0)
.Ltmp3:
	#DEBUG_VALUE: flip:x <- $x13
	.loc	0 4 14 is_stmt 1                # dot.cpp:4:14 @[ dot.cpp:11:21 ]
	xori	a3, a3, 5
.Ltmp4:
	.loc	0 11 18                         # dot.cpp:11:18
	add	a2, a2, a3
.Ltmp5:
	#DEBUG_VALUE: dot:s <- $x12
	.loc	0 11 14 is_stmt 0               # dot.cpp:11:14
	sw	a2, 0(a1)
.Ltmp6:
	#DEBUG_VALUE: i <- 2
	.loc	0 11 26                         # dot.cpp:11:26
	lw	a3, 8(a0)
.Ltmp7:
	#DEBUG_VALUE: flip:x <- $x13
	.loc	0 4 14 is_stmt 1                # dot.cpp:4:14 @[ dot.cpp:11:21 ]
	xori	a3, a3, 5
.Ltmp8:
	.loc	0 11 18                         # dot.cpp:11:18
	add	a2, a2, a3
.Ltmp9:
	#DEBUG_VALUE: dot:s <- $x12
	.loc	0 11 14 is_stmt 0               # dot.cpp:11:14
	sw	a2, 0(a1)
.Ltmp10:
	#DEBUG_VALUE: i <- 3
	.loc	0 11 26                         # dot.cpp:11:26
	lw	a0, 12(a0)
.Ltmp11:
	#DEBUG_VALUE: dot:a <- [DW_OP_LLVM_entry_value 1] $x10
	#DEBUG_VALUE: flip:x <- $x10
	.loc	0 4 14 is_stmt 1                # dot.cpp:4:14 @[ dot.cpp:11:21 ]
	xori	a0, a0, 5
.Ltmp12:
	.loc	0 11 18                         # dot.cpp:11:18
	addw	a0, a0, a2
.Ltmp13:
	#DEBUG_VALUE: dot:s <- $x10
	.loc	0 11 14 is_stmt 0               # dot.cpp:11:14
	sw	a0, 0(a1)
.Ltmp14:
	#DEBUG_VALUE: i <- 4
	.loc	0 12 5 is_stmt 1                # dot.cpp:12:5
	ret
.Ltmp15:
.Lfunc_end0:
	.size	_Z3dotPKiPVi, .Lfunc_end0-_Z3dotPKiPVi
	.cfi_endproc
                                        # -- End function
	.globl	_Z4bothii                       # -- Begin function _Z4bothii
	.p2align	1
	.type	_Z4bothii,@function
_Z4bothii:                              # @_Z4bothii
.Lfunc_begin1:
	.cfi_startproc
# %bb.0:
	#DEBUG_VALUE: both:a <- $x10
	#DEBUG_VALUE: both:b <- $x11
	#DEBUG_VALUE: flip:x <- $x10
	.file	1 ".." "clip.hpp" md5 0x79d3938eb5077923ed88fc31321018a9
	.loc	1 1 33 prologue_end             # ../clip.hpp:1:33 @[ dot.cpp:16:22 ]
	li	a2, 255
.Ltmp16:
	#DEBUG_VALUE: clip:v <- $x11
	.loc	0 4 14                          # dot.cpp:4:14 @[ dot.cpp:16:12 ]
	xori	a0, a0, 5
.Ltmp17:
	#DEBUG_VALUE: both:a <- [DW_OP_LLVM_entry_value 1] $x10
	.loc	1 1 33                          # ../clip.hpp:1:33 @[ dot.cpp:16:22 ]
	blt	a1, a2, .LBB1_2
.Ltmp18:
# %bb.1:
	#DEBUG_VALUE: both:a <- [DW_OP_LLVM_entry_value 1] $x10
	#DEBUG_VALUE: clip:v <- $x11
	#DEBUG_VALUE: both:b <- $x11
	.loc	1 0 33 is_stmt 0                # ../clip.hpp:0:33
	li	a1, 255
.Ltmp19:
	#DEBUG_VALUE: both:b <- [DW_OP_LLVM_entry_value 1] $x11
.LBB1_2:
	#DEBUG_VALUE: both:a <- [DW_OP_LLVM_entry_value 1] $x10
	.loc	0 16 20 is_stmt 1               # dot.cpp:16:20
	subw	a0, a0, a1
	.loc	0 16 5 is_stmt 0                # dot.cpp:16:5
	ret
.Ltmp20:
.Lfunc_end1:
	.size	_Z4bothii, .Lfunc_end1-_Z4bothii
	.cfi_endproc
                                        # -- End function
	.ident	"Homebrew clang version 23.1.8"
