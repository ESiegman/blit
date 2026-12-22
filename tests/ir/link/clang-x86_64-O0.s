	.att_syntax
	.file	"dot.cpp"
	.text
	.globl	_Z3dotPKiPVi                    # -- Begin function _Z3dotPKiPVi
	.prefalign	4, .Lfunc_end0, nop
	.type	_Z3dotPKiPVi,@function
_Z3dotPKiPVi:                           # @_Z3dotPKiPVi
.Lfunc_begin0:
	.file	0 "/src" "dot.cpp" md5 0x281d6668ad3d26cc8fd4648ce1487d63
	.loc	0 7 0                           # dot.cpp:7:0
	.cfi_startproc
# %bb.0:
	pushq	%rbp
	.cfi_def_cfa_offset 16
	.cfi_offset %rbp, -16
	movq	%rsp, %rbp
	.cfi_def_cfa_register %rbp
	subq	$32, %rsp
	movq	%rdi, -8(%rbp)
	movq	%rsi, -16(%rbp)
.Ltmp0:
	.loc	0 8 9 prologue_end              # dot.cpp:8:9
	movl	$0, -20(%rbp)
.Ltmp1:
	.loc	0 10 14                         # dot.cpp:10:14
	movl	$0, -24(%rbp)
.LBB0_1:                                # =>This Inner Loop Header: Depth=1
.Ltmp2:
	.loc	0 10 23 is_stmt 0               # dot.cpp:10:23
	cmpl	$4, -24(%rbp)
.Ltmp3:
	.loc	0 10 5                          # dot.cpp:10:5
	jge	.LBB0_4
# %bb.2:                                #   in Loop: Header=BB0_1 Depth=1
.Ltmp4:
	.loc	0 11 26 is_stmt 1               # dot.cpp:11:26
	movq	-8(%rbp), %rax
	movslq	-24(%rbp), %rcx
	movl	(%rax,%rcx,4), %edi
	.loc	0 11 21 is_stmt 0               # dot.cpp:11:21
	callq	_ZL4flipi
	movl	%eax, %ecx
	.loc	0 11 18                         # dot.cpp:11:18
	addl	-20(%rbp), %ecx
	movl	%ecx, -20(%rbp)
	.loc	0 11 10                         # dot.cpp:11:10
	movq	-16(%rbp), %rax
	.loc	0 11 14                         # dot.cpp:11:14
	movl	%ecx, (%rax)
# %bb.3:                                #   in Loop: Header=BB0_1 Depth=1
	.loc	0 10 28 is_stmt 1               # dot.cpp:10:28
	movl	-24(%rbp), %eax
	addl	$1, %eax
	movl	%eax, -24(%rbp)
	.loc	0 10 5 is_stmt 0                # dot.cpp:10:5
	jmp	.LBB0_1
.Ltmp5:
.LBB0_4:
	.loc	0 12 12 is_stmt 1               # dot.cpp:12:12
	movl	-20(%rbp), %eax
	.loc	0 12 5 epilogue_begin is_stmt 0 # dot.cpp:12:5
	addq	$32, %rsp
	popq	%rbp
	.cfi_def_cfa %rsp, 8
	retq
.Ltmp6:
.Lfunc_end0:
	.size	_Z3dotPKiPVi, .Lfunc_end0-_Z3dotPKiPVi
	.cfi_endproc
                                        # -- End function
	.prefalign	4, .Lfunc_end1, nop     # -- Begin function _ZL4flipi
	.type	_ZL4flipi,@function
_ZL4flipi:                              # @_ZL4flipi
.Lfunc_begin1:
	.loc	0 3 0 is_stmt 1                 # dot.cpp:3:0
	.cfi_startproc
# %bb.0:
	pushq	%rbp
	.cfi_def_cfa_offset 16
	.cfi_offset %rbp, -16
	movq	%rsp, %rbp
	.cfi_def_cfa_register %rbp
	movl	%edi, -4(%rbp)
