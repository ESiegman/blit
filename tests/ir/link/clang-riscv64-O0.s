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
	.loc	0 7 0                           # dot.cpp:7:0
	.cfi_startproc
# %bb.0:
	addi	sp, sp, -48
	.cfi_def_cfa_offset 48
	sd	ra, 40(sp)                      # 8-byte Folded Spill
	sd	s0, 32(sp)                      # 8-byte Folded Spill
	.cfi_offset ra, -8
	.cfi_offset s0, -16
	addi	s0, sp, 48
	.cfi_def_cfa s0, 0
	sd	a0, 24(sp)
	sd	a1, 16(sp)
.Ltmp0:
	.loc	0 8 9 prologue_end              # dot.cpp:8:9
	li	a0, 0
	sw	a0, 12(sp)
.Ltmp1:
	.loc	0 10 14                         # dot.cpp:10:14
	sw	a0, 8(sp)
	.loc	0 10 10 is_stmt 0               # dot.cpp:10:10
	j	.LBB0_1
.LBB0_1:                                # =>This Inner Loop Header: Depth=1
.Ltmp2:
	.loc	0 10 21                         # dot.cpp:10:21
	lw	a1, 8(sp)
	.loc	0 10 23                         # dot.cpp:10:23
	li	a0, 3
.Ltmp3:
	.loc	0 10 5                          # dot.cpp:10:5
	blt	a0, a1, .LBB0_4
	j	.LBB0_2
.LBB0_2:                                #   in Loop: Header=BB0_1 Depth=1
.Ltmp4:
	.loc	0 11 26 is_stmt 1               # dot.cpp:11:26
	ld	a0, 24(sp)
	.loc	0 11 28 is_stmt 0               # dot.cpp:11:28
	lw	a1, 8(sp)
	.loc	0 11 26                         # dot.cpp:11:26
	slli	a1, a1, 2
	add	a0, a0, a1
	lw	a0, 0(a0)
	.loc	0 11 21                         # dot.cpp:11:21
	call	_ZL4flipi
	mv	a1, a0
	.loc	0 11 18                         # dot.cpp:11:18
	lw	a0, 12(sp)
	addw	a0, a0, a1
	sw	a0, 12(sp)
	.loc	0 11 10                         # dot.cpp:11:10
	ld	a1, 16(sp)
	.loc	0 11 14                         # dot.cpp:11:14
	sw	a0, 0(a1)
	.loc	0 11 9                          # dot.cpp:11:9
	j	.LBB0_3
.LBB0_3:                                #   in Loop: Header=BB0_1 Depth=1
	.loc	0 10 28 is_stmt 1               # dot.cpp:10:28
	lw	a0, 8(sp)
	addiw	a0, a0, 1
	sw	a0, 8(sp)
	.loc	0 10 5 is_stmt 0                # dot.cpp:10:5
	j	.LBB0_1
.Ltmp5:
.LBB0_4:
	.loc	0 12 12 is_stmt 1               # dot.cpp:12:12
	lw	a0, 12(sp)
	.cfi_def_cfa sp, 48
	.loc	0 12 5 epilogue_begin is_stmt 0 # dot.cpp:12:5
	ld	ra, 40(sp)                      # 8-byte Folded Reload
	ld	s0, 32(sp)                      # 8-byte Folded Reload
	.cfi_restore ra
	.cfi_restore s0
	addi	sp, sp, 48
	.cfi_def_cfa_offset 0
	ret
.Ltmp6:
.Lfunc_end0:
	.size	_Z3dotPKiPVi, .Lfunc_end0-_Z3dotPKiPVi
	.cfi_endproc
                                        # -- End function
	.p2align	1                               # -- Begin function _ZL4flipi
	.type	_ZL4flipi,@function
_ZL4flipi:                              # @_ZL4flipi
.Lfunc_begin1:
	.loc	0 3 0 is_stmt 1                 # dot.cpp:3:0
	.cfi_startproc
# %bb.0:
	addi	sp, sp, -32
	.cfi_def_cfa_offset 32
	sd	ra, 24(sp)                      # 8-byte Folded Spill
	sd	s0, 16(sp)                      # 8-byte Folded Spill
	.cfi_offset ra, -8
	.cfi_offset s0, -16
	addi	s0, sp, 32
	.cfi_def_cfa s0, 0
	sw	a0, 12(sp)
.Ltmp7:
	.loc	0 4 12 prologue_end             # dot.cpp:4:12
	lw	a0, 12(sp)
	.loc	0 4 5 is_stmt 0                 # dot.cpp:4:5
	xori	a0, a0, 5
	.cfi_def_cfa sp, 32
	.loc	0 4 5 epilogue_begin            # dot.cpp:4:5
	ld	ra, 24(sp)                      # 8-byte Folded Reload
	ld	s0, 16(sp)                      # 8-byte Folded Reload
	.cfi_restore ra
	.cfi_restore s0
	addi	sp, sp, 32
	.cfi_def_cfa_offset 0
	ret
