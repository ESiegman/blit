	.att_syntax
	.file	"dot.cpp"
	.text
	.globl	_Z3dotPKiPVi                    # -- Begin function _Z3dotPKiPVi
	.prefalign	4, .Lfunc_end0, nop
	.type	_Z3dotPKiPVi,@function
_Z3dotPKiPVi:                           # @_Z3dotPKiPVi
.Lfunc_begin0:
	.file	0 "/src" "dot.cpp" md5 0x281d6668ad3d26cc8fd4648ce1487d63
	.cfi_sections .debug_frame
	.cfi_startproc
# %bb.0:
	#DEBUG_VALUE: dot:a <- $rdi
	#DEBUG_VALUE: dot:out <- $rsi
	#DEBUG_VALUE: i <- 0
	#DEBUG_VALUE: dot:s <- 0
	.loc	0 11 26 prologue_end            # dot.cpp:11:26
	movl	(%rdi), %eax
.Ltmp0:
	#DEBUG_VALUE: flip:x <- $eax
	.loc	0 4 14                          # dot.cpp:4:14 @[ dot.cpp:11:21 ]
	xorl	$5, %eax
.Ltmp1:
	#DEBUG_VALUE: dot:s <- $eax
	.loc	0 11 14                         # dot.cpp:11:14
	movl	%eax, (%rsi)
.Ltmp2:
	#DEBUG_VALUE: i <- 1
	.loc	0 11 26 is_stmt 0               # dot.cpp:11:26
	movl	4(%rdi), %ecx
.Ltmp3:
	#DEBUG_VALUE: flip:x <- $ecx
	.loc	0 4 14 is_stmt 1                # dot.cpp:4:14 @[ dot.cpp:11:21 ]
	xorl	$5, %ecx
.Ltmp4:
	.loc	0 11 18                         # dot.cpp:11:18
	addl	%eax, %ecx
.Ltmp5:
	#DEBUG_VALUE: dot:s <- $ecx
	.loc	0 11 14 is_stmt 0               # dot.cpp:11:14
	movl	%ecx, (%rsi)
.Ltmp6:
	#DEBUG_VALUE: i <- 2
	.loc	0 11 26                         # dot.cpp:11:26
	movl	8(%rdi), %edx
.Ltmp7:
	#DEBUG_VALUE: flip:x <- $edx
	.loc	0 4 14 is_stmt 1                # dot.cpp:4:14 @[ dot.cpp:11:21 ]
	xorl	$5, %edx
.Ltmp8:
	.loc	0 11 18                         # dot.cpp:11:18
	addl	%ecx, %edx
.Ltmp9:
	#DEBUG_VALUE: dot:s <- $edx
	.loc	0 11 14 is_stmt 0               # dot.cpp:11:14
	movl	%edx, (%rsi)
.Ltmp10:
	#DEBUG_VALUE: i <- 3
	.loc	0 11 26                         # dot.cpp:11:26
	movl	12(%rdi), %eax
.Ltmp11:
	#DEBUG_VALUE: flip:x <- $eax
	.loc	0 4 14 is_stmt 1                # dot.cpp:4:14 @[ dot.cpp:11:21 ]
	xorl	$5, %eax
.Ltmp12:
	.loc	0 11 18                         # dot.cpp:11:18
	addl	%edx, %eax
.Ltmp13:
	#DEBUG_VALUE: dot:s <- $eax
	.loc	0 11 14 is_stmt 0               # dot.cpp:11:14
	movl	%eax, (%rsi)
.Ltmp14:
	#DEBUG_VALUE: i <- 4
	.loc	0 12 5 is_stmt 1                # dot.cpp:12:5
	retq
.Ltmp15:
.Lfunc_end0:
	.size	_Z3dotPKiPVi, .Lfunc_end0-_Z3dotPKiPVi
	.cfi_endproc
                                        # -- End function
	.globl	_Z4bothii                       # -- Begin function _Z4bothii
	.prefalign	4, .Lfunc_end1, nop
	.type	_Z4bothii,@function
_Z4bothii:                              # @_Z4bothii
.Lfunc_begin1:
	.loc	0 15 0                          # dot.cpp:15:0
	.cfi_startproc
# %bb.0:
	#DEBUG_VALUE: both:a <- $edi
	#DEBUG_VALUE: both:b <- $esi
	#DEBUG_VALUE: flip:x <- $edi
	movl	%edi, %eax
.Ltmp16:
	.loc	0 4 14 prologue_end             # dot.cpp:4:14 @[ dot.cpp:16:12 ]
	xorl	$5, %eax
.Ltmp17:
	#DEBUG_VALUE: clip:v <- $esi
	.file	1 ".." "clip.hpp" md5 0x79d3938eb5077923ed88fc31321018a9
	.loc	1 1 33                          # ../clip.hpp:1:33 @[ dot.cpp:16:22 ]
	cmpl	$255, %esi
	movl	$255, %ecx
	cmovll	%esi, %ecx
.Ltmp18:
	.loc	0 16 20                         # dot.cpp:16:20
	subl	%ecx, %eax
	.loc	0 16 5 is_stmt 0                # dot.cpp:16:5
	retq
.Ltmp19:
.Lfunc_end1:
	.size	_Z4bothii, .Lfunc_end1-_Z4bothii
	.cfi_endproc
                                        # -- End function
	.ident	"Homebrew clang version 23.1.8"