.Ltmp7:
	.loc	0 4 12 prologue_end             # dot.cpp:4:12
	movl	-4(%rbp), %eax
	.loc	0 4 14 is_stmt 0                # dot.cpp:4:14
	xorl	$5, %eax
	.loc	0 4 5 epilogue_begin            # dot.cpp:4:5
	popq	%rbp
	.cfi_def_cfa %rsp, 8
	retq
.Ltmp8:
.Lfunc_end1:
	.size	_ZL4flipi, .Lfunc_end1-_ZL4flipi
	.cfi_endproc
                                        # -- End function
	.globl	_Z4bothii                       # -- Begin function _Z4bothii
	.prefalign	4, .Lfunc_end2, nop
	.type	_Z4bothii,@function
_Z4bothii:                              # @_Z4bothii
.Lfunc_begin2:
	.loc	0 15 0 is_stmt 1                # dot.cpp:15:0
	.cfi_startproc
# %bb.0:
	pushq	%rbp
	.cfi_def_cfa_offset 16
	.cfi_offset %rbp, -16
	movq	%rsp, %rbp
	.cfi_def_cfa_register %rbp
	subq	$16, %rsp
	movl	%edi, -4(%rbp)
	movl	%esi, -8(%rbp)
.Ltmp9:
	.loc	0 16 17 prologue_end            # dot.cpp:16:17
	movl	-4(%rbp), %edi
	.loc	0 16 12 is_stmt 0               # dot.cpp:16:12
	callq	_ZL4flipi
	movl	%eax, -12(%rbp)                 # 4-byte Spill
	.loc	0 16 27                         # dot.cpp:16:27
	movl	-8(%rbp), %edi
	.loc	0 16 22                         # dot.cpp:16:22
	callq	_Z4clipi
	movl	%eax, %ecx
	movl	-12(%rbp), %eax                 # 4-byte Reload
	.loc	0 16 20                         # dot.cpp:16:20
	subl	%ecx, %eax
	.loc	0 16 5 epilogue_begin           # dot.cpp:16:5
	addq	$16, %rsp
	popq	%rbp
	.cfi_def_cfa %rsp, 8
	retq
.Ltmp10:
.Lfunc_end2:
	.size	_Z4bothii, .Lfunc_end2-_Z4bothii
	.cfi_endproc
                                        # -- End function
	.section	.text._Z4clipi,"axG",@progbits,_Z4clipi,comdat
	.weak	_Z4clipi                        # -- Begin function _Z4clipi
	.prefalign	4, .Lfunc_end3, nop
	.type	_Z4clipi,@function
_Z4clipi:                               # @_Z4clipi
.Lfunc_begin3:
	.file	1 ".." "clip.hpp" md5 0x79d3938eb5077923ed88fc31321018a9
	.loc	1 1 0 is_stmt 1                 # ../clip.hpp:1:0
	.cfi_startproc
# %bb.0:
	pushq	%rbp
	.cfi_def_cfa_offset 16
	.cfi_offset %rbp, -16
	movq	%rsp, %rbp
	.cfi_def_cfa_register %rbp
	movl	%edi, -4(%rbp)
.Ltmp11:
	.loc	1 1 35 prologue_end             # ../clip.hpp:1:35
	cmpl	$255, -4(%rbp)
	.loc	1 1 33 is_stmt 0                # ../clip.hpp:1:33
	jle	.LBB3_2
# %bb.1:
	movl	$255, %eax
	movl	%eax, -8(%rbp)                  # 4-byte Spill
	jmp	.LBB3_3
.LBB3_2:
	.loc	1 1 49                          # ../clip.hpp:1:49
	movl	-4(%rbp), %eax
	movl	%eax, -8(%rbp)                  # 4-byte Spill
.LBB3_3:
	.loc	1 0 49                          # ../clip.hpp:0:49
	movl	-8(%rbp), %eax                  # 4-byte Reload
	.loc	1 1 26 epilogue_begin           # ../clip.hpp:1:26
	popq	%rbp
	.cfi_def_cfa %rsp, 8
	retq
.Ltmp12:
.Lfunc_end3:
	.size	_Z4clipi, .Lfunc_end3-_Z4clipi
	.cfi_endproc
                                        # -- End function
	.ident	"Homebrew clang version 23.1.8"