.Ltmp8:
.Lfunc_end1:
	.size	_ZL4flipi, .Lfunc_end1-_ZL4flipi
	.cfi_endproc
                                        # -- End function
	.globl	_Z4bothii                       # -- Begin function _Z4bothii
	.p2align	1
	.type	_Z4bothii,@function
_Z4bothii:                              # @_Z4bothii
.Lfunc_begin2:
	.loc	0 15 0 is_stmt 1                # dot.cpp:15:0
	.cfi_startproc
# %bb.0:
	addi	sp, sp, -32
	.cfi_def_cfa_offset 32
	sd	ra, 24(sp)                      # 8-byte Folded Spill
	sd	s0, 16(sp)                      # 8-byte Folded Spill
	.cfi_offset ra, -8
	.cfi_offset s0, -16
	addi	s0, sp, 32
	.cfi_def_cfa s0, 0
	sw	a0, 12(sp)
	sw	a1, 8(sp)
.Ltmp9:
	.loc	0 16 17 prologue_end            # dot.cpp:16:17
	lw	a0, 12(sp)
	.loc	0 16 12 is_stmt 0               # dot.cpp:16:12
	call	_ZL4flipi
	sd	a0, 0(sp)                       # 8-byte Folded Spill
	.loc	0 16 27                         # dot.cpp:16:27
	lw	a0, 8(sp)
	.loc	0 16 22                         # dot.cpp:16:22
	call	_Z4clipi
	mv	a1, a0
	ld	a0, 0(sp)                       # 8-byte Folded Reload
	.loc	0 16 20                         # dot.cpp:16:20
	subw	a0, a0, a1
	.cfi_def_cfa sp, 32
	.loc	0 16 5 epilogue_begin           # dot.cpp:16:5
	ld	ra, 24(sp)                      # 8-byte Folded Reload
	ld	s0, 16(sp)                      # 8-byte Folded Reload
	.cfi_restore ra
	.cfi_restore s0
	addi	sp, sp, 32
	.cfi_def_cfa_offset 0
	ret
.Ltmp10:
.Lfunc_end2:
	.size	_Z4bothii, .Lfunc_end2-_Z4bothii
	.cfi_endproc
                                        # -- End function
	.section	.text._Z4clipi,"axG",@progbits,_Z4clipi,comdat
	.weak	_Z4clipi                        # -- Begin function _Z4clipi
	.p2align	1
	.type	_Z4clipi,@function
_Z4clipi:                               # @_Z4clipi
.Lfunc_begin3:
	.file	1 ".." "clip.hpp" md5 0x79d3938eb5077923ed88fc31321018a9
	.loc	1 1 0 is_stmt 1                 # ../clip.hpp:1:0
	.cfi_startproc
# %bb.0:
	addi	sp, sp, -32
	.cfi_def_cfa_offset 32
	sd	ra, 24(sp)                      # 8-byte Folded Spill
	sd	s0, 16(sp)                      # 8-byte Folded Spill
	.cfi_offset ra, -8
	.cfi_offset s0, -16
	addi	s0, sp, 32
	.cfi_def_cfa s0, 0
	sw	a0, 12(sp)
.Ltmp11:
	.loc	1 1 33 prologue_end             # ../clip.hpp:1:33
	lw	a0, 12(sp)
	.loc	1 1 35 is_stmt 0                # ../clip.hpp:1:35
	li	a1, 256
	.loc	1 1 33                          # ../clip.hpp:1:33
	blt	a0, a1, .LBB3_2
	j	.LBB3_1
.LBB3_1:
	.loc	1 0 33                          # ../clip.hpp:0:33
	li	a0, 255
	sd	a0, 0(sp)                       # 8-byte Folded Spill
	.loc	1 1 33                          # ../clip.hpp:1:33
	j	.LBB3_3
.LBB3_2:
	.loc	1 1 49                          # ../clip.hpp:1:49
	lw	a0, 12(sp)
	sd	a0, 0(sp)                       # 8-byte Folded Spill
	.loc	1 1 33                          # ../clip.hpp:1:33
	j	.LBB3_3
.LBB3_3:
	.loc	1 0 33                          # ../clip.hpp:0:33
	ld	a0, 0(sp)                       # 8-byte Folded Reload
	.loc	1 1 26                          # ../clip.hpp:1:26
	sext.w	a0, a0
	.cfi_def_cfa sp, 32
	.loc	1 1 26 epilogue_begin           # ../clip.hpp:1:26
	ld	ra, 24(sp)                      # 8-byte Folded Reload
	ld	s0, 16(sp)                      # 8-byte Folded Reload
	.cfi_restore ra
	.cfi_restore s0
	addi	sp, sp, 32
	.cfi_def_cfa_offset 0
	ret
.Ltmp12:
.Lfunc_end3:
	.size	_Z4clipi, .Lfunc_end3-_Z4clipi
	.cfi_endproc
                                        # -- End function
	.ident	"Homebrew clang version 23.1.8"
