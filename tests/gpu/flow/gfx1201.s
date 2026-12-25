	.file	0 "/w" "checks.hip" md5 0xb7b267d7b745f7a30ff32a77e7306631
	.amdgcn_target "amdgcn-amd-amdhsa--gfx1201"
	.amdhsa_code_object_version 6
	.text
	.protected	_Z6halvesPf ; -- Begin function _Z6halvesPf
	.globl	_Z6halvesPf
	.type	_Z6halvesPf,@function
_Z6halvesPf: ; @_Z6halvesPf
	.file	1 "." "threads.hpp" md5 0x55453f068ae9503a8b0e39d532a4822e
	.loc	1 10 108 prologue_end ; ./threads.hpp:10:108 @[ checks.hip:10:19 ]
	s_load_b64 s[0:1], s[0:1], 0x0
	.loc	0 11 15 ; checks.hip:11:15
	v_lshlrev_b32_e32 v3, 2, v0
	s_wait_kmcnt 0x0
	global_load_b32 v4, v3, s[0:1]
	v_add_co_u32 v1, s0, s0, v3
	s_wait_alu depctr_va_sdst(0)
	v_add_co_ci_u32_e64 v2, null, s1, 0, s0
	.loc	0 12 11 ; checks.hip:12:11
	s_mov_b32 s0, exec_lo
	.loc	0 11 13 ; checks.hip:11:13
	s_wait_loadcnt 0x0
	ds_store_b32 v3, v4
	.loc	0 12 11 ; checks.hip:12:11
	v_cmpx_gt_u32_e32 16, v0
	s_cbranch_execz .LBB0_2
	.loc	1 15 5 ; ./threads.hpp:15:5 @[ checks.hip:13:9 ]
	global_wb scope:SCOPE_SYS
	.loc	1 16 5 ; ./threads.hpp:16:5 @[ checks.hip:13:9 ]
	s_wait_storecnt_dscnt 0x0
	s_barrier_signal -1
	s_barrier_wait -1
.LBB0_2:
	.loc	1 0 5 is_stmt 0 ; ./threads.hpp:0:5
	s_wait_alu depctr_sa_sdst(0)
	s_or_b32 exec_lo, exec_lo, s0
	.loc	0 14 22 is_stmt 1 ; checks.hip:14:22
	v_add_nc_u32_e32 v0, 16, v0
	.loc	0 0 22 is_stmt 0 ; checks.hip:0:22
	s_delay_alu instid0(VALU_DEP_1) | instskip(NEXT) | instid1(VALU_DEP_1)
	.loc	0 14 28 ; checks.hip:14:28
	v_and_b32_e32 v0, 63, v0
	.loc	0 14 14 ; checks.hip:14:14
	v_lshlrev_b32_e32 v0, 2, v0
	ds_load_b32 v0, v0
	.loc	0 14 12 ; checks.hip:14:12
	s_wait_dscnt 0x0
	global_store_b32 v[1:2], v0, off
	.loc	0 15 1 is_stmt 1 ; checks.hip:15:1
	s_endpgm
	.section	.rodata,"a",@progbits
	.amdhsa_kernel _Z6halvesPf
		.amdhsa_group_segment_fixed_size 256
		.amdhsa_private_segment_fixed_size 0
		.amdhsa_kernarg_size 8
		.amdhsa_user_sgpr_count 2
		.amdhsa_user_sgpr_dispatch_ptr 0
		.amdhsa_user_sgpr_queue_ptr 0
		.amdhsa_user_sgpr_kernarg_segment_ptr 1
		.amdhsa_user_sgpr_dispatch_id 0
		.amdhsa_user_sgpr_private_segment_size 0
		.amdhsa_wavefront_size32 1
		.amdhsa_uses_dynamic_stack 0
		.amdhsa_enable_private_segment 0
		.amdhsa_system_sgpr_workgroup_id_x 1
		.amdhsa_system_sgpr_workgroup_id_y 0
		.amdhsa_system_sgpr_workgroup_id_z 0
		.amdhsa_system_sgpr_workgroup_info 0
		.amdhsa_system_vgpr_workitem_id 0
		.amdhsa_next_free_vgpr 5
		.amdhsa_next_free_sgpr 2
		.amdhsa_reserve_vcc 0
		.amdhsa_float_round_mode_32 0
		.amdhsa_float_round_mode_16_64 0
		.amdhsa_float_denorm_mode_32 3
		.amdhsa_float_denorm_mode_16_64 3
		.amdhsa_fp16_overflow 0
		.amdhsa_workgroup_processor_mode 1
		.amdhsa_memory_ordered 1
		.amdhsa_forward_progress 1
		.amdhsa_inst_pref_size 2
		.amdhsa_round_robin_scheduling 0
		.amdhsa_exception_fp_ieee_invalid_op 0
		.amdhsa_exception_fp_denorm_src 0
		.amdhsa_exception_fp_ieee_div_zero 0
		.amdhsa_exception_fp_ieee_overflow 0
		.amdhsa_exception_fp_ieee_underflow 0
		.amdhsa_exception_fp_ieee_inexact 0
		.amdhsa_exception_int_div_zero 0
	.end_amdhsa_kernel
	.text
	.size	_Z6halvesPf, .Lfunc_end0-_Z6halvesPf
 ; -- End function
	.set _Z6halvesPf.num_vgpr, 5
	.set _Z6halvesPf.num_agpr, 0
	.set _Z6halvesPf.numbered_sgpr, 2
	.set _Z6halvesPf.num_named_barrier, 0
	.set _Z6halvesPf.private_seg_size, 0
	.set _Z6halvesPf.uses_vcc, 0
	.set _Z6halvesPf.uses_flat_scratch, 0
	.set _Z6halvesPf.has_dyn_sized_stack, 0
	.set _Z6halvesPf.has_recursion, 0
	.set _Z6halvesPf.has_indirect_call, 0
	.section	.AMDGPU.csdata,"",@progbits
; Kernel info:
; codeLenInByte = 148
; TotalNumSgprs: 2
; NumVgprs: 5
; ScratchSize: 0
; MemoryBound: 0
; FloatMode: 240
; IeeeMode: 1
; LDSByteSize: 256 bytes/workgroup (compile time only)
; SGPRBlocks: 0
; VGPRBlocks: 0
; NumSGPRsForWavesPerEU: 2
; NumVGPRsForWavesPerEU: 5
; Occupancy: 16
; WaveLimiterHint : 0
; COMPUTE_PGM_RSRC2:SCRATCH_EN: 0
; COMPUTE_PGM_RSRC2:USER_SGPR: 2
; COMPUTE_PGM_RSRC2:TRAP_HANDLER: 0
; COMPUTE_PGM_RSRC2:TGID_X_EN: 1
; COMPUTE_PGM_RSRC2:TGID_Y_EN: 0
; COMPUTE_PGM_RSRC2:TGID_Z_EN: 0
; COMPUTE_PGM_RSRC2:TIDIG_COMP_CNT: 0
	.text
	.protected	_Z6roundsPKiPf ; -- Begin function _Z6roundsPKiPf
	.globl	_Z6roundsPKiPf
	.type	_Z6roundsPKiPf,@function
_Z6roundsPKiPf: ; @_Z6roundsPKiPf
	.loc	1 10 108 prologue_end ; ./threads.hpp:10:108 @[ checks.hip:20:19 ]
	s_load_b128 s[0:3], s[0:1], 0x0
	.loc	1 0 108 is_stmt 0 ; ./threads.hpp:0:108
	v_lshlrev_b32_e32 v6, 2, v0
 ; implicit-def: $vgpr5
	.loc	0 21 25 is_stmt 1 ; checks.hip:21:25
	s_wait_kmcnt 0x0
	global_load_b32 v1, v6, s[0:1]
	.loc	0 21 23 is_stmt 0 ; checks.hip:21:23
	s_wait_loadcnt 0x0
	v_cmp_gt_i32_e32 vcc_lo, 1, v1
	v_add_co_u32 v1, s2, s2, v6
	s_wait_alu depctr_va_sdst(0)
	v_add_co_ci_u32_e64 v2, null, s3, 0, s2
	.loc	0 21 5 ; checks.hip:21:5
	s_and_saveexec_b32 s2, vcc_lo
	s_wait_alu depctr_sa_sdst(0)
	s_xor_b32 s2, exec_lo, s2
	s_cbranch_execz .LBB1_2
	.loc	0 26 25 is_stmt 1 ; checks.hip:26:25
	global_load_b32 v5, v[1:2], off
 ; implicit-def: $vgpr6
 ; implicit-def: $vgpr0
.LBB1_2:
	.loc	0 0 25 is_stmt 0 ; checks.hip:0:25
	s_wait_alu depctr_sa_sdst(0)
	s_and_not1_saveexec_b32 s2, s2
	s_cbranch_execz .LBB1_6
	.loc	0 22 19 is_stmt 1 ; checks.hip:22:19
	s_wait_loadcnt 0x0
	global_load_b32 v5, v[1:2], off
	v_add_nc_u32_e32 v0, 1, v0
	.loc	0 0 19 is_stmt 0 ; checks.hip:0:19
	v_add_co_u32 v3, s0, s0, v6
	s_wait_alu depctr_va_sdst(0)
	v_add_co_ci_u32_e64 v4, null, s1, 0, s0
	s_delay_alu instid0(VALU_DEP_3) | instskip(SKIP_2) | instid1(VALU_DEP_1)
	v_and_b32_e32 v0, 63, v0
	s_mov_b32 s0, 0
	s_mov_b32 s1, 0
	v_lshlrev_b32_e32 v0, 2, v0
.LBB1_4: ; =>This Inner Loop Header: Depth=1
	.loc	0 22 28 is_stmt 1 ; checks.hip:22:28
	s_wait_alu depctr_sa_sdst(0)
	s_cvt_f32_u32 s3, s1
	.loc	0 21 35 ; checks.hip:21:35
	s_add_co_i32 s1, s1, 1
	.loc	0 22 26 ; checks.hip:22:26
	s_wait_loadcnt 0x0
	s_wait_alu depctr_sa_sdst(0)
	v_add_f32_e32 v5, s3, v5
	.loc	0 22 17 is_stmt 0 ; checks.hip:22:17
	ds_store_b32 v6, v5
	.loc	1 15 5 is_stmt 1 ; ./threads.hpp:15:5 @[ checks.hip:23:9 ]
	global_wb scope:SCOPE_SYS
	.loc	1 16 5 ; ./threads.hpp:16:5 @[ checks.hip:23:9 ]
	s_wait_storecnt_dscnt 0x0
	s_barrier_signal -1
	s_barrier_wait -1
	.loc	0 21 25 ; checks.hip:21:25
	global_load_b32 v5, v[3:4], off
	.loc	0 24 16 ; checks.hip:24:16
	global_load_b32 v7, v[1:2], off
	.loc	0 24 19 is_stmt 0 ; checks.hip:24:19
	ds_load_b32 v8, v0
	.loc	0 21 23 is_stmt 1 ; checks.hip:21:23
	s_wait_loadcnt 0x1
	v_cmp_ge_i32_e32 vcc_lo, s1, v5
	.loc	0 24 16 ; checks.hip:24:16
	s_wait_loadcnt_dscnt 0x0
	v_add_f32_e32 v5, v8, v7
	.loc	0 21 5 ; checks.hip:21:5
	s_or_b32 s0, vcc_lo, s0
	.loc	0 24 16 ; checks.hip:24:16
	global_store_b32 v[1:2], v5, off
	.loc	0 21 5 ; checks.hip:21:5
	s_wait_alu depctr_sa_sdst(0)
	s_and_not1_b32 exec_lo, exec_lo, s0
	s_cbranch_execnz .LBB1_4
	.loc	0 0 5 is_stmt 0 ; checks.hip:0:5
	s_or_b32 exec_lo, exec_lo, s0
.LBB1_6:
	s_wait_alu depctr_sa_sdst(0)
	s_or_b32 exec_lo, exec_lo, s2
	.loc	1 27 39 is_stmt 1 ; ./threads.hpp:27:39 @[ checks.hip:26:19 ]
	s_wait_loadcnt 0x0
	v_mul_f32_e32 v0, v5, v5
	s_delay_alu instid0(VALU_DEP_1) | instskip(NEXT) | instid1(VALU_DEP_1)
	.loc	1 27 51 is_stmt 0 ; ./threads.hpp:27:51 @[ checks.hip:26:19 ]
	v_fmac_f32_e32 v5, 0x3e800000, v0
	.loc	1 27 39 ; ./threads.hpp:27:39 @[ checks.hip:26:19 ]
	v_mul_f32_e32 v0, v5, v5
	s_delay_alu instid0(VALU_DEP_1) | instskip(NEXT) | instid1(VALU_DEP_1)
	.loc	1 27 51 ; ./threads.hpp:27:51 @[ checks.hip:26:19 ]
	v_fmac_f32_e32 v5, 0x3e800000, v0
	.loc	1 27 39 ; ./threads.hpp:27:39 @[ checks.hip:26:19 ]
	v_mul_f32_e32 v0, v5, v5
	s_delay_alu instid0(VALU_DEP_1) | instskip(NEXT) | instid1(VALU_DEP_1)
	.loc	1 27 51 ; ./threads.hpp:27:51 @[ checks.hip:26:19 ]
	v_fmac_f32_e32 v5, 0x3e800000, v0
	.loc	1 27 39 ; ./threads.hpp:27:39 @[ checks.hip:26:19 ]
	v_mul_f32_e32 v0, v5, v5
	s_delay_alu instid0(VALU_DEP_1) | instskip(NEXT) | instid1(VALU_DEP_1)
	.loc	1 27 51 ; ./threads.hpp:27:51 @[ checks.hip:26:19 ]
	v_fmac_f32_e32 v5, 0x3e800000, v0
	.loc	1 27 39 ; ./threads.hpp:27:39 @[ checks.hip:26:19 ]
	v_mul_f32_e32 v0, v5, v5
	s_delay_alu instid0(VALU_DEP_1) | instskip(NEXT) | instid1(VALU_DEP_1)
	.loc	1 27 51 ; ./threads.hpp:27:51 @[ checks.hip:26:19 ]
	v_fmac_f32_e32 v5, 0x3e800000, v0
	.loc	1 27 39 ; ./threads.hpp:27:39 @[ checks.hip:26:19 ]
	v_mul_f32_e32 v0, v5, v5
	s_delay_alu instid0(VALU_DEP_1) | instskip(NEXT) | instid1(VALU_DEP_1)
	.loc	1 27 51 ; ./threads.hpp:27:51 @[ checks.hip:26:19 ]
	v_fmac_f32_e32 v5, 0x3e800000, v0
	.loc	1 27 39 ; ./threads.hpp:27:39 @[ checks.hip:26:19 ]
	v_mul_f32_e32 v0, v5, v5
	s_delay_alu instid0(VALU_DEP_1) | instskip(NEXT) | instid1(VALU_DEP_1)
	.loc	1 27 51 ; ./threads.hpp:27:51 @[ checks.hip:26:19 ]
	v_fmac_f32_e32 v5, 0x3e800000, v0
	.loc	1 27 39 ; ./threads.hpp:27:39 @[ checks.hip:26:19 ]
	v_mul_f32_e32 v0, v5, v5
	s_delay_alu instid0(VALU_DEP_1) | instskip(NEXT) | instid1(VALU_DEP_1)
	.loc	1 27 51 ; ./threads.hpp:27:51 @[ checks.hip:26:19 ]
	v_fmac_f32_e32 v5, 0x3e800000, v0
	.loc	1 27 39 ; ./threads.hpp:27:39 @[ checks.hip:26:19 ]
	v_mul_f32_e32 v0, v5, v5
	s_delay_alu instid0(VALU_DEP_1)
	.loc	1 27 51 ; ./threads.hpp:27:51 @[ checks.hip:26:19 ]
	v_fmac_f32_e32 v5, 0x3e800000, v0
	.loc	0 26 17 is_stmt 1 ; checks.hip:26:17
	global_store_b32 v[1:2], v5, off offset:256
	.loc	0 27 1 ; checks.hip:27:1
	s_endpgm
	.section	.rodata,"a",@progbits
	.amdhsa_kernel _Z6roundsPKiPf
		.amdhsa_group_segment_fixed_size 256
		.amdhsa_private_segment_fixed_size 0
		.amdhsa_kernarg_size 16
		.amdhsa_user_sgpr_count 2
		.amdhsa_user_sgpr_dispatch_ptr 0
		.amdhsa_user_sgpr_queue_ptr 0
		.amdhsa_user_sgpr_kernarg_segment_ptr 1
		.amdhsa_user_sgpr_dispatch_id 0
		.amdhsa_user_sgpr_private_segment_size 0
		.amdhsa_wavefront_size32 1
		.amdhsa_uses_dynamic_stack 0
		.amdhsa_enable_private_segment 0
		.amdhsa_system_sgpr_workgroup_id_x 1
		.amdhsa_system_sgpr_workgroup_id_y 0
		.amdhsa_system_sgpr_workgroup_id_z 0
		.amdhsa_system_sgpr_workgroup_info 0
		.amdhsa_system_vgpr_workitem_id 0
		.amdhsa_next_free_vgpr 9
		.amdhsa_next_free_sgpr 4
		.amdhsa_reserve_vcc 1
		.amdhsa_float_round_mode_32 0
		.amdhsa_float_round_mode_16_64 0
		.amdhsa_float_denorm_mode_32 3
		.amdhsa_float_denorm_mode_16_64 3
		.amdhsa_fp16_overflow 0
		.amdhsa_workgroup_processor_mode 1
		.amdhsa_memory_ordered 1
		.amdhsa_forward_progress 1
		.amdhsa_inst_pref_size 4
		.amdhsa_round_robin_scheduling 0
		.amdhsa_exception_fp_ieee_invalid_op 0
		.amdhsa_exception_fp_denorm_src 0
		.amdhsa_exception_fp_ieee_div_zero 0
		.amdhsa_exception_fp_ieee_overflow 0
		.amdhsa_exception_fp_ieee_underflow 0
		.amdhsa_exception_fp_ieee_inexact 0
		.amdhsa_exception_int_div_zero 0
	.end_amdhsa_kernel
	.text
	.size	_Z6roundsPKiPf, .Lfunc_end1-_Z6roundsPKiPf
 ; -- End function
	.set _Z6roundsPKiPf.num_vgpr, 9
	.set _Z6roundsPKiPf.num_agpr, 0
	.set _Z6roundsPKiPf.numbered_sgpr, 4
	.set _Z6roundsPKiPf.num_named_barrier, 0
	.set _Z6roundsPKiPf.private_seg_size, 0
	.set _Z6roundsPKiPf.uses_vcc, 1
	.set _Z6roundsPKiPf.uses_flat_scratch, 0
	.set _Z6roundsPKiPf.has_dyn_sized_stack, 0
	.set _Z6roundsPKiPf.has_recursion, 0
	.set _Z6roundsPKiPf.has_indirect_call, 0
	.section	.AMDGPU.csdata,"",@progbits
; Kernel info:
; codeLenInByte = 464
; TotalNumSgprs: 6
; NumVgprs: 9
; ScratchSize: 0
; MemoryBound: 0
; FloatMode: 240
; IeeeMode: 1
; LDSByteSize: 256 bytes/workgroup (compile time only)
; SGPRBlocks: 0
; VGPRBlocks: 1
; NumSGPRsForWavesPerEU: 6
; NumVGPRsForWavesPerEU: 9
; Occupancy: 16
; WaveLimiterHint : 0
; COMPUTE_PGM_RSRC2:SCRATCH_EN: 0
; COMPUTE_PGM_RSRC2:USER_SGPR: 2
; COMPUTE_PGM_RSRC2:TRAP_HANDLER: 0
; COMPUTE_PGM_RSRC2:TGID_X_EN: 1
; COMPUTE_PGM_RSRC2:TGID_Y_EN: 0
; COMPUTE_PGM_RSRC2:TGID_Z_EN: 0
; COMPUTE_PGM_RSRC2:TIDIG_COMP_CNT: 0
	.text
	.protected	_Z5earlyPKfPf ; -- Begin function _Z5earlyPKfPf
	.globl	_Z5earlyPKfPf
	.type	_Z5earlyPKfPf,@function
_Z5earlyPKfPf: ; @_Z5earlyPKfPf
	.loc	1 10 108 prologue_end ; ./threads.hpp:10:108 @[ checks.hip:32:19 ]
	s_load_b128 s[0:3], s[0:1], 0x0
	.loc	0 33 9 ; checks.hip:33:9
	v_lshlrev_b32_e32 v1, 2, v0
	s_wait_kmcnt 0x0
	global_load_b32 v2, v1, s[0:1]
	.loc	0 33 15 is_stmt 0 ; checks.hip:33:15
	s_mov_b32 s0, exec_lo
	s_wait_loadcnt 0x0
	v_cmpx_ngt_f32_e32 0, v2
	s_cbranch_execz .LBB2_2
	.loc	0 35 13 is_stmt 1 ; checks.hip:35:13
	ds_store_b32 v1, v2
	.loc	1 15 5 ; ./threads.hpp:15:5 @[ checks.hip:36:5 ]
	global_wb scope:SCOPE_SYS
	.loc	1 16 5 ; ./threads.hpp:16:5 @[ checks.hip:36:5 ]
	s_wait_storecnt_dscnt 0x0
	s_barrier_signal -1
	.loc	0 37 22 ; checks.hip:37:22
	v_add_nc_u32_e32 v0, 1, v0
	.loc	0 0 22 is_stmt 0 ; checks.hip:0:22
	s_delay_alu instid0(VALU_DEP_1) | instskip(NEXT) | instid1(VALU_DEP_1)
	.loc	0 37 27 ; checks.hip:37:27
	v_and_b32_e32 v0, 63, v0
	.loc	0 37 14 ; checks.hip:37:14
	v_lshlrev_b32_e32 v0, 2, v0
	.loc	1 16 5 is_stmt 1 ; ./threads.hpp:16:5 @[ checks.hip:36:5 ]
	s_barrier_wait -1
	.loc	0 37 14 ; checks.hip:37:14
	ds_load_b32 v0, v0
	.loc	0 37 12 is_stmt 0 ; checks.hip:37:12
	s_wait_dscnt 0x0
	global_store_b32 v1, v0, s[2:3]
.LBB2_2:
	.loc	0 38 1 is_stmt 1 ; checks.hip:38:1
	s_endpgm
	.section	.rodata,"a",@progbits
	.amdhsa_kernel _Z5earlyPKfPf
		.amdhsa_group_segment_fixed_size 256
		.amdhsa_private_segment_fixed_size 0
		.amdhsa_kernarg_size 16
		.amdhsa_user_sgpr_count 2
		.amdhsa_user_sgpr_dispatch_ptr 0
		.amdhsa_user_sgpr_queue_ptr 0
		.amdhsa_user_sgpr_kernarg_segment_ptr 1
		.amdhsa_user_sgpr_dispatch_id 0
		.amdhsa_user_sgpr_private_segment_size 0
		.amdhsa_wavefront_size32 1
		.amdhsa_uses_dynamic_stack 0
		.amdhsa_enable_private_segment 0
		.amdhsa_system_sgpr_workgroup_id_x 1
		.amdhsa_system_sgpr_workgroup_id_y 0
		.amdhsa_system_sgpr_workgroup_id_z 0
		.amdhsa_system_sgpr_workgroup_info 0
		.amdhsa_system_vgpr_workitem_id 0
		.amdhsa_next_free_vgpr 3
		.amdhsa_next_free_sgpr 4
		.amdhsa_reserve_vcc 0
		.amdhsa_float_round_mode_32 0
		.amdhsa_float_round_mode_16_64 0
		.amdhsa_float_denorm_mode_32 3
		.amdhsa_float_denorm_mode_16_64 3
		.amdhsa_fp16_overflow 0
		.amdhsa_workgroup_processor_mode 1
		.amdhsa_memory_ordered 1
		.amdhsa_forward_progress 1
		.amdhsa_inst_pref_size 1
		.amdhsa_round_robin_scheduling 0
		.amdhsa_exception_fp_ieee_invalid_op 0
		.amdhsa_exception_fp_denorm_src 0
		.amdhsa_exception_fp_ieee_div_zero 0
		.amdhsa_exception_fp_ieee_overflow 0
		.amdhsa_exception_fp_ieee_underflow 0
		.amdhsa_exception_fp_ieee_inexact 0
		.amdhsa_exception_int_div_zero 0
	.end_amdhsa_kernel
	.text
	.size	_Z5earlyPKfPf, .Lfunc_end2-_Z5earlyPKfPf
 ; -- End function
	.set _Z5earlyPKfPf.num_vgpr, 3
	.set _Z5earlyPKfPf.num_agpr, 0
	.set _Z5earlyPKfPf.numbered_sgpr, 4
	.set _Z5earlyPKfPf.num_named_barrier, 0
	.set _Z5earlyPKfPf.private_seg_size, 0
	.set _Z5earlyPKfPf.uses_vcc, 0
	.set _Z5earlyPKfPf.uses_flat_scratch, 0
	.set _Z5earlyPKfPf.has_dyn_sized_stack, 0
	.set _Z5earlyPKfPf.has_recursion, 0
	.set _Z5earlyPKfPf.has_indirect_call, 0
	.section	.AMDGPU.csdata,"",@progbits
; Kernel info:
; codeLenInByte = 120
; TotalNumSgprs: 4
; NumVgprs: 3
; ScratchSize: 0
; MemoryBound: 0
; FloatMode: 240
; IeeeMode: 1
; LDSByteSize: 256 bytes/workgroup (compile time only)
; SGPRBlocks: 0
; VGPRBlocks: 0
; NumSGPRsForWavesPerEU: 4
; NumVGPRsForWavesPerEU: 3
; Occupancy: 16
; WaveLimiterHint : 0
; COMPUTE_PGM_RSRC2:SCRATCH_EN: 0
; COMPUTE_PGM_RSRC2:USER_SGPR: 2
; COMPUTE_PGM_RSRC2:TRAP_HANDLER: 0
; COMPUTE_PGM_RSRC2:TGID_X_EN: 1
; COMPUTE_PGM_RSRC2:TGID_Y_EN: 0
; COMPUTE_PGM_RSRC2:TGID_Z_EN: 0
; COMPUTE_PGM_RSRC2:TIDIG_COMP_CNT: 0
	.text
	.protected	_Z5apartPf ; -- Begin function _Z5apartPf
	.globl	_Z5apartPf
	.type	_Z5apartPf,@function
_Z5apartPf: ; @_Z5apartPf
	.loc	1 10 108 prologue_end ; ./threads.hpp:10:108 @[ checks.hip:42:19 ]
	s_load_b64 s[0:1], s[0:1], 0x0
	.loc	0 0 0 is_stmt 0 ; checks.hip:0
	v_lshlrev_b32_e32 v1, 2, v0
	.loc	0 43 9 is_stmt 1 ; checks.hip:43:9
	v_and_b32_e32 v0, 1, v0
	.loc	0 0 9 is_stmt 0 ; checks.hip:0:9
	s_delay_alu instid0(VALU_DEP_1)
	.loc	0 43 9 ; checks.hip:43:9
	v_cmp_eq_u32_e32 vcc_lo, 1, v0
	.loc	0 0 0 ; checks.hip:0
	s_wait_kmcnt 0x0
	global_load_b32 v5, v1, s[0:1]
	v_add_co_u32 v0, s0, s0, v1
	s_wait_alu depctr_va_sdst(0)
	v_add_co_ci_u32_e64 v1, null, s1, 0, s0
	.loc	0 43 9 ; checks.hip:43:9
	s_and_saveexec_b32 s0, vcc_lo
	s_wait_alu depctr_sa_sdst(0)
	s_xor_b32 s0, exec_lo, s0
	s_cbranch_execz .LBB3_2
	.loc	0 44 14 is_stmt 1 ; checks.hip:44:14
	s_wait_loadcnt 0x0
	v_add_f32_e32 v2, v5, v5
 ; implicit-def: $vgpr5
	global_store_b32 v[0:1], v2, off
	.loc	1 15 5 ; ./threads.hpp:15:5 @[ checks.hip:45:9 ]
	global_wb scope:SCOPE_SYS
	s_wait_storecnt 0x0
	.loc	1 16 5 ; ./threads.hpp:16:5 @[ checks.hip:45:9 ]
	s_barrier_signal -1
	s_barrier_wait -1
.LBB3_2:
	.loc	1 0 5 is_stmt 0 ; ./threads.hpp:0:5
	s_wait_alu depctr_sa_sdst(0)
	s_or_saveexec_b32 s0, s0
	v_mov_b32_e32 v2, 0x100
	v_dual_mov_b32 v4, 1.0 :: v_dual_mov_b32 v3, 0
	v_mov_b32_e32 v6, 1.0
	s_wait_alu depctr_sa_sdst(0)
	s_xor_b32 exec_lo, exec_lo, s0
	s_cbranch_execz .LBB3_4
	.loc	0 48 14 is_stmt 1 ; checks.hip:48:14
	s_wait_loadcnt 0x0
	v_add_f32_e32 v2, 0x40e00000, v5
	global_store_b32 v[0:1], v2, off
	.loc	1 15 5 ; ./threads.hpp:15:5 @[ checks.hip:49:9 ]
	global_wb scope:SCOPE_SYS
	s_wait_storecnt 0x0
	.loc	1 16 5 ; ./threads.hpp:16:5 @[ checks.hip:49:9 ]
	s_barrier_signal -1
	v_mov_b32_e32 v2, 0x18c
	v_mov_b32_e32 v3, 0
	s_barrier_wait -1
	.loc	0 50 21 ; checks.hip:50:21
	global_load_b32 v6, v[0:1], off
.LBB3_4:
	.loc	0 0 21 is_stmt 0 ; checks.hip:0:21
	s_or_b32 exec_lo, exec_lo, s0
	v_add_co_u32 v2, vcc_lo, v0, v2
	s_delay_alu instid0(VALU_DEP_1)
	v_add_co_ci_u32_e64 v3, null, v1, v3, vcc_lo
	s_wait_loadcnt 0x0
	.loc	0 52 16 is_stmt 1 ; checks.hip:52:16
	s_clause 0x1
	global_store_b32 v[2:3], v6, off
	global_store_b32 v[0:1], v4, off offset:2000
	.loc	0 53 1 ; checks.hip:53:1
	s_endpgm
	.section	.rodata,"a",@progbits
	.amdhsa_kernel _Z5apartPf
		.amdhsa_group_segment_fixed_size 0
		.amdhsa_private_segment_fixed_size 0
		.amdhsa_kernarg_size 8
		.amdhsa_user_sgpr_count 2
		.amdhsa_user_sgpr_dispatch_ptr 0
		.amdhsa_user_sgpr_queue_ptr 0
		.amdhsa_user_sgpr_kernarg_segment_ptr 1
		.amdhsa_user_sgpr_dispatch_id 0
		.amdhsa_user_sgpr_private_segment_size 0
		.amdhsa_wavefront_size32 1
		.amdhsa_uses_dynamic_stack 0
		.amdhsa_enable_private_segment 0
		.amdhsa_system_sgpr_workgroup_id_x 1
		.amdhsa_system_sgpr_workgroup_id_y 0
		.amdhsa_system_sgpr_workgroup_id_z 0
		.amdhsa_system_sgpr_workgroup_info 0
		.amdhsa_system_vgpr_workitem_id 0
		.amdhsa_next_free_vgpr 7
		.amdhsa_next_free_sgpr 2
		.amdhsa_reserve_vcc 1
		.amdhsa_float_round_mode_32 0
		.amdhsa_float_round_mode_16_64 0
		.amdhsa_float_denorm_mode_32 3
		.amdhsa_float_denorm_mode_16_64 3
		.amdhsa_fp16_overflow 0
		.amdhsa_workgroup_processor_mode 1
		.amdhsa_memory_ordered 1
		.amdhsa_forward_progress 1
		.amdhsa_inst_pref_size 3
		.amdhsa_round_robin_scheduling 0
		.amdhsa_exception_fp_ieee_invalid_op 0
		.amdhsa_exception_fp_denorm_src 0
		.amdhsa_exception_fp_ieee_div_zero 0
		.amdhsa_exception_fp_ieee_overflow 0
		.amdhsa_exception_fp_ieee_underflow 0
		.amdhsa_exception_fp_ieee_inexact 0
		.amdhsa_exception_int_div_zero 0
	.end_amdhsa_kernel
	.text
	.size	_Z5apartPf, .Lfunc_end3-_Z5apartPf
 ; -- End function
	.set _Z5apartPf.num_vgpr, 7
	.set _Z5apartPf.num_agpr, 0
	.set _Z5apartPf.numbered_sgpr, 2
	.set _Z5apartPf.num_named_barrier, 0
	.set _Z5apartPf.private_seg_size, 0
	.set _Z5apartPf.uses_vcc, 1
	.set _Z5apartPf.uses_flat_scratch, 0
	.set _Z5apartPf.has_dyn_sized_stack, 0
	.set _Z5apartPf.has_recursion, 0
	.set _Z5apartPf.has_indirect_call, 0
	.section	.AMDGPU.csdata,"",@progbits
; Kernel info:
; codeLenInByte = 292
; TotalNumSgprs: 4
; NumVgprs: 7
; ScratchSize: 0
; MemoryBound: 0
; FloatMode: 240
; IeeeMode: 1
; LDSByteSize: 0 bytes/workgroup (compile time only)
; SGPRBlocks: 0
; VGPRBlocks: 0
; NumSGPRsForWavesPerEU: 4
; NumVGPRsForWavesPerEU: 7
; Occupancy: 16
; WaveLimiterHint : 0
; COMPUTE_PGM_RSRC2:SCRATCH_EN: 0
; COMPUTE_PGM_RSRC2:USER_SGPR: 2
; COMPUTE_PGM_RSRC2:TRAP_HANDLER: 0
; COMPUTE_PGM_RSRC2:TGID_X_EN: 1
; COMPUTE_PGM_RSRC2:TGID_Y_EN: 0
; COMPUTE_PGM_RSRC2:TGID_Z_EN: 0
; COMPUTE_PGM_RSRC2:TIDIG_COMP_CNT: 0
	.text
	.protected	_Z5casesPi ; -- Begin function _Z5casesPi
	.globl	_Z5casesPi
	.type	_Z5casesPi,@function
_Z5casesPi: ; @_Z5casesPi
	.loc	1 10 108 prologue_end ; ./threads.hpp:10:108 @[ checks.hip:57:19 ]
	s_load_b64 s[0:1], s[0:1], 0x0
	.loc	0 58 13 ; checks.hip:58:13
	v_lshlrev_b32_e32 v0, 2, v0
	s_wait_kmcnt 0x0
	global_load_b32 v2, v0, s[0:1]
	v_add_co_u32 v0, s0, s0, v0
	s_wait_alu depctr_va_sdst(0)
	v_add_co_ci_u32_e64 v1, null, s1, 0, s0
	s_mov_b32 s0, exec_lo
	.loc	0 58 18 is_stmt 0 ; checks.hip:58:18
	s_wait_loadcnt 0x0
	v_and_b32_e32 v3, 7, v2
	s_delay_alu instid0(VALU_DEP_1)
	v_cmpx_lt_i32_e32 3, v3
	s_wait_alu depctr_sa_sdst(0)
	s_xor_b32 s0, exec_lo, s0
	s_cbranch_execz .LBB4_12
	.loc	0 0 18 ; checks.hip:0:18
	s_mov_b32 s1, exec_lo
	v_cmpx_lt_i32_e32 5, v3
	s_wait_alu depctr_sa_sdst(0)
	s_xor_b32 s1, exec_lo, s1
	s_cbranch_execz .LBB4_5
	s_mov_b32 s2, exec_lo
	v_cmpx_gt_i32_e32 7, v3
	s_cbranch_execz .LBB4_4
	v_mov_b32_e32 v2, 3
	.loc	0 65 22 is_stmt 1 ; checks.hip:65:22
	global_store_b32 v[0:1], v2, off
.LBB4_4:
	.loc	0 0 22 is_stmt 0 ; checks.hip:0:22
	s_or_b32 exec_lo, exec_lo, s2
 ; implicit-def: $vgpr2
 ; implicit-def: $vgpr3
.LBB4_5:
	s_wait_alu depctr_sa_sdst(0)
	s_and_not1_saveexec_b32 s1, s1
	s_cbranch_execz .LBB4_11
	s_mov_b32 s2, exec_lo
	v_cmpx_lt_i32_e32 4, v3
	s_xor_b32 s2, exec_lo, s2
	s_cbranch_execz .LBB4_8
	.loc	0 64 33 is_stmt 1 ; checks.hip:64:33
	v_mul_lo_u32 v2, v2, v2
	.loc	0 64 26 is_stmt 0 ; checks.hip:64:26
	global_store_b32 v[0:1], v2, off offset:12
 ; implicit-def: $vgpr2
.LBB4_8:
	.loc	0 0 26 ; checks.hip:0:26
	s_and_not1_saveexec_b32 s2, s2
	s_cbranch_execz .LBB4_10
	.loc	0 63 22 is_stmt 1 ; checks.hip:63:22
	v_mul_hi_i32 v3, 0x3531dec1, v2
	s_delay_alu instid0(VALU_DEP_1) | instskip(SKIP_1) | instid1(VALU_DEP_1)
	v_lshrrev_b32_e32 v4, 31, v3
	v_ashrrev_i32_e32 v3, 4, v3
	v_add_nc_u32_e32 v3, v3, v4
	s_delay_alu instid0(VALU_DEP_1) | instskip(NEXT) | instid1(VALU_DEP_1)
	v_mul_lo_u32 v3, 0x4d, v3
	v_sub_nc_u32_e32 v2, v2, v3
	global_store_b32 v[0:1], v2, off
.LBB4_10:
	.loc	0 0 22 is_stmt 0 ; checks.hip:0:22
	s_or_b32 exec_lo, exec_lo, s2
.LBB4_11:
	s_wait_alu depctr_sa_sdst(0)
	s_or_b32 exec_lo, exec_lo, s1
 ; implicit-def: $vgpr3
 ; implicit-def: $vgpr2
.LBB4_12:
	s_wait_alu depctr_sa_sdst(0)
	s_and_not1_saveexec_b32 s0, s0
	s_cbranch_execz .LBB4_26
	s_mov_b32 s1, exec_lo
	v_cmpx_lt_i32_e32 1, v3
	s_wait_alu depctr_sa_sdst(0)
	s_xor_b32 s1, exec_lo, s1
	s_cbranch_execz .LBB4_19
	s_mov_b32 s2, exec_lo
	v_cmpx_lt_i32_e32 2, v3
	s_xor_b32 s2, exec_lo, s2
	s_cbranch_execz .LBB4_16
	.loc	1 15 5 is_stmt 1 ; ./threads.hpp:15:5 @[ checks.hip:62:17 ]
	global_wb scope:SCOPE_SYS
	s_wait_storecnt 0x0
	.loc	1 16 5 ; ./threads.hpp:16:5 @[ checks.hip:62:17 ]
	s_barrier_signal -1
 ; implicit-def: $vgpr2
	s_barrier_wait -1
.LBB4_16:
	.loc	1 0 5 is_stmt 0 ; ./threads.hpp:0:5
	s_and_not1_saveexec_b32 s2, s2
	s_cbranch_execz .LBB4_18
	.loc	0 61 26 is_stmt 1 ; checks.hip:61:26
	global_load_b32 v3, v[0:1], off offset:8
	v_sub_nc_u32_e32 v4, 0, v2
	s_delay_alu instid0(VALU_DEP_1) | instskip(NEXT) | instid1(VALU_DEP_1)
	v_max_i32_e32 v4, v4, v2
	v_cvt_f32_u32_e32 v5, v4
	v_sub_nc_u32_e32 v6, 0, v4
	s_delay_alu instid0(VALU_DEP_2) | instskip(NEXT) | instid1(TRANS32_DEP_1)
	v_rcp_iflag_f32_e32 v5, v5
	v_mul_f32_e32 v5, 0x4f7ffffe, v5
	s_delay_alu instid0(VALU_DEP_1) | instskip(NEXT) | instid1(VALU_DEP_1)
	v_cvt_u32_f32_e32 v5, v5
	v_mul_lo_u32 v6, v6, v5
	s_delay_alu instid0(VALU_DEP_1) | instskip(NEXT) | instid1(VALU_DEP_1)
	v_mul_hi_u32 v6, v5, v6
	v_add_nc_u32_e32 v5, v5, v6
	s_wait_loadcnt 0x0
	v_sub_nc_u32_e32 v7, 0, v3
	v_xor_b32_e32 v2, v3, v2
	s_delay_alu instid0(VALU_DEP_2) | instskip(NEXT) | instid1(VALU_DEP_2)
	v_max_i32_e32 v6, v7, v3
	v_ashrrev_i32_e32 v2, 31, v2
	s_delay_alu instid0(VALU_DEP_2) | instskip(NEXT) | instid1(VALU_DEP_1)
	v_mul_hi_u32 v5, v6, v5
	v_mul_lo_u32 v7, v5, v4
	s_delay_alu instid0(VALU_DEP_1) | instskip(SKIP_1) | instid1(VALU_DEP_2)
	v_sub_nc_u32_e32 v6, v6, v7
	v_add_nc_u32_e32 v7, 1, v5
	v_sub_nc_u32_e32 v8, v6, v4
	v_cmp_ge_u32_e32 vcc_lo, v6, v4
	s_delay_alu instid0(VALU_DEP_3) | instskip(NEXT) | instid1(VALU_DEP_1)
	v_cndmask_b32_e32 v5, v5, v7, vcc_lo
	v_dual_cndmask_b32 v3, v6, v8 :: v_dual_add_nc_u32 v6, 1, v5
	s_delay_alu instid0(VALU_DEP_1) | instskip(SKIP_1) | instid1(VALU_DEP_2)
	v_cmp_ge_u32_e32 vcc_lo, v3, v4
	s_wait_alu depctr_va_vcc(0)
	v_cndmask_b32_e32 v3, v5, v6, vcc_lo
	s_delay_alu instid0(VALU_DEP_1) | instskip(NEXT) | instid1(VALU_DEP_1)
	v_xor_b32_e32 v3, v3, v2
	v_sub_nc_u32_e32 v2, v3, v2
	global_store_b32 v[0:1], v2, off offset:8
.LBB4_18:
	.loc	0 0 26 is_stmt 0 ; checks.hip:0:26
	s_or_b32 exec_lo, exec_lo, s2
 ; implicit-def: $vgpr3
.LBB4_19:
	s_wait_alu depctr_sa_sdst(0)
	s_and_not1_saveexec_b32 s1, s1
	s_cbranch_execz .LBB4_25
	s_mov_b32 s2, exec_lo
	v_cmpx_ne_u32_e32 1, v3
	s_xor_b32 s2, exec_lo, s2
	s_cbranch_execz .LBB4_22
	v_mov_b32_e32 v2, 1
	.loc	0 59 22 is_stmt 1 ; checks.hip:59:22
	global_store_b32 v[0:1], v2, off
.LBB4_22:
	.loc	0 0 22 is_stmt 0 ; checks.hip:0:22
	s_and_not1_saveexec_b32 s2, s2
	s_cbranch_execz .LBB4_24
	.loc	0 60 26 is_stmt 1 ; checks.hip:60:26
	global_load_b32 v2, v[0:1], off offset:36
	s_wait_loadcnt 0x0
	v_lshl_add_u32 v2, v2, 2, v2
	global_store_b32 v[0:1], v2, off offset:36
.LBB4_24:
	.loc	0 0 26 is_stmt 0 ; checks.hip:0:26
	s_or_b32 exec_lo, exec_lo, s2
.LBB4_25:
	s_wait_alu depctr_sa_sdst(0)
	s_or_b32 exec_lo, exec_lo, s1
.LBB4_26:
	s_wait_alu depctr_sa_sdst(0)
	s_or_b32 exec_lo, exec_lo, s0
	v_mov_b32_e32 v2, 4
	.loc	0 67 15 is_stmt 1 ; checks.hip:67:15
	global_store_b32 v[0:1], v2, off offset:396
	.loc	0 68 1 ; checks.hip:68:1
	s_endpgm
	.section	.rodata,"a",@progbits
	.amdhsa_kernel _Z5casesPi
		.amdhsa_group_segment_fixed_size 0
		.amdhsa_private_segment_fixed_size 0
		.amdhsa_kernarg_size 8
		.amdhsa_user_sgpr_count 2
		.amdhsa_user_sgpr_dispatch_ptr 0
		.amdhsa_user_sgpr_queue_ptr 0
		.amdhsa_user_sgpr_kernarg_segment_ptr 1
		.amdhsa_user_sgpr_dispatch_id 0
		.amdhsa_user_sgpr_private_segment_size 0
		.amdhsa_wavefront_size32 1
		.amdhsa_uses_dynamic_stack 0
		.amdhsa_enable_private_segment 0
		.amdhsa_system_sgpr_workgroup_id_x 1
		.amdhsa_system_sgpr_workgroup_id_y 0
		.amdhsa_system_sgpr_workgroup_id_z 0
		.amdhsa_system_sgpr_workgroup_info 0
		.amdhsa_system_vgpr_workitem_id 0
		.amdhsa_next_free_vgpr 9
		.amdhsa_next_free_sgpr 3
		.amdhsa_reserve_vcc 1
		.amdhsa_float_round_mode_32 0
		.amdhsa_float_round_mode_16_64 0
		.amdhsa_float_denorm_mode_32 3
		.amdhsa_float_denorm_mode_16_64 3
		.amdhsa_fp16_overflow 0
		.amdhsa_workgroup_processor_mode 1
		.amdhsa_memory_ordered 1
		.amdhsa_forward_progress 1
		.amdhsa_inst_pref_size 6
		.amdhsa_round_robin_scheduling 0
		.amdhsa_exception_fp_ieee_invalid_op 0
		.amdhsa_exception_fp_denorm_src 0
		.amdhsa_exception_fp_ieee_div_zero 0
		.amdhsa_exception_fp_ieee_overflow 0
		.amdhsa_exception_fp_ieee_underflow 0
		.amdhsa_exception_fp_ieee_inexact 0
		.amdhsa_exception_int_div_zero 0
	.end_amdhsa_kernel
	.text
	.size	_Z5casesPi, .Lfunc_end4-_Z5casesPi
 ; -- End function
	.set _Z5casesPi.num_vgpr, 9
	.set _Z5casesPi.num_agpr, 0
	.set _Z5casesPi.numbered_sgpr, 3
	.set _Z5casesPi.num_named_barrier, 0
	.set _Z5casesPi.private_seg_size, 0
	.set _Z5casesPi.uses_vcc, 1
	.set _Z5casesPi.uses_flat_scratch, 0
	.set _Z5casesPi.has_dyn_sized_stack, 0
	.set _Z5casesPi.has_recursion, 0
	.set _Z5casesPi.has_indirect_call, 0
	.section	.AMDGPU.csdata,"",@progbits
; Kernel info:
; codeLenInByte = 672
; TotalNumSgprs: 5
; NumVgprs: 9
; ScratchSize: 0
; MemoryBound: 0
; FloatMode: 240
; IeeeMode: 1
; LDSByteSize: 0 bytes/workgroup (compile time only)
; SGPRBlocks: 0
; VGPRBlocks: 1
; NumSGPRsForWavesPerEU: 5
; NumVGPRsForWavesPerEU: 9
; Occupancy: 16
; WaveLimiterHint : 0
; COMPUTE_PGM_RSRC2:SCRATCH_EN: 0
; COMPUTE_PGM_RSRC2:USER_SGPR: 2
; COMPUTE_PGM_RSRC2:TRAP_HANDLER: 0
; COMPUTE_PGM_RSRC2:TGID_X_EN: 1
; COMPUTE_PGM_RSRC2:TGID_Y_EN: 0
; COMPUTE_PGM_RSRC2:TGID_Z_EN: 0
; COMPUTE_PGM_RSRC2:TIDIG_COMP_CNT: 0
	.text
	.protected	_Z7by_warpPKfPf ; -- Begin function _Z7by_warpPKfPf
	.globl	_Z7by_warpPKfPf
	.type	_Z7by_warpPKfPf,@function
_Z7by_warpPKfPf: ; @_Z7by_warpPKfPf
	.loc	1 10 108 prologue_end ; ./threads.hpp:10:108 @[ checks.hip:72:19 ]
	s_load_b128 s[0:3], s[0:1], 0x0
	.loc	0 73 18 ; checks.hip:73:18
	v_lshlrev_b32_e32 v0, 2, v0
	s_wait_kmcnt 0x0
	global_load_b32 v1, v0, s[0:1]
	.loc	1 18 66 ; ./threads.hpp:18:66 @[ checks.hip:73:9 ]
	s_wait_loadcnt 0x0
	v_cmp_lt_f32_e32 vcc_lo, 1.0, v1
	.loc	0 73 9 ; checks.hip:73:9
	s_cbranch_vccz .LBB5_2
	.loc	1 27 39 ; ./threads.hpp:27:39 @[ checks.hip:74:18 ]
	v_mul_f32_e32 v2, v1, v1
	s_delay_alu instid0(VALU_DEP_1) | instskip(NEXT) | instid1(VALU_DEP_1)
	.loc	1 27 51 is_stmt 0 ; ./threads.hpp:27:51 @[ checks.hip:74:18 ]
	v_fmac_f32_e32 v1, 0x3e800000, v2
	.loc	1 27 39 ; ./threads.hpp:27:39 @[ checks.hip:74:18 ]
	v_mul_f32_e32 v2, v1, v1
	s_delay_alu instid0(VALU_DEP_1) | instskip(NEXT) | instid1(VALU_DEP_1)
	.loc	1 27 51 ; ./threads.hpp:27:51 @[ checks.hip:74:18 ]
	v_fmac_f32_e32 v1, 0x3e800000, v2
	.loc	1 27 39 ; ./threads.hpp:27:39 @[ checks.hip:74:18 ]
	v_mul_f32_e32 v2, v1, v1
	s_delay_alu instid0(VALU_DEP_1) | instskip(NEXT) | instid1(VALU_DEP_1)
	.loc	1 27 51 ; ./threads.hpp:27:51 @[ checks.hip:74:18 ]
	v_fmac_f32_e32 v1, 0x3e800000, v2
	.loc	1 27 39 ; ./threads.hpp:27:39 @[ checks.hip:74:18 ]
	v_mul_f32_e32 v2, v1, v1
	s_delay_alu instid0(VALU_DEP_1) | instskip(NEXT) | instid1(VALU_DEP_1)
	.loc	1 27 51 ; ./threads.hpp:27:51 @[ checks.hip:74:18 ]
	v_fmac_f32_e32 v1, 0x3e800000, v2
	.loc	1 27 39 ; ./threads.hpp:27:39 @[ checks.hip:74:18 ]
	v_mul_f32_e32 v2, v1, v1
	s_delay_alu instid0(VALU_DEP_1) | instskip(NEXT) | instid1(VALU_DEP_1)
	.loc	1 27 51 ; ./threads.hpp:27:51 @[ checks.hip:74:18 ]
	v_fmac_f32_e32 v1, 0x3e800000, v2
	.loc	1 27 39 ; ./threads.hpp:27:39 @[ checks.hip:74:18 ]
	v_mul_f32_e32 v2, v1, v1
	s_delay_alu instid0(VALU_DEP_1) | instskip(NEXT) | instid1(VALU_DEP_1)
	.loc	1 27 51 ; ./threads.hpp:27:51 @[ checks.hip:74:18 ]
	v_fmac_f32_e32 v1, 0x3e800000, v2
	.loc	1 27 39 ; ./threads.hpp:27:39 @[ checks.hip:74:18 ]
	v_mul_f32_e32 v2, v1, v1
	s_delay_alu instid0(VALU_DEP_1) | instskip(NEXT) | instid1(VALU_DEP_1)
	.loc	1 27 51 ; ./threads.hpp:27:51 @[ checks.hip:74:18 ]
	v_fmac_f32_e32 v1, 0x3e800000, v2
	.loc	1 27 39 ; ./threads.hpp:27:39 @[ checks.hip:74:18 ]
	v_mul_f32_e32 v2, v1, v1
	s_delay_alu instid0(VALU_DEP_1) | instskip(NEXT) | instid1(VALU_DEP_1)
	.loc	1 27 51 ; ./threads.hpp:27:51 @[ checks.hip:74:18 ]
	v_fmac_f32_e32 v1, 0x3e800000, v2
	.loc	1 27 39 ; ./threads.hpp:27:39 @[ checks.hip:74:18 ]
	v_mul_f32_e32 v2, v1, v1
	s_delay_alu instid0(VALU_DEP_1)
	.loc	1 27 51 ; ./threads.hpp:27:51 @[ checks.hip:74:18 ]
	v_fmac_f32_e32 v1, 0x3e800000, v2
	.loc	0 74 16 is_stmt 1 ; checks.hip:74:16
	global_store_b32 v0, v1, s[2:3]
	.loc	1 15 5 ; ./threads.hpp:15:5 @[ checks.hip:75:9 ]
	global_wb scope:SCOPE_SYS
	s_wait_storecnt 0x0
	.loc	1 16 5 ; ./threads.hpp:16:5 @[ checks.hip:75:9 ]
	s_barrier_signal -1
	.loc	0 0 0 is_stmt 0 ; checks.hip:0
	v_add_co_u32 v1, s0, s0, v0
	s_wait_alu depctr_va_sdst(0)
	v_add_co_ci_u32_e64 v2, null, s1, 0, s0
	.loc	1 16 5 ; ./threads.hpp:16:5 @[ checks.hip:75:9 ]
	s_barrier_wait -1
	.loc	0 76 28 is_stmt 1 ; checks.hip:76:28
	global_load_b32 v1, v[1:2], off offset:4
	.loc	1 27 39 ; ./threads.hpp:27:39 @[ checks.hip:76:22 ]
	s_wait_loadcnt 0x0
	v_mul_f32_e32 v2, v1, v1
	s_delay_alu instid0(VALU_DEP_1) | instskip(NEXT) | instid1(VALU_DEP_1)
	.loc	1 27 51 is_stmt 0 ; ./threads.hpp:27:51 @[ checks.hip:76:22 ]
	v_fmac_f32_e32 v1, 0x3e800000, v2
	.loc	1 27 39 ; ./threads.hpp:27:39 @[ checks.hip:76:22 ]
	v_mul_f32_e32 v2, v1, v1
	s_delay_alu instid0(VALU_DEP_1) | instskip(NEXT) | instid1(VALU_DEP_1)
	.loc	1 27 51 ; ./threads.hpp:27:51 @[ checks.hip:76:22 ]
	v_fmac_f32_e32 v1, 0x3e800000, v2
	.loc	1 27 39 ; ./threads.hpp:27:39 @[ checks.hip:76:22 ]
	v_mul_f32_e32 v2, v1, v1
	s_delay_alu instid0(VALU_DEP_1) | instskip(NEXT) | instid1(VALU_DEP_1)
	.loc	1 27 51 ; ./threads.hpp:27:51 @[ checks.hip:76:22 ]
	v_fmac_f32_e32 v1, 0x3e800000, v2
	.loc	1 27 39 ; ./threads.hpp:27:39 @[ checks.hip:76:22 ]
	v_mul_f32_e32 v2, v1, v1
	s_delay_alu instid0(VALU_DEP_1) | instskip(NEXT) | instid1(VALU_DEP_1)
	.loc	1 27 51 ; ./threads.hpp:27:51 @[ checks.hip:76:22 ]
	v_fmac_f32_e32 v1, 0x3e800000, v2
	.loc	1 27 39 ; ./threads.hpp:27:39 @[ checks.hip:76:22 ]
	v_mul_f32_e32 v2, v1, v1
	s_delay_alu instid0(VALU_DEP_1) | instskip(NEXT) | instid1(VALU_DEP_1)
	.loc	1 27 51 ; ./threads.hpp:27:51 @[ checks.hip:76:22 ]
	v_fmac_f32_e32 v1, 0x3e800000, v2
	.loc	1 27 39 ; ./threads.hpp:27:39 @[ checks.hip:76:22 ]
	v_mul_f32_e32 v2, v1, v1
	s_delay_alu instid0(VALU_DEP_1) | instskip(NEXT) | instid1(VALU_DEP_1)
	.loc	1 27 51 ; ./threads.hpp:27:51 @[ checks.hip:76:22 ]
	v_fmac_f32_e32 v1, 0x3e800000, v2
	.loc	1 27 39 ; ./threads.hpp:27:39 @[ checks.hip:76:22 ]
	v_mul_f32_e32 v2, v1, v1
	s_delay_alu instid0(VALU_DEP_1) | instskip(NEXT) | instid1(VALU_DEP_1)
	.loc	1 27 51 ; ./threads.hpp:27:51 @[ checks.hip:76:22 ]
	v_fmac_f32_e32 v1, 0x3e800000, v2
	.loc	1 27 39 ; ./threads.hpp:27:39 @[ checks.hip:76:22 ]
	v_mul_f32_e32 v2, v1, v1
	s_delay_alu instid0(VALU_DEP_1) | instskip(NEXT) | instid1(VALU_DEP_1)
	.loc	1 27 51 ; ./threads.hpp:27:51 @[ checks.hip:76:22 ]
	v_fmac_f32_e32 v1, 0x3e800000, v2
	.loc	1 27 39 ; ./threads.hpp:27:39 @[ checks.hip:76:22 ]
	v_mul_f32_e32 v2, v1, v1
	s_delay_alu instid0(VALU_DEP_1)
	.loc	1 27 51 ; ./threads.hpp:27:51 @[ checks.hip:76:22 ]
	v_fmac_f32_e32 v1, 0x3e800000, v2
	.loc	0 76 20 is_stmt 1 ; checks.hip:76:20
	global_store_b32 v0, v1, s[2:3] offset:4
.LBB5_2:
	.loc	0 0 20 is_stmt 0 ; checks.hip:0:20
	v_mov_b32_e32 v1, 1.0
	.loc	0 78 17 is_stmt 1 ; checks.hip:78:17
	global_store_b32 v0, v1, s[2:3] offset:256
	.loc	0 79 1 ; checks.hip:79:1
	s_endpgm
	.section	.rodata,"a",@progbits
	.amdhsa_kernel _Z7by_warpPKfPf
		.amdhsa_group_segment_fixed_size 0
		.amdhsa_private_segment_fixed_size 0
		.amdhsa_kernarg_size 16
		.amdhsa_user_sgpr_count 2
		.amdhsa_user_sgpr_dispatch_ptr 0
		.amdhsa_user_sgpr_queue_ptr 0
		.amdhsa_user_sgpr_kernarg_segment_ptr 1
		.amdhsa_user_sgpr_dispatch_id 0
		.amdhsa_user_sgpr_private_segment_size 0
		.amdhsa_wavefront_size32 1
		.amdhsa_uses_dynamic_stack 0
		.amdhsa_enable_private_segment 0
		.amdhsa_system_sgpr_workgroup_id_x 1
		.amdhsa_system_sgpr_workgroup_id_y 0
		.amdhsa_system_sgpr_workgroup_id_z 0
		.amdhsa_system_sgpr_workgroup_info 0
		.amdhsa_system_vgpr_workitem_id 0
		.amdhsa_next_free_vgpr 3
		.amdhsa_next_free_sgpr 4
		.amdhsa_reserve_vcc 1
		.amdhsa_float_round_mode_32 0
		.amdhsa_float_round_mode_16_64 0
		.amdhsa_float_denorm_mode_32 3
		.amdhsa_float_denorm_mode_16_64 3
		.amdhsa_fp16_overflow 0
		.amdhsa_workgroup_processor_mode 1
		.amdhsa_memory_ordered 1
		.amdhsa_forward_progress 1
		.amdhsa_inst_pref_size 4
		.amdhsa_round_robin_scheduling 0
		.amdhsa_exception_fp_ieee_invalid_op 0
		.amdhsa_exception_fp_denorm_src 0
		.amdhsa_exception_fp_ieee_div_zero 0
		.amdhsa_exception_fp_ieee_overflow 0
		.amdhsa_exception_fp_ieee_underflow 0
		.amdhsa_exception_fp_ieee_inexact 0
		.amdhsa_exception_int_div_zero 0
	.end_amdhsa_kernel
	.text
	.size	_Z7by_warpPKfPf, .Lfunc_end5-_Z7by_warpPKfPf
 ; -- End function
	.set _Z7by_warpPKfPf.num_vgpr, 3
	.set _Z7by_warpPKfPf.num_agpr, 0
	.set _Z7by_warpPKfPf.numbered_sgpr, 4
	.set _Z7by_warpPKfPf.num_named_barrier, 0
	.set _Z7by_warpPKfPf.private_seg_size, 0
	.set _Z7by_warpPKfPf.uses_vcc, 1
	.set _Z7by_warpPKfPf.uses_flat_scratch, 0
	.set _Z7by_warpPKfPf.has_dyn_sized_stack, 0
	.set _Z7by_warpPKfPf.has_recursion, 0
	.set _Z7by_warpPKfPf.has_indirect_call, 0
	.section	.AMDGPU.csdata,"",@progbits
; Kernel info:
; codeLenInByte = 432
; TotalNumSgprs: 6
; NumVgprs: 3
; ScratchSize: 0
; MemoryBound: 0
; FloatMode: 240
; IeeeMode: 1
; LDSByteSize: 0 bytes/workgroup (compile time only)
; SGPRBlocks: 0
; VGPRBlocks: 0
; NumSGPRsForWavesPerEU: 6
; NumVGPRsForWavesPerEU: 3
; Occupancy: 16
; WaveLimiterHint : 0
; COMPUTE_PGM_RSRC2:SCRATCH_EN: 0
; COMPUTE_PGM_RSRC2:USER_SGPR: 2
; COMPUTE_PGM_RSRC2:TRAP_HANDLER: 0
; COMPUTE_PGM_RSRC2:TGID_X_EN: 1
; COMPUTE_PGM_RSRC2:TGID_Y_EN: 0
; COMPUTE_PGM_RSRC2:TGID_Z_EN: 0
; COMPUTE_PGM_RSRC2:TIDIG_COMP_CNT: 0
	.text
	.protected	_Z10first_comePiPf ; -- Begin function _Z10first_comePiPf
	.globl	_Z10first_comePiPf
	.type	_Z10first_comePiPf,@function
_Z10first_comePiPf: ; @_Z10first_comePiPf
	.loc	1 19 64 prologue_end ; ./threads.hpp:19:64 @[ checks.hip:83:22 ]
	s_load_b128 s[0:3], s[0:1], 0x0
	s_mov_b32 s5, exec_lo
	s_mov_b32 s4, exec_lo
	v_mbcnt_lo_u32_b32 v0, s5, 0
 ; implicit-def: $vgpr1
	.loc	1 0 64 is_stmt 0 ; ./threads.hpp:0:64
	s_delay_alu instid0(VALU_DEP_1)
	.loc	1 19 64 ; ./threads.hpp:19:64 @[ checks.hip:83:22 ]
	v_cmpx_eq_u32_e32 0, v0
	s_cbranch_execz .LBB6_2
	s_bcnt1_i32_b32 s5, s5
	s_wait_alu depctr_sa_sdst(0)
	v_dual_mov_b32 v1, 0 :: v_dual_mov_b32 v2, s5
	s_wait_kmcnt 0x0
	global_atomic_add_u32 v1, v1, v2, s[0:1] th:TH_ATOMIC_RETURN scope:SCOPE_SYS
.LBB6_2:
	.loc	1 0 64 ; ./threads.hpp:0:64
	s_or_b32 exec_lo, exec_lo, s4
	.loc	1 19 64 ; ./threads.hpp:19:64 @[ checks.hip:83:22 ]
	s_wait_loadcnt 0x0
	s_wait_kmcnt 0x0
	v_readfirstlane_b32 s0, v1
	s_delay_alu instid0(VALU_DEP_1) | instskip(SKIP_1) | instid1(VALU_DEP_1)
	v_add_nc_u32_e32 v0, s0, v0
	.loc	0 84 14 is_stmt 1 ; checks.hip:84:14
	s_mov_b32 s0, exec_lo
	v_cmpx_eq_u32_e32 0, v0
	s_cbranch_execz .LBB6_4
	.loc	1 15 5 ; ./threads.hpp:15:5 @[ checks.hip:85:9 ]
	global_wb scope:SCOPE_SYS
	s_wait_storecnt 0x0
	.loc	1 16 5 ; ./threads.hpp:16:5 @[ checks.hip:85:9 ]
	s_barrier_signal -1
	s_barrier_wait -1
.LBB6_4:
	.loc	1 0 5 is_stmt 0 ; ./threads.hpp:0:5
	s_wait_alu depctr_sa_sdst(0)
	s_or_b32 exec_lo, exec_lo, s0
	.loc	0 86 5 is_stmt 1 ; checks.hip:86:5
	v_ashrrev_i32_e32 v1, 31, v0
	v_mov_b32_e32 v2, 1.0
	s_delay_alu instid0(VALU_DEP_2) | instskip(NEXT) | instid1(VALU_DEP_1)
	v_lshlrev_b64_e32 v[0:1], 2, v[0:1]
	v_add_co_u32 v0, vcc_lo, s2, v0
	s_delay_alu instid0(VALU_DEP_1)
	v_add_co_ci_u32_e64 v1, null, s3, v1, vcc_lo
	.loc	0 86 15 is_stmt 0 ; checks.hip:86:15
	global_store_b32 v[0:1], v2, off
	.loc	0 87 1 is_stmt 1 ; checks.hip:87:1
	s_endpgm
	.section	.rodata,"a",@progbits
	.amdhsa_kernel _Z10first_comePiPf
		.amdhsa_group_segment_fixed_size 0
		.amdhsa_private_segment_fixed_size 0
		.amdhsa_kernarg_size 16
		.amdhsa_user_sgpr_count 2
		.amdhsa_user_sgpr_dispatch_ptr 0
		.amdhsa_user_sgpr_queue_ptr 0
		.amdhsa_user_sgpr_kernarg_segment_ptr 1
		.amdhsa_user_sgpr_dispatch_id 0
		.amdhsa_user_sgpr_private_segment_size 0
		.amdhsa_wavefront_size32 1
		.amdhsa_uses_dynamic_stack 0
		.amdhsa_enable_private_segment 0
		.amdhsa_system_sgpr_workgroup_id_x 1
		.amdhsa_system_sgpr_workgroup_id_y 0
		.amdhsa_system_sgpr_workgroup_id_z 0
		.amdhsa_system_sgpr_workgroup_info 0
		.amdhsa_system_vgpr_workitem_id 0
		.amdhsa_next_free_vgpr 3
		.amdhsa_next_free_sgpr 6
		.amdhsa_reserve_vcc 1
		.amdhsa_float_round_mode_32 0
		.amdhsa_float_round_mode_16_64 0
		.amdhsa_float_denorm_mode_32 3
		.amdhsa_float_denorm_mode_16_64 3
		.amdhsa_fp16_overflow 0
		.amdhsa_workgroup_processor_mode 1
		.amdhsa_memory_ordered 1
		.amdhsa_forward_progress 1
		.amdhsa_inst_pref_size 2
		.amdhsa_round_robin_scheduling 0
		.amdhsa_exception_fp_ieee_invalid_op 0
		.amdhsa_exception_fp_denorm_src 0
		.amdhsa_exception_fp_ieee_div_zero 0
		.amdhsa_exception_fp_ieee_overflow 0
		.amdhsa_exception_fp_ieee_underflow 0
		.amdhsa_exception_fp_ieee_inexact 0
		.amdhsa_exception_int_div_zero 0
	.end_amdhsa_kernel
	.text
	.size	_Z10first_comePiPf, .Lfunc_end6-_Z10first_comePiPf
 ; -- End function
	.set _Z10first_comePiPf.num_vgpr, 3
	.set _Z10first_comePiPf.num_agpr, 0
	.set _Z10first_comePiPf.numbered_sgpr, 6
	.set _Z10first_comePiPf.num_named_barrier, 0
	.set _Z10first_comePiPf.private_seg_size, 0
	.set _Z10first_comePiPf.uses_vcc, 1
	.set _Z10first_comePiPf.uses_flat_scratch, 0
	.set _Z10first_comePiPf.has_dyn_sized_stack, 0
	.set _Z10first_comePiPf.has_recursion, 0
	.set _Z10first_comePiPf.has_indirect_call, 0
	.section	.AMDGPU.csdata,"",@progbits
; Kernel info:
; codeLenInByte = 188
; TotalNumSgprs: 8
; NumVgprs: 3
; ScratchSize: 0
; MemoryBound: 0
; FloatMode: 240
; IeeeMode: 1
; LDSByteSize: 0 bytes/workgroup (compile time only)
; SGPRBlocks: 0
; VGPRBlocks: 0
; NumSGPRsForWavesPerEU: 8
; NumVGPRsForWavesPerEU: 3
; Occupancy: 16
; WaveLimiterHint : 0
; COMPUTE_PGM_RSRC2:SCRATCH_EN: 0
; COMPUTE_PGM_RSRC2:USER_SGPR: 2
; COMPUTE_PGM_RSRC2:TRAP_HANDLER: 0
; COMPUTE_PGM_RSRC2:TGID_X_EN: 1
; COMPUTE_PGM_RSRC2:TGID_Y_EN: 0
; COMPUTE_PGM_RSRC2:TGID_Z_EN: 0
; COMPUTE_PGM_RSRC2:TIDIG_COMP_CNT: 0
	.text
	.type	_Z7wait_ifi,@function
_Z7wait_ifi: ; @_Z7wait_ifi
	.loc	0 90 0 ; checks.hip:90:0
	s_wait_loadcnt_dscnt 0x0
	s_wait_expcnt 0x0
	s_wait_samplecnt 0x0
	s_wait_bvhcnt 0x0
	s_wait_kmcnt 0x0
	.loc	0 91 9 prologue_end ; checks.hip:91:9
	s_mov_b32 s0, exec_lo
	v_cmpx_ne_u32_e32 0, v0
	s_cbranch_execz .LBB7_2
	.loc	1 15 5 ; ./threads.hpp:15:5 @[ checks.hip:92:9 ]
	global_wb scope:SCOPE_SYS
	s_wait_storecnt 0x0
	.loc	1 16 5 ; ./threads.hpp:16:5 @[ checks.hip:92:9 ]
	s_barrier_signal -1
	s_barrier_wait -1
.LBB7_2:
	.loc	1 0 5 is_stmt 0 ; ./threads.hpp:0:5
	s_wait_alu depctr_sa_sdst(0)
	s_or_b32 exec_lo, exec_lo, s0
	s_setpc_b64 s[30:31]
	.size	_Z7wait_ifi, .Lfunc_end7-_Z7wait_ifi
 ; -- End function
	.set .L_Z7wait_ifi.num_vgpr, 1
	.set .L_Z7wait_ifi.num_agpr, 0
	.set .L_Z7wait_ifi.numbered_sgpr, 32
	.set .L_Z7wait_ifi.num_named_barrier, 0
	.set .L_Z7wait_ifi.private_seg_size, 0
	.set .L_Z7wait_ifi.uses_vcc, 0
	.set .L_Z7wait_ifi.uses_flat_scratch, 0
	.set .L_Z7wait_ifi.has_dyn_sized_stack, 0
	.set .L_Z7wait_ifi.has_recursion, 0
	.set .L_Z7wait_ifi.has_indirect_call, 0
	.section	.AMDGPU.csdata,"",@progbits
; Function info:
; codeLenInByte = 68
; TotalNumSgprs: 32
; NumVgprs: 1
; ScratchSize: 0
; MemoryBound: 0
	.text
	.protected	_Z5callsPfi ; -- Begin function _Z5callsPfi
	.globl	_Z5callsPfi
	.type	_Z5callsPfi,@function
_Z5callsPfi: ; @_Z5callsPfi
	.loc	0 95 5 prologue_end is_stmt 1 ; checks.hip:95:5
	s_load_b96 s[4:6], s[0:1], 0x0
	v_mov_b32_e32 v1, v0
	s_getpc_b64 s[2:3]
	s_sext_i32_i16 s3, s3
	s_add_co_u32 s2, s2, _Z7wait_ifi@rel32@lo+8
	s_add_co_ci_u32 s3, s3, _Z7wait_ifi@rel32@hi+16
	s_mov_b32 s32, 0
	s_wait_kmcnt 0x0
	v_mov_b32_e32 v0, s6
	s_swappc_b64 s[30:31], s[2:3]
	.loc	0 97 18 ; checks.hip:97:18
	v_lshlrev_b32_e32 v3, 2, v1
	.loc	0 98 14 ; checks.hip:98:14
	s_mov_b32 s1, exec_lo
	.loc	0 97 18 ; checks.hip:97:18
	global_load_b32 v0, v3, s[4:5]
	.loc	1 27 39 ; ./threads.hpp:27:39 @[ checks.hip:97:12 ]
	s_wait_loadcnt 0x0
	v_mul_f32_e32 v1, v0, v0
	s_delay_alu instid0(VALU_DEP_1) | instskip(NEXT) | instid1(VALU_DEP_1)
	.loc	1 27 51 is_stmt 0 ; ./threads.hpp:27:51 @[ checks.hip:97:12 ]
	v_fmac_f32_e32 v0, 0x3e800000, v1
	.loc	1 27 39 ; ./threads.hpp:27:39 @[ checks.hip:97:12 ]
	v_mul_f32_e32 v1, v0, v0
	s_delay_alu instid0(VALU_DEP_1) | instskip(NEXT) | instid1(VALU_DEP_1)
	.loc	1 27 51 ; ./threads.hpp:27:51 @[ checks.hip:97:12 ]
	v_fmac_f32_e32 v0, 0x3e800000, v1
	.loc	1 27 39 ; ./threads.hpp:27:39 @[ checks.hip:97:12 ]
	v_mul_f32_e32 v1, v0, v0
	s_delay_alu instid0(VALU_DEP_1) | instskip(NEXT) | instid1(VALU_DEP_1)
	.loc	1 27 51 ; ./threads.hpp:27:51 @[ checks.hip:97:12 ]
	v_fmac_f32_e32 v0, 0x3e800000, v1
	.loc	1 27 39 ; ./threads.hpp:27:39 @[ checks.hip:97:12 ]
	v_mul_f32_e32 v1, v0, v0
	s_delay_alu instid0(VALU_DEP_1) | instskip(NEXT) | instid1(VALU_DEP_1)
	.loc	1 27 51 ; ./threads.hpp:27:51 @[ checks.hip:97:12 ]
	v_fmac_f32_e32 v0, 0x3e800000, v1
	.loc	1 27 39 ; ./threads.hpp:27:39 @[ checks.hip:97:12 ]
	v_mul_f32_e32 v1, v0, v0
	s_delay_alu instid0(VALU_DEP_1) | instskip(NEXT) | instid1(VALU_DEP_1)
	.loc	1 27 51 ; ./threads.hpp:27:51 @[ checks.hip:97:12 ]
	v_fmac_f32_e32 v0, 0x3e800000, v1
	.loc	1 27 39 ; ./threads.hpp:27:39 @[ checks.hip:97:12 ]
	v_mul_f32_e32 v1, v0, v0
	s_delay_alu instid0(VALU_DEP_1) | instskip(NEXT) | instid1(VALU_DEP_1)
	.loc	1 27 51 ; ./threads.hpp:27:51 @[ checks.hip:97:12 ]
	v_fmac_f32_e32 v0, 0x3e800000, v1
	.loc	1 27 39 ; ./threads.hpp:27:39 @[ checks.hip:97:12 ]
	v_mul_f32_e32 v1, v0, v0
	s_delay_alu instid0(VALU_DEP_1) | instskip(NEXT) | instid1(VALU_DEP_1)
	.loc	1 27 51 ; ./threads.hpp:27:51 @[ checks.hip:97:12 ]
	v_fmac_f32_e32 v0, 0x3e800000, v1
	.loc	1 27 39 ; ./threads.hpp:27:39 @[ checks.hip:97:12 ]
	v_mul_f32_e32 v1, v0, v0
	s_delay_alu instid0(VALU_DEP_1) | instskip(NEXT) | instid1(VALU_DEP_1)
	.loc	1 27 51 ; ./threads.hpp:27:51 @[ checks.hip:97:12 ]
	v_fmac_f32_e32 v0, 0x3e800000, v1
	.loc	1 27 39 ; ./threads.hpp:27:39 @[ checks.hip:97:12 ]
	v_mul_f32_e32 v1, v0, v0
	s_delay_alu instid0(VALU_DEP_1)
	.loc	1 27 51 ; ./threads.hpp:27:51 @[ checks.hip:97:12 ]
	v_fmac_f32_e32 v0, 0x3e800000, v1
	.loc	0 97 18 is_stmt 1 ; checks.hip:97:18
	v_add_co_u32 v1, s0, s4, v3
	s_wait_alu depctr_va_sdst(0)
	v_add_co_ci_u32_e64 v2, null, s5, 0, s0
	.loc	0 97 10 is_stmt 0 ; checks.hip:97:10
	global_store_b32 v3, v0, s[4:5]
	.loc	0 98 14 is_stmt 1 ; checks.hip:98:14
	v_cmpx_lt_f32_e32 0x40400000, v0
	s_cbranch_execz .LBB8_2
	.loc	0 99 9 ; checks.hip:99:9
	v_mov_b32_e32 v0, 1
	s_wait_alu depctr_sa_sdst(0)
	s_swappc_b64 s[30:31], s[2:3]
	.loc	0 100 10 ; checks.hip:100:10
	global_load_b32 v0, v[1:2], off
.LBB8_2:
	.loc	0 0 10 is_stmt 0 ; checks.hip:0:10
	s_wait_alu depctr_sa_sdst(0)
	s_or_b32 exec_lo, exec_lo, s1
	.loc	0 100 10 is_stmt 1 ; checks.hip:100:10
	s_wait_loadcnt 0x0
	v_mul_f32_e32 v0, 0x40400000, v0
	global_store_b32 v[1:2], v0, off
	.loc	0 101 1 ; checks.hip:101:1
	s_endpgm
	.section	.rodata,"a",@progbits
	.amdhsa_kernel _Z5callsPfi
		.amdhsa_group_segment_fixed_size 0
		.amdhsa_private_segment_fixed_size 0
		.amdhsa_kernarg_size 12
		.amdhsa_user_sgpr_count 2
		.amdhsa_user_sgpr_dispatch_ptr 0
		.amdhsa_user_sgpr_queue_ptr 0
		.amdhsa_user_sgpr_kernarg_segment_ptr 1
		.amdhsa_user_sgpr_dispatch_id 0
		.amdhsa_user_sgpr_private_segment_size 0
		.amdhsa_wavefront_size32 1
		.amdhsa_uses_dynamic_stack 0
		.amdhsa_enable_private_segment 0
		.amdhsa_system_sgpr_workgroup_id_x 1
		.amdhsa_system_sgpr_workgroup_id_y 0
		.amdhsa_system_sgpr_workgroup_id_z 0
		.amdhsa_system_sgpr_workgroup_info 0
		.amdhsa_system_vgpr_workitem_id 0
		.amdhsa_next_free_vgpr 4
		.amdhsa_next_free_sgpr 33
		.amdhsa_reserve_vcc 0
		.amdhsa_float_round_mode_32 0
		.amdhsa_float_round_mode_16_64 0
		.amdhsa_float_denorm_mode_32 3
		.amdhsa_float_denorm_mode_16_64 3
		.amdhsa_fp16_overflow 0
		.amdhsa_workgroup_processor_mode 1
		.amdhsa_memory_ordered 1
		.amdhsa_forward_progress 1
		.amdhsa_inst_pref_size 3
		.amdhsa_round_robin_scheduling 0
		.amdhsa_exception_fp_ieee_invalid_op 0
		.amdhsa_exception_fp_denorm_src 0
		.amdhsa_exception_fp_ieee_div_zero 0
		.amdhsa_exception_fp_ieee_overflow 0
		.amdhsa_exception_fp_ieee_underflow 0
		.amdhsa_exception_fp_ieee_inexact 0
		.amdhsa_exception_int_div_zero 0
	.end_amdhsa_kernel
	.text
	.size	_Z5callsPfi, .Lfunc_end8-_Z5callsPfi
 ; -- End function
	.set _Z5callsPfi.num_vgpr, max(4, .L_Z7wait_ifi.num_vgpr)
	.set _Z5callsPfi.num_agpr, max(0, .L_Z7wait_ifi.num_agpr)
	.set _Z5callsPfi.numbered_sgpr, max(33, .L_Z7wait_ifi.numbered_sgpr)
	.set _Z5callsPfi.num_named_barrier, max(0, .L_Z7wait_ifi.num_named_barrier)
	.set _Z5callsPfi.private_seg_size, 0+max(.L_Z7wait_ifi.private_seg_size)
	.set _Z5callsPfi.uses_vcc, or(0, .L_Z7wait_ifi.uses_vcc)
	.set _Z5callsPfi.uses_flat_scratch, or(0, .L_Z7wait_ifi.uses_flat_scratch)
	.set _Z5callsPfi.has_dyn_sized_stack, or(0, .L_Z7wait_ifi.has_dyn_sized_stack)
	.set _Z5callsPfi.has_recursion, or(0, .L_Z7wait_ifi.has_recursion)
	.set _Z5callsPfi.has_indirect_call, or(0, .L_Z7wait_ifi.has_indirect_call)
	.section	.AMDGPU.csdata,"",@progbits
; Kernel info:
; codeLenInByte = 324
; TotalNumSgprs: 33
; NumVgprs: 4
; ScratchSize: 0
; MemoryBound: 0
; FloatMode: 240
; IeeeMode: 1
; LDSByteSize: 0 bytes/workgroup (compile time only)
; SGPRBlocks: 0
; VGPRBlocks: 0
; NumSGPRsForWavesPerEU: 33
; NumVGPRsForWavesPerEU: 4
; Occupancy: 16
; WaveLimiterHint : 0
; COMPUTE_PGM_RSRC2:SCRATCH_EN: 0
; COMPUTE_PGM_RSRC2:USER_SGPR: 2
; COMPUTE_PGM_RSRC2:TRAP_HANDLER: 0
; COMPUTE_PGM_RSRC2:TGID_X_EN: 1
; COMPUTE_PGM_RSRC2:TGID_Y_EN: 0
; COMPUTE_PGM_RSRC2:TGID_Z_EN: 0
; COMPUTE_PGM_RSRC2:TIDIG_COMP_CNT: 0
	.text
	.protected	_Z5laterPKfPf ; -- Begin function _Z5laterPKfPf
	.globl	_Z5laterPKfPf
	.type	_Z5laterPKfPf,@function
_Z5laterPKfPf: ; @_Z5laterPKfPf
	.loc	1 10 108 prologue_end ; ./threads.hpp:10:108 @[ checks.hip:105:19 ]
	s_load_b128 s[0:3], s[0:1], 0x0
	.loc	1 0 108 is_stmt 0 ; ./threads.hpp:0:108
	v_lshlrev_b32_e32 v1, 2, v0
	s_mov_b32 s5, -1
	s_mov_b32 s4, 0
	s_wait_kmcnt 0x0
	global_load_b32 v2, v1, s[0:1]
.LBB9_1: ; =>This Inner Loop Header: Depth=1
	.loc	0 107 12 is_stmt 1 ; checks.hip:107:12
	s_load_b32 s6, s[0:1], 0x0
	.loc	0 107 5 is_stmt 0 ; checks.hip:107:5
	s_add_co_i32 s5, s5, 1
	s_add_nc_u64 s[0:1], s[0:1], 4
	s_wait_alu depctr_sa_sdst(0)
	v_mov_b32_e32 v1, s5
	.loc	0 107 18 ; checks.hip:107:18
	s_wait_loadcnt 0x0
	s_wait_kmcnt 0x0
	v_cmp_nlt_f32_e32 vcc_lo, s6, v2
	.loc	0 107 5 ; checks.hip:107:5
	s_or_b32 s4, vcc_lo, s4
	s_wait_alu depctr_sa_sdst(0)
	s_and_not1_b32 exec_lo, exec_lo, s4
	s_cbranch_execnz .LBB9_1
	.loc	0 0 5 ; checks.hip:0:5
	s_or_b32 exec_lo, exec_lo, s4
	s_delay_alu instid0(SALU_CYCLE_1)
	.loc	0 109 11 is_stmt 1 ; checks.hip:109:11
	s_mov_b32 s0, exec_lo
	v_cmpx_lt_u32_e32 9, v1
	s_cbranch_execz .LBB9_4
	.loc	1 15 5 ; ./threads.hpp:15:5 @[ checks.hip:110:9 ]
	global_wb scope:SCOPE_SYS
	s_wait_storecnt 0x0
	.loc	1 16 5 ; ./threads.hpp:16:5 @[ checks.hip:110:9 ]
	s_barrier_signal -1
	s_barrier_wait -1
.LBB9_4:
	.loc	1 0 5 is_stmt 0 ; ./threads.hpp:0:5
	s_or_b32 exec_lo, exec_lo, s0
	.loc	0 111 14 is_stmt 1 ; checks.hip:111:14
	v_cvt_f32_u32_e32 v1, v1
	.loc	0 111 5 is_stmt 0 ; checks.hip:111:5
	v_lshlrev_b32_e32 v0, 2, v0
	.loc	0 111 12 ; checks.hip:111:12
	global_store_b32 v0, v1, s[2:3]
	.loc	0 112 1 is_stmt 1 ; checks.hip:112:1
	s_endpgm
	.section	.rodata,"a",@progbits
	.amdhsa_kernel _Z5laterPKfPf
		.amdhsa_group_segment_fixed_size 0
		.amdhsa_private_segment_fixed_size 0
		.amdhsa_kernarg_size 16
		.amdhsa_user_sgpr_count 2
		.amdhsa_user_sgpr_dispatch_ptr 0
		.amdhsa_user_sgpr_queue_ptr 0
		.amdhsa_user_sgpr_kernarg_segment_ptr 1
		.amdhsa_user_sgpr_dispatch_id 0
		.amdhsa_user_sgpr_private_segment_size 0
		.amdhsa_wavefront_size32 1
		.amdhsa_uses_dynamic_stack 0
		.amdhsa_enable_private_segment 0
		.amdhsa_system_sgpr_workgroup_id_x 1
		.amdhsa_system_sgpr_workgroup_id_y 0
		.amdhsa_system_sgpr_workgroup_id_z 0
		.amdhsa_system_sgpr_workgroup_info 0
		.amdhsa_system_vgpr_workitem_id 0
		.amdhsa_next_free_vgpr 3
		.amdhsa_next_free_sgpr 7
		.amdhsa_reserve_vcc 1
		.amdhsa_float_round_mode_32 0
		.amdhsa_float_round_mode_16_64 0
		.amdhsa_float_denorm_mode_32 3
		.amdhsa_float_denorm_mode_16_64 3
		.amdhsa_fp16_overflow 0
		.amdhsa_workgroup_processor_mode 1
		.amdhsa_memory_ordered 1
		.amdhsa_forward_progress 1
		.amdhsa_inst_pref_size 2
		.amdhsa_round_robin_scheduling 0
		.amdhsa_exception_fp_ieee_invalid_op 0
		.amdhsa_exception_fp_denorm_src 0
		.amdhsa_exception_fp_ieee_div_zero 0
		.amdhsa_exception_fp_ieee_overflow 0
		.amdhsa_exception_fp_ieee_underflow 0
		.amdhsa_exception_fp_ieee_inexact 0
		.amdhsa_exception_int_div_zero 0
	.end_amdhsa_kernel
	.text
	.size	_Z5laterPKfPf, .Lfunc_end9-_Z5laterPKfPf
 ; -- End function
	.set _Z5laterPKfPf.num_vgpr, 3
	.set _Z5laterPKfPf.num_agpr, 0
	.set _Z5laterPKfPf.numbered_sgpr, 7
	.set _Z5laterPKfPf.num_named_barrier, 0
	.set _Z5laterPKfPf.private_seg_size, 0
	.set _Z5laterPKfPf.uses_vcc, 1
	.set _Z5laterPKfPf.uses_flat_scratch, 0
	.set _Z5laterPKfPf.has_dyn_sized_stack, 0
	.set _Z5laterPKfPf.has_recursion, 0
	.set _Z5laterPKfPf.has_indirect_call, 0
	.section	.AMDGPU.csdata,"",@progbits
; Kernel info:
; codeLenInByte = 160
; TotalNumSgprs: 9
; NumVgprs: 3
; ScratchSize: 0
; MemoryBound: 0
; FloatMode: 240
; IeeeMode: 1
; LDSByteSize: 0 bytes/workgroup (compile time only)
; SGPRBlocks: 0
; VGPRBlocks: 0
; NumSGPRsForWavesPerEU: 9
; NumVGPRsForWavesPerEU: 3
; Occupancy: 16
; WaveLimiterHint : 0
; COMPUTE_PGM_RSRC2:SCRATCH_EN: 0
; COMPUTE_PGM_RSRC2:USER_SGPR: 2
; COMPUTE_PGM_RSRC2:TRAP_HANDLER: 0
; COMPUTE_PGM_RSRC2:TGID_X_EN: 1
; COMPUTE_PGM_RSRC2:TGID_Y_EN: 0
; COMPUTE_PGM_RSRC2:TGID_Z_EN: 0
; COMPUTE_PGM_RSRC2:TIDIG_COMP_CNT: 0
	.text
	.protected	_Z8togetherPfPKii ; -- Begin function _Z8togetherPfPKii
	.globl	_Z8togetherPfPKii
	.type	_Z8togetherPfPKii,@function
_Z8togetherPfPKii: ; @_Z8togetherPfPKii
	.loc	1 10 108 prologue_end ; ./threads.hpp:10:108 @[ checks.hip:117:19 ]
	s_load_b128 s[4:7], s[0:1], 0x0
	.loc	0 118 15 ; checks.hip:118:15
	v_lshlrev_b32_e32 v3, 2, v0
	s_wait_kmcnt 0x0
	global_load_b32 v4, v3, s[4:5]
	v_add_co_u32 v1, s2, s4, v3
	s_delay_alu instid0(VALU_DEP_1)
	v_add_co_ci_u32_e64 v2, null, s5, 0, s2
	.loc	0 120 16 ; checks.hip:120:16
	s_mov_b32 s2, exec_lo
	.loc	0 118 13 ; checks.hip:118:13
	s_wait_loadcnt 0x0
	ds_store_b32 v3, v4
	.loc	0 120 16 ; checks.hip:120:16
	v_cmpx_lt_f32_e32 0, v4
	s_cbranch_execz .LBB10_2
	.loc	1 27 39 ; ./threads.hpp:27:39 @[ checks.hip:121:23 ]
	v_mul_f32_e32 v5, v4, v4
	s_delay_alu instid0(VALU_DEP_1) | instskip(NEXT) | instid1(VALU_DEP_1)
	.loc	1 27 51 is_stmt 0 ; ./threads.hpp:27:51 @[ checks.hip:121:23 ]
	v_fmac_f32_e32 v4, 0x3e800000, v5
	.loc	1 27 39 ; ./threads.hpp:27:39 @[ checks.hip:121:23 ]
	v_mul_f32_e32 v5, v4, v4
	s_delay_alu instid0(VALU_DEP_1) | instskip(NEXT) | instid1(VALU_DEP_1)
	.loc	1 27 51 ; ./threads.hpp:27:51 @[ checks.hip:121:23 ]
	v_fmac_f32_e32 v4, 0x3e800000, v5
	.loc	1 27 39 ; ./threads.hpp:27:39 @[ checks.hip:121:23 ]
	v_mul_f32_e32 v5, v4, v4
	s_delay_alu instid0(VALU_DEP_1) | instskip(NEXT) | instid1(VALU_DEP_1)
	.loc	1 27 51 ; ./threads.hpp:27:51 @[ checks.hip:121:23 ]
	v_fmac_f32_e32 v4, 0x3e800000, v5
	.loc	1 27 39 ; ./threads.hpp:27:39 @[ checks.hip:121:23 ]
	v_mul_f32_e32 v5, v4, v4
	s_delay_alu instid0(VALU_DEP_1) | instskip(NEXT) | instid1(VALU_DEP_1)
	.loc	1 27 51 ; ./threads.hpp:27:51 @[ checks.hip:121:23 ]
	v_fmac_f32_e32 v4, 0x3e800000, v5
	.loc	1 27 39 ; ./threads.hpp:27:39 @[ checks.hip:121:23 ]
	v_mul_f32_e32 v5, v4, v4
	s_delay_alu instid0(VALU_DEP_1) | instskip(NEXT) | instid1(VALU_DEP_1)
	.loc	1 27 51 ; ./threads.hpp:27:51 @[ checks.hip:121:23 ]
	v_fmac_f32_e32 v4, 0x3e800000, v5
	.loc	1 27 39 ; ./threads.hpp:27:39 @[ checks.hip:121:23 ]
	v_mul_f32_e32 v5, v4, v4
	s_delay_alu instid0(VALU_DEP_1) | instskip(NEXT) | instid1(VALU_DEP_1)
	.loc	1 27 51 ; ./threads.hpp:27:51 @[ checks.hip:121:23 ]
	v_fmac_f32_e32 v4, 0x3e800000, v5
	.loc	1 27 39 ; ./threads.hpp:27:39 @[ checks.hip:121:23 ]
	v_mul_f32_e32 v5, v4, v4
	s_delay_alu instid0(VALU_DEP_1) | instskip(NEXT) | instid1(VALU_DEP_1)
	.loc	1 27 51 ; ./threads.hpp:27:51 @[ checks.hip:121:23 ]
	v_fmac_f32_e32 v4, 0x3e800000, v5
	.loc	1 27 39 ; ./threads.hpp:27:39 @[ checks.hip:121:23 ]
	v_mul_f32_e32 v5, v4, v4
	s_delay_alu instid0(VALU_DEP_1) | instskip(NEXT) | instid1(VALU_DEP_1)
	.loc	1 27 51 ; ./threads.hpp:27:51 @[ checks.hip:121:23 ]
	v_fmac_f32_e32 v4, 0x3e800000, v5
	.loc	1 27 39 ; ./threads.hpp:27:39 @[ checks.hip:121:23 ]
	v_mul_f32_e32 v5, v4, v4
	s_delay_alu instid0(VALU_DEP_1)
	.loc	1 27 51 ; ./threads.hpp:27:51 @[ checks.hip:121:23 ]
	v_fmac_f32_e32 v4, 0x3e800000, v5
	.loc	0 121 21 is_stmt 1 ; checks.hip:121:21
	global_store_b32 v[1:2], v4, off offset:256
.LBB10_2:
	.loc	0 0 21 is_stmt 0 ; checks.hip:0:21
	s_wait_alu depctr_sa_sdst(0)
	s_or_b32 exec_lo, exec_lo, s2
	.loc	1 10 108 is_stmt 1 ; ./threads.hpp:10:108 @[ checks.hip:117:19 ]
	s_load_b32 s2, s[0:1], 0x10
	.loc	0 122 11 ; checks.hip:122:11
	s_wait_kmcnt 0x0
	s_cmp_lt_i32 s2, 5
	s_cselect_b32 s0, -1, 0
	s_cmp_eq_u32 ttmp9, 0
	s_cselect_b32 s1, -1, 0
	s_delay_alu instid0(SALU_CYCLE_1) | instskip(NEXT) | instid1(SALU_CYCLE_1)
	.loc	0 122 15 is_stmt 0 ; checks.hip:122:15
	s_or_b32 s0, s1, s0
	s_and_b32 vcc_lo, exec_lo, s0
	s_cbranch_vccnz .LBB10_4
	.loc	1 15 5 is_stmt 1 ; ./threads.hpp:15:5 @[ checks.hip:123:9 ]
	global_wb scope:SCOPE_SYS
	.loc	1 16 5 ; ./threads.hpp:16:5 @[ checks.hip:123:9 ]
	s_wait_storecnt_dscnt 0x0
	s_barrier_signal -1
	s_barrier_wait -1
.LBB10_4:
	.loc	1 10 108 ; ./threads.hpp:10:108 @[ checks.hip:117:19 ]
	v_mov_b32_e32 v4, 0
	.loc	0 124 12 ; checks.hip:124:12
	global_load_b32 v5, v4, s[6:7] offset:4
	.loc	0 124 24 is_stmt 0 ; checks.hip:124:24
	s_wait_loadcnt 0x0
	v_cmp_ge_i32_e32 vcc_lo, s2, v5
	.loc	0 124 5 ; checks.hip:124:5
	s_cbranch_vccnz .LBB10_9
	v_add_nc_u32_e32 v0, 1, v0
	s_add_nc_u64 s[0:1], s[6:7], 8
	s_branch .LBB10_7
.LBB10_6: ;   in Loop: Header=BB10_7 Depth=1
	.loc	0 124 12 is_stmt 1 ; checks.hip:124:12
	global_load_b32 v5, v4, s[0:1]
	.loc	0 124 5 is_stmt 0 ; checks.hip:124:5
	v_add_nc_u32_e32 v0, 1, v0
	s_add_nc_u64 s[0:1], s[0:1], 4
	.loc	0 124 24 ; checks.hip:124:24
	s_wait_loadcnt 0x0
	v_cmp_lt_i32_e32 vcc_lo, s2, v5
	.loc	0 124 5 ; checks.hip:124:5
	s_cbranch_vccz .LBB10_9
.LBB10_7: ; =>This Inner Loop Header: Depth=1
	.loc	0 0 5 ; checks.hip:0:5
	s_delay_alu instid0(VALU_DEP_1)
	.loc	0 125 36 is_stmt 1 ; checks.hip:125:36
	v_and_b32_e32 v5, 63, v0
	.loc	0 125 16 is_stmt 0 ; checks.hip:125:16
	global_load_b32 v6, v[1:2], off
	.loc	0 125 19 ; checks.hip:125:19
	v_lshlrev_b32_e32 v5, 2, v5
	ds_load_b32 v5, v5
	.loc	0 125 16 ; checks.hip:125:16
	s_wait_loadcnt_dscnt 0x0
	v_add_f32_e32 v5, v5, v6
	global_store_b32 v[1:2], v5, off
	.loc	1 15 5 is_stmt 1 ; ./threads.hpp:15:5 @[ checks.hip:126:9 ]
	global_wb scope:SCOPE_SYS
	s_wait_storecnt 0x0
	.loc	1 16 5 ; ./threads.hpp:16:5 @[ checks.hip:126:9 ]
	s_barrier_signal -1
	s_barrier_wait -1
	.loc	0 127 19 ; checks.hip:127:19
	global_load_b32 v5, v[1:2], off
	.loc	0 127 17 is_stmt 0 ; checks.hip:127:17
	s_wait_loadcnt 0x0
	ds_store_b32 v3, v5
	.loc	0 128 13 is_stmt 1 ; checks.hip:128:13
	ds_load_b32 v5, v4
	.loc	0 128 21 is_stmt 0 ; checks.hip:128:21
	s_wait_dscnt 0x0
	v_cmp_nlt_f32_e32 vcc_lo, 0x40a00000, v5
	s_cbranch_vccnz .LBB10_6
	.loc	1 15 5 is_stmt 1 ; ./threads.hpp:15:5 @[ checks.hip:129:13 ]
	global_wb scope:SCOPE_SYS
	s_wait_storecnt 0x0
	.loc	1 16 5 ; ./threads.hpp:16:5 @[ checks.hip:129:13 ]
	s_barrier_signal -1
	s_barrier_wait -1
	s_branch .LBB10_6
.LBB10_9:
	.loc	0 132 1 ; checks.hip:132:1
	s_endpgm
	.section	.rodata,"a",@progbits
	.amdhsa_kernel _Z8togetherPfPKii
		.amdhsa_group_segment_fixed_size 256
		.amdhsa_private_segment_fixed_size 0
		.amdhsa_kernarg_size 20
		.amdhsa_user_sgpr_count 2
		.amdhsa_user_sgpr_dispatch_ptr 0
		.amdhsa_user_sgpr_queue_ptr 0
		.amdhsa_user_sgpr_kernarg_segment_ptr 1
		.amdhsa_user_sgpr_dispatch_id 0
		.amdhsa_user_sgpr_private_segment_size 0
		.amdhsa_wavefront_size32 1
		.amdhsa_uses_dynamic_stack 0
		.amdhsa_enable_private_segment 0
		.amdhsa_system_sgpr_workgroup_id_x 1
		.amdhsa_system_sgpr_workgroup_id_y 0
		.amdhsa_system_sgpr_workgroup_id_z 0
		.amdhsa_system_sgpr_workgroup_info 0
		.amdhsa_system_vgpr_workitem_id 0
		.amdhsa_next_free_vgpr 7
		.amdhsa_next_free_sgpr 8
		.amdhsa_reserve_vcc 1
		.amdhsa_float_round_mode_32 0
		.amdhsa_float_round_mode_16_64 0
		.amdhsa_float_denorm_mode_32 3
		.amdhsa_float_denorm_mode_16_64 3
		.amdhsa_fp16_overflow 0
		.amdhsa_workgroup_processor_mode 1
		.amdhsa_memory_ordered 1
		.amdhsa_forward_progress 1
		.amdhsa_inst_pref_size 5
		.amdhsa_round_robin_scheduling 0
		.amdhsa_exception_fp_ieee_invalid_op 0
		.amdhsa_exception_fp_denorm_src 0
		.amdhsa_exception_fp_ieee_div_zero 0
		.amdhsa_exception_fp_ieee_overflow 0
		.amdhsa_exception_fp_ieee_underflow 0
		.amdhsa_exception_fp_ieee_inexact 0
		.amdhsa_exception_int_div_zero 0
	.end_amdhsa_kernel
	.text
	.size	_Z8togetherPfPKii, .Lfunc_end10-_Z8togetherPfPKii
 ; -- End function
	.set _Z8togetherPfPKii.num_vgpr, 7
	.set _Z8togetherPfPKii.num_agpr, 0
	.set _Z8togetherPfPKii.numbered_sgpr, 8
	.set _Z8togetherPfPKii.num_named_barrier, 0
	.set _Z8togetherPfPKii.private_seg_size, 0
	.set _Z8togetherPfPKii.uses_vcc, 1
	.set _Z8togetherPfPKii.uses_flat_scratch, 0
	.set _Z8togetherPfPKii.has_dyn_sized_stack, 0
	.set _Z8togetherPfPKii.has_recursion, 0
	.set _Z8togetherPfPKii.has_indirect_call, 0
	.section	.AMDGPU.csdata,"",@progbits
; Kernel info:
; codeLenInByte = 532
; TotalNumSgprs: 10
; NumVgprs: 7
; ScratchSize: 0
; MemoryBound: 0
; FloatMode: 240
; IeeeMode: 1
; LDSByteSize: 256 bytes/workgroup (compile time only)
; SGPRBlocks: 0
; VGPRBlocks: 0
; NumSGPRsForWavesPerEU: 10
; NumVGPRsForWavesPerEU: 7
; Occupancy: 16
; WaveLimiterHint : 0
; COMPUTE_PGM_RSRC2:SCRATCH_EN: 0
; COMPUTE_PGM_RSRC2:USER_SGPR: 2
; COMPUTE_PGM_RSRC2:TRAP_HANDLER: 0
; COMPUTE_PGM_RSRC2:TGID_X_EN: 1
; COMPUTE_PGM_RSRC2:TGID_Y_EN: 0
; COMPUTE_PGM_RSRC2:TGID_Z_EN: 0
; COMPUTE_PGM_RSRC2:TIDIG_COMP_CNT: 0
	.text
	.protected	_Z6partedPKiPf ; -- Begin function _Z6partedPKiPf
	.globl	_Z6partedPKiPf
	.type	_Z6partedPKiPf,@function
_Z6partedPKiPf: ; @_Z6partedPKiPf
	.loc	1 10 108 prologue_end ; ./threads.hpp:10:108 @[ checks.hip:136:19 ]
	s_load_b128 s[0:3], s[0:1], 0x0
	.loc	0 137 9 ; checks.hip:137:9
	v_lshlrev_b32_e32 v0, 2, v0
 ; implicit-def: $vgpr2
	s_wait_kmcnt 0x0
	global_load_b32 v1, v0, s[0:1]
	.loc	0 0 0 is_stmt 0 ; checks.hip:0
	v_add_co_u32 v0, s0, s2, v0
	.loc	0 137 17 ; checks.hip:137:17
	s_wait_loadcnt 0x0
	v_cmp_ne_u32_e32 vcc_lo, 3, v1
	.loc	0 0 0 ; checks.hip:0
	v_add_co_ci_u32_e64 v1, null, s3, 0, s0
	.loc	0 137 17 ; checks.hip:137:17
	s_and_saveexec_b32 s0, vcc_lo
	s_wait_alu depctr_sa_sdst(0)
	s_xor_b32 s0, exec_lo, s0
	s_cbranch_execz .LBB11_2
	.loc	0 140 18 is_stmt 1 ; checks.hip:140:18
	s_clause 0x1
	global_load_b32 v2, v[0:1], off offset:256
	global_load_b32 v3, v[0:1], off offset:512
	.loc	0 140 30 is_stmt 0 ; checks.hip:140:30
	s_wait_loadcnt 0x0
	v_mul_f32_e32 v2, v2, v3
.LBB11_2:
	.loc	0 0 30 ; checks.hip:0:30
	s_wait_alu depctr_sa_sdst(0)
	s_and_not1_saveexec_b32 s0, s0
	s_cbranch_execz .LBB11_4
	.loc	0 138 24 is_stmt 1 ; checks.hip:138:24
	global_load_b32 v2, v[0:1], off
	.loc	1 27 39 ; ./threads.hpp:27:39 @[ checks.hip:138:18 ]
	s_wait_loadcnt 0x0
	v_mul_f32_e32 v3, v2, v2
	s_delay_alu instid0(VALU_DEP_1) | instskip(NEXT) | instid1(VALU_DEP_1)
	.loc	1 27 51 is_stmt 0 ; ./threads.hpp:27:51 @[ checks.hip:138:18 ]
	v_fmac_f32_e32 v2, 0x3e800000, v3
	.loc	1 27 39 ; ./threads.hpp:27:39 @[ checks.hip:138:18 ]
	v_mul_f32_e32 v3, v2, v2
	s_delay_alu instid0(VALU_DEP_1) | instskip(NEXT) | instid1(VALU_DEP_1)
	.loc	1 27 51 ; ./threads.hpp:27:51 @[ checks.hip:138:18 ]
	v_fmac_f32_e32 v2, 0x3e800000, v3
	.loc	1 27 39 ; ./threads.hpp:27:39 @[ checks.hip:138:18 ]
	v_mul_f32_e32 v3, v2, v2
	s_delay_alu instid0(VALU_DEP_1) | instskip(NEXT) | instid1(VALU_DEP_1)
	.loc	1 27 51 ; ./threads.hpp:27:51 @[ checks.hip:138:18 ]
	v_fmac_f32_e32 v2, 0x3e800000, v3
	.loc	1 27 39 ; ./threads.hpp:27:39 @[ checks.hip:138:18 ]
	v_mul_f32_e32 v3, v2, v2
	s_delay_alu instid0(VALU_DEP_1) | instskip(NEXT) | instid1(VALU_DEP_1)
	.loc	1 27 51 ; ./threads.hpp:27:51 @[ checks.hip:138:18 ]
	v_fmac_f32_e32 v2, 0x3e800000, v3
	.loc	1 27 39 ; ./threads.hpp:27:39 @[ checks.hip:138:18 ]
	v_mul_f32_e32 v3, v2, v2
	s_delay_alu instid0(VALU_DEP_1) | instskip(NEXT) | instid1(VALU_DEP_1)
	.loc	1 27 51 ; ./threads.hpp:27:51 @[ checks.hip:138:18 ]
	v_fmac_f32_e32 v2, 0x3e800000, v3
	.loc	1 27 39 ; ./threads.hpp:27:39 @[ checks.hip:138:18 ]
	v_mul_f32_e32 v3, v2, v2
	s_delay_alu instid0(VALU_DEP_1) | instskip(NEXT) | instid1(VALU_DEP_1)
	.loc	1 27 51 ; ./threads.hpp:27:51 @[ checks.hip:138:18 ]
	v_fmac_f32_e32 v2, 0x3e800000, v3
	.loc	1 27 39 ; ./threads.hpp:27:39 @[ checks.hip:138:18 ]
	v_mul_f32_e32 v3, v2, v2
	s_delay_alu instid0(VALU_DEP_1) | instskip(NEXT) | instid1(VALU_DEP_1)
	.loc	1 27 51 ; ./threads.hpp:27:51 @[ checks.hip:138:18 ]
	v_fmac_f32_e32 v2, 0x3e800000, v3
	.loc	1 27 39 ; ./threads.hpp:27:39 @[ checks.hip:138:18 ]
	v_mul_f32_e32 v3, v2, v2
	s_delay_alu instid0(VALU_DEP_1) | instskip(NEXT) | instid1(VALU_DEP_1)
	.loc	1 27 51 ; ./threads.hpp:27:51 @[ checks.hip:138:18 ]
	v_fmac_f32_e32 v2, 0x3e800000, v3
	.loc	1 27 39 ; ./threads.hpp:27:39 @[ checks.hip:138:18 ]
	v_mul_f32_e32 v3, v2, v2
	s_delay_alu instid0(VALU_DEP_1)
	.loc	1 27 51 ; ./threads.hpp:27:51 @[ checks.hip:138:18 ]
	v_fmac_f32_e32 v2, 0x3e800000, v3
.LBB11_4:
	.loc	1 0 51 ; ./threads.hpp:0:51
	s_wait_alu depctr_sa_sdst(0)
	s_or_b32 exec_lo, exec_lo, s0
	global_store_b32 v[0:1], v2, off
	.loc	0 141 1 is_stmt 1 ; checks.hip:141:1
	s_endpgm
	.section	.rodata,"a",@progbits
	.amdhsa_kernel _Z6partedPKiPf
		.amdhsa_group_segment_fixed_size 0
		.amdhsa_private_segment_fixed_size 0
		.amdhsa_kernarg_size 16
		.amdhsa_user_sgpr_count 2
		.amdhsa_user_sgpr_dispatch_ptr 0
		.amdhsa_user_sgpr_queue_ptr 0
		.amdhsa_user_sgpr_kernarg_segment_ptr 1
		.amdhsa_user_sgpr_dispatch_id 0
		.amdhsa_user_sgpr_private_segment_size 0
		.amdhsa_wavefront_size32 1
		.amdhsa_uses_dynamic_stack 0
		.amdhsa_enable_private_segment 0
		.amdhsa_system_sgpr_workgroup_id_x 1
		.amdhsa_system_sgpr_workgroup_id_y 0
		.amdhsa_system_sgpr_workgroup_id_z 0
		.amdhsa_system_sgpr_workgroup_info 0
		.amdhsa_system_vgpr_workitem_id 0
		.amdhsa_next_free_vgpr 4
		.amdhsa_next_free_sgpr 4
		.amdhsa_reserve_vcc 1
		.amdhsa_float_round_mode_32 0
		.amdhsa_float_round_mode_16_64 0
		.amdhsa_float_denorm_mode_32 3
		.amdhsa_float_denorm_mode_16_64 3
		.amdhsa_fp16_overflow 0
		.amdhsa_workgroup_processor_mode 1
		.amdhsa_memory_ordered 1
		.amdhsa_forward_progress 1
		.amdhsa_inst_pref_size 3
		.amdhsa_round_robin_scheduling 0
		.amdhsa_exception_fp_ieee_invalid_op 0
		.amdhsa_exception_fp_denorm_src 0
		.amdhsa_exception_fp_ieee_div_zero 0
		.amdhsa_exception_fp_ieee_overflow 0
		.amdhsa_exception_fp_ieee_underflow 0
		.amdhsa_exception_fp_ieee_inexact 0
		.amdhsa_exception_int_div_zero 0
	.end_amdhsa_kernel
	.text
	.size	_Z6partedPKiPf, .Lfunc_end11-_Z6partedPKiPf
 ; -- End function
	.set _Z6partedPKiPf.num_vgpr, 4
	.set _Z6partedPKiPf.num_agpr, 0
	.set _Z6partedPKiPf.numbered_sgpr, 4
	.set _Z6partedPKiPf.num_named_barrier, 0
	.set _Z6partedPKiPf.private_seg_size, 0
	.set _Z6partedPKiPf.uses_vcc, 1
	.set _Z6partedPKiPf.uses_flat_scratch, 0
	.set _Z6partedPKiPf.has_dyn_sized_stack, 0
	.set _Z6partedPKiPf.has_recursion, 0
	.set _Z6partedPKiPf.has_indirect_call, 0
	.section	.AMDGPU.csdata,"",@progbits
; Kernel info:
; codeLenInByte = 300
; TotalNumSgprs: 6
; NumVgprs: 4
; ScratchSize: 0
; MemoryBound: 0
; FloatMode: 240
; IeeeMode: 1
; LDSByteSize: 0 bytes/workgroup (compile time only)
; SGPRBlocks: 0
; VGPRBlocks: 0
; NumSGPRsForWavesPerEU: 6
; NumVGPRsForWavesPerEU: 4
; Occupancy: 16
; WaveLimiterHint : 1
; COMPUTE_PGM_RSRC2:SCRATCH_EN: 0
; COMPUTE_PGM_RSRC2:USER_SGPR: 2
; COMPUTE_PGM_RSRC2:TRAP_HANDLER: 0
; COMPUTE_PGM_RSRC2:TGID_X_EN: 1
; COMPUTE_PGM_RSRC2:TGID_Y_EN: 0
; COMPUTE_PGM_RSRC2:TGID_Z_EN: 0
; COMPUTE_PGM_RSRC2:TIDIG_COMP_CNT: 0
	.text
	.protected	_Z7crowdedPKfPf ; -- Begin function _Z7crowdedPKfPf
	.globl	_Z7crowdedPKfPf
	.type	_Z7crowdedPKfPf,@function
_Z7crowdedPKfPf: ; @_Z7crowdedPKfPf
	.loc	1 10 108 prologue_end ; ./threads.hpp:10:108 @[ checks.hip:145:19 ]
	s_load_b128 s[0:3], s[0:1], 0x0
	.loc	0 149 19 ; checks.hip:149:19
	v_lshlrev_b32_e32 v15, 2, v0
	s_wait_kmcnt 0x0
	s_clause 0x2
	global_load_b128 v[11:14], v15, s[0:1] offset:64
	global_load_b128 v[4:7], v15, s[0:1] offset:48
	global_load_b128 v[0:3], v15, s[2:3] offset:36
	.loc	0 153 20 ; checks.hip:153:20
	s_wait_loadcnt 0x2
	scratch_store_b128 off, v[11:14], off offset:56 ; 16-byte Folded Spill
	s_wait_loadcnt 0x1
	scratch_store_b128 off, v[4:7], off ; 16-byte Folded Spill
	s_wait_loadcnt 0x0
	v_fmac_f32_e32 v3, v4, v14
	.loc	0 0 20 is_stmt 0 ; checks.hip:0:20
	s_clause 0x1 ; 28-byte Folded Spill
	scratch_store_b128 off, v[0:3], off offset:28
	scratch_store_b96 off, v[4:6], off offset:44
	.loc	0 153 20 ; checks.hip:153:20
	global_load_b128 v[0:3], v15, s[2:3] offset:52
	s_wait_loadcnt 0x0
	s_clause 0x1 ; 28-byte Folded Spill
	scratch_store_b128 off, v[0:3], off offset:100
	scratch_store_b96 off, v[4:6], off offset:116
	scratch_load_b128 v[4:7], off, off ; 16-byte Folded Reload
	s_wait_loadcnt 0x0
	s_clause 0x1 ; 28-byte Folded Reload
	scratch_load_b128 v[6:9], off, off offset:100
	scratch_load_b96 v[10:12], off, off offset:116
	s_wait_loadcnt 0x0
	s_clause 0x1 ; 28-byte Folded Reload
	scratch_load_b128 v[7:10], off, off offset:28 th:TH_LOAD_LU
	scratch_load_b96 v[11:13], off, off offset:44 th:TH_LOAD_LU
	s_wait_loadcnt 0x1
	v_dual_mov_b32 v0, v7 :: v_dual_mov_b32 v1, v8
	v_dual_mov_b32 v2, v9 :: v_dual_mov_b32 v3, v10
	scratch_load_b128 v[7:10], off, off offset:56 ; 16-byte Folded Reload
	s_wait_loadcnt 0x0
	v_fma_f32 v4, v5, v9, v6
	scratch_load_b128 v[5:8], off, off ; 16-byte Folded Reload
	s_wait_loadcnt 0x0
	s_clause 0x1 ; 28-byte Folded Reload
	scratch_load_b128 v[8:11], off, off offset:100
	scratch_load_b96 v[12:14], off, off offset:116
	s_wait_loadcnt 0x0
	scratch_load_b128 v[10:13], off, off offset:56 ; 16-byte Folded Reload
	s_wait_loadcnt 0x0
	v_fma_f32 v5, v7, v11, v9
	.loc	0 0 20 ; checks.hip:0:20
	s_clause 0x1 ; 28-byte Folded Spill
	scratch_store_b128 off, v[0:3], off offset:28
	scratch_store_b96 off, v[4:6], off offset:44
	.loc	0 153 20 ; checks.hip:153:20
	s_clause 0x1 ; 32-byte Folded Reload
	scratch_load_b128 v[11:14], off, off
	scratch_load_b128 v[7:10], off, off offset:100
	s_wait_loadcnt 0x1
	s_clause 0x2 ; 40-byte Folded Reload
	scratch_load_b96 v[11:13], off, off offset:116
	scratch_load_b128 v[0:3], off, off offset:28
	scratch_load_b96 v[4:6], off, off offset:44
	s_wait_loadcnt 0x2
	scratch_load_b128 v[10:13], off, off offset:56 th:TH_LOAD_LU ; 16-byte Folded Reload
	s_wait_loadcnt 0x0
	v_fma_f32 v6, v14, v10, v9
	s_clause 0x1 ; 28-byte Folded Spill
	scratch_store_b128 off, v[0:3], off offset:28
	scratch_store_b96 off, v[4:6], off offset:44
	s_clause 0x1 ; 28-byte Folded Reload
	scratch_load_b128 v[0:3], off, off offset:100 th:TH_LOAD_LU
	scratch_load_b96 v[4:6], off, off offset:116 th:TH_LOAD_LU
	v_mov_b32_e32 v14, v13
	v_mov_b32_e32 v13, v12
	v_mov_b32_e32 v12, v11
	s_wait_loadcnt 0x1
	v_dual_mov_b32 v11, v10 :: v_dual_mov_b32 v10, v3
	scratch_load_b128 v[0:3], off, off ; 16-byte Folded Reload
	s_wait_loadcnt 0x1
	v_mov_b32_e32 v6, v11
	s_wait_loadcnt 0x0
	s_delay_alu instid0(VALU_DEP_1)
	v_dual_fmac_f32 v10, v3, v6 :: v_dual_mov_b32 v7, v12
	.loc	0 0 20 ; checks.hip:0:20
	v_dual_mov_b32 v8, v13 :: v_dual_mov_b32 v9, v14
	v_dual_mov_b32 v13, v2 :: v_dual_mov_b32 v12, v1
	v_mov_b32_e32 v11, v0
	.loc	0 153 20 ; checks.hip:153:20
	global_load_b128 v[0:3], v15, s[2:3] offset:68
	s_wait_loadcnt 0x0
	s_clause 0x1 ; 28-byte Folded Spill
	scratch_store_b128 off, v[0:3], off offset:156
	scratch_store_b96 off, v[4:6], off offset:172
	s_clause 0x1 ; 28-byte Folded Reload
	scratch_load_b128 v[0:3], off, off offset:156
	scratch_load_b96 v[4:6], off, off offset:172
	s_wait_loadcnt 0x1
	v_fma_f32 v11, v13, v7, v0
	scratch_load_b128 v[0:3], off, off offset:156 ; 16-byte Folded Reload
	s_wait_loadcnt 0x1
	scratch_load_b96 v[4:6], off, off offset:172 ; 12-byte Folded Reload
	s_wait_loadcnt 0x0
	scratch_load_b128 v[2:5], off, off ; 16-byte Folded Reload
	s_wait_loadcnt 0x0
	v_fma_f32 v12, v3, v8, v1
	s_clause 0x1 ; 28-byte Folded Reload
	scratch_load_b128 v[0:3], off, off offset:156
	scratch_load_b96 v[4:6], off, off offset:172
	s_wait_loadcnt 0x0
	scratch_load_b128 v[3:6], off, off th:TH_LOAD_LU ; 16-byte Folded Reload
	s_wait_loadcnt 0x0
	v_fma_f32 v13, v3, v9, v2
	.loc	0 149 19 is_stmt 1 ; checks.hip:149:19
	global_load_b128 v[0:3], v15, s[0:1] offset:32
	s_clause 0x1 ; 28-byte Folded Spill
	scratch_store_b128 off, v[7:10], off offset:100
	scratch_store_b96 off, v[11:13], off offset:116
	.loc	0 153 20 ; checks.hip:153:20
	global_load_b128 v[8:11], v15, s[2:3] offset:20
	.loc	0 149 19 ; checks.hip:149:19
	s_wait_loadcnt 0x1
	scratch_store_b128 off, v[0:3], off ; 16-byte Folded Spill
	global_load_b128 v[1:4], v15, s[0:1] offset:80
	.loc	0 153 20 ; checks.hip:153:20
	s_wait_loadcnt 0x0
	v_fmac_f32_e32 v11, v0, v4
	s_clause 0x2 ; 44-byte Folded Spill
	scratch_store_b128 off, v[8:11], off offset:128
	scratch_store_b96 off, v[12:14], off offset:144
	scratch_store_b128 off, v[1:4], off offset:56
	s_clause 0x3 ; 56-byte Folded Reload
	scratch_load_b128 v[8:11], off, off offset:128 th:TH_LOAD_LU
	scratch_load_b96 v[12:14], off, off offset:144 th:TH_LOAD_LU
	scratch_load_b128 v[0:3], off, off offset:28
	scratch_load_b96 v[4:6], off, off offset:44
	s_wait_loadcnt 0x0
	scratch_load_b128 v[1:4], off, off ; 16-byte Folded Reload
	s_wait_loadcnt 0x0
	scratch_load_b128 v[3:6], off, off offset:56 ; 16-byte Folded Reload
	s_wait_loadcnt 0x0
	v_fma_f32 v12, v2, v5, v0
	s_clause 0x1 ; 28-byte Folded Reload
	scratch_load_b128 v[0:3], off, off offset:28
	scratch_load_b96 v[4:6], off, off offset:44
	s_wait_loadcnt 0x0
	scratch_load_b128 v[2:5], off, off ; 16-byte Folded Reload
	v_mov_b32_e32 v13, v12
	v_mov_b32_e32 v12, v11
	v_mov_b32_e32 v11, v10
	v_mov_b32_e32 v10, v9
	v_mov_b32_e32 v9, v8
	s_wait_loadcnt 0x0
	scratch_load_b128 v[5:8], off, off offset:56 ; 16-byte Folded Reload
	s_wait_loadcnt 0x0
	v_fma_f32 v14, v4, v6, v1
	.loc	0 0 20 is_stmt 0 ; checks.hip:0:20
	v_dual_mov_b32 v1, v9 :: v_dual_mov_b32 v2, v10
	v_dual_mov_b32 v3, v11 :: v_dual_mov_b32 v4, v12
	s_delay_alu instid0(VALU_DEP_3)
	v_dual_mov_b32 v5, v13 :: v_dual_mov_b32 v6, v14
	.loc	0 153 20 ; checks.hip:153:20
	s_clause 0x1 ; 28-byte Folded Reload
	scratch_load_b128 v[7:10], off, off offset:28
	scratch_load_b96 v[11:13], off, off offset:44
	s_wait_loadcnt 0x0
	scratch_load_b128 v[11:14], off, off ; 16-byte Folded Reload
	s_wait_loadcnt 0x0
	scratch_load_b128 v[10:13], off, off offset:56 ; 16-byte Folded Reload
	s_wait_loadcnt 0x0
	v_fma_f32 v7, v14, v10, v9
	s_clause 0x1 ; 28-byte Folded Reload
	scratch_load_b128 v[8:11], off, off offset:156 th:TH_LOAD_LU
	scratch_load_b96 v[12:14], off, off offset:172 th:TH_LOAD_LU
	s_clause 0x1 ; 28-byte Folded Spill
	scratch_store_b128 off, v[1:4], off offset:128
	scratch_store_b96 off, v[5:7], off offset:144
	s_wait_loadcnt 0x1
	v_mov_b32_e32 v8, v11
	scratch_load_b128 v[0:3], off, off ; 16-byte Folded Reload
	s_wait_loadcnt 0x1
	scratch_load_b128 v[11:14], off, off offset:56 th:TH_LOAD_LU ; 16-byte Folded Reload
	s_wait_loadcnt 0x0
	v_fmac_f32_e32 v8, v3, v11
	global_load_b128 v[0:3], v15, s[2:3] offset:84
	s_wait_loadcnt 0x0
	s_clause 0x1 ; 28-byte Folded Spill
	scratch_store_b128 off, v[0:3], off offset:184
	scratch_store_b96 off, v[4:6], off offset:200
	s_clause 0x1 ; 28-byte Folded Reload
	scratch_load_b128 v[0:3], off, off offset:184
	scratch_load_b96 v[4:6], off, off offset:200
	s_wait_loadcnt 0x0
	scratch_load_b128 v[1:4], off, off ; 16-byte Folded Reload
	s_wait_loadcnt 0x0
	v_fma_f32 v9, v3, v12, v0
	s_clause 0x1 ; 28-byte Folded Reload
	scratch_load_b128 v[0:3], off, off offset:184
	scratch_load_b96 v[4:6], off, off offset:200
	s_wait_loadcnt 0x0
	scratch_load_b128 v[2:5], off, off ; 16-byte Folded Reload
	s_wait_loadcnt 0x0
	v_fma_f32 v10, v3, v13, v1
	s_clause 0x1 ; 28-byte Folded Reload
	scratch_load_b128 v[0:3], off, off offset:184
	scratch_load_b96 v[4:6], off, off offset:200
	s_wait_loadcnt 0x0
	scratch_load_b128 v[3:6], off, off th:TH_LOAD_LU ; 16-byte Folded Reload
	s_wait_loadcnt 0x0
	v_fma_f32 v11, v3, v14, v2
	s_clause 0x1 ; 28-byte Folded Spill
	scratch_store_b128 off, v[5:8], off offset:156
	scratch_store_b96 off, v[9:11], off offset:172
	.loc	0 149 19 is_stmt 1 ; checks.hip:149:19
	s_clause 0x2
	global_load_b128 v[4:7], v15, s[0:1] offset:16
	global_load_b128 v[10:13], v15, s[0:1] offset:96
	global_load_b128 v[0:3], v15, s[2:3] offset:4
	s_wait_loadcnt 0x2
	scratch_store_b128 off, v[4:7], off offset:84 ; 16-byte Folded Spill
	.loc	0 153 20 ; checks.hip:153:20
	s_wait_loadcnt 0x1
	scratch_store_b128 off, v[10:13], off offset:212 ; 16-byte Folded Spill
	s_wait_loadcnt 0x0
	v_fmac_f32_e32 v3, v4, v13
	.loc	0 0 20 is_stmt 0 ; checks.hip:0:20
	s_clause 0x1 ; 28-byte Folded Spill
	scratch_store_b128 off, v[0:3], off
	scratch_store_b96 off, v[4:6], off offset:16
	.loc	0 153 20 ; checks.hip:153:20
	s_clause 0x1 ; 28-byte Folded Reload
	scratch_load_b128 v[0:3], off, off offset:128
	scratch_load_b96 v[4:6], off, off offset:144
	s_wait_loadcnt 0x0
	s_clause 0x1 ; 28-byte Folded Reload
	scratch_load_b128 v[1:4], off, off
	scratch_load_b96 v[5:7], off, off offset:16
	s_wait_loadcnt 0x0
	scratch_load_b128 v[5:8], off, off offset:84 ; 16-byte Folded Reload
	s_wait_loadcnt 0x0
	v_fma_f32 v5, v6, v12, v0
	.loc	0 0 20 ; checks.hip:0:20
	s_clause 0x1 ; 28-byte Folded Spill
	scratch_store_b128 off, v[1:4], off
	scratch_store_b96 off, v[5:7], off offset:16
	.loc	0 153 20 ; checks.hip:153:20
	s_clause 0x1 ; 28-byte Folded Reload
	scratch_load_b128 v[0:3], off, off offset:128
	scratch_load_b96 v[4:6], off, off offset:144
	s_wait_loadcnt 0x0
	s_clause 0x1 ; 28-byte Folded Reload
	scratch_load_b128 v[2:5], off, off
	scratch_load_b96 v[6:8], off, off offset:16
	s_wait_loadcnt 0x0
	scratch_load_b128 v[7:10], off, off offset:84 ; 16-byte Folded Reload
	s_wait_loadcnt 0x0
	v_fma_f32 v7, v9, v11, v1
	.loc	0 0 20 ; checks.hip:0:20
	s_clause 0x1 ; 28-byte Folded Spill
	scratch_store_b128 off, v[2:5], off
	scratch_store_b96 off, v[6:8], off offset:16
	.loc	0 153 20 ; checks.hip:153:20
	s_clause 0x1 ; 28-byte Folded Reload
	scratch_load_b128 v[2:5], off, off offset:128
	scratch_load_b96 v[6:8], off, off offset:144
	s_wait_loadcnt 0x0
	s_clause 0x1 ; 28-byte Folded Reload
	scratch_load_b128 v[5:8], off, off
	scratch_load_b96 v[9:11], off, off offset:16
	s_wait_loadcnt 0x0
	s_clause 0x1 ; 32-byte Folded Reload
	scratch_load_b128 v[11:14], off, off offset:84
	scratch_load_b128 v[0:3], off, off offset:212
	s_wait_loadcnt 0x0
	v_fma_f32 v11, v14, v0, v4
	s_clause 0x1 ; 28-byte Folded Spill
	scratch_store_b128 off, v[5:8], off
	scratch_store_b96 off, v[9:11], off offset:16
	s_clause 0x1 ; 28-byte Folded Reload
	scratch_load_b128 v[0:3], off, off offset:184 th:TH_LOAD_LU
	scratch_load_b96 v[4:6], off, off offset:200 th:TH_LOAD_LU
	s_wait_loadcnt 0x0
	s_clause 0x1 ; 32-byte Folded Reload
	scratch_load_b128 v[4:7], off, off offset:84
	scratch_load_b128 v[8:11], off, off offset:212
	s_wait_loadcnt 0x0
	v_fmac_f32_e32 v3, v7, v8
	.loc	0 0 20 ; checks.hip:0:20
	s_delay_alu instid0(VALU_DEP_1)
	v_mov_b32_e32 v9, v3
	.loc	0 153 20 ; checks.hip:153:20
	global_load_b128 v[0:3], v15, s[2:3] offset:100
	s_wait_loadcnt 0x0
	s_clause 0x1 ; 28-byte Folded Spill
	scratch_store_b128 off, v[0:3], off offset:56
	scratch_store_b96 off, v[4:6], off offset:72
	s_clause 0x1 ; 32-byte Folded Reload
	scratch_load_b128 v[11:14], off, off offset:84
	scratch_load_b128 v[0:3], off, off offset:212
	s_wait_loadcnt 0x0
	s_clause 0x1 ; 28-byte Folded Reload
	scratch_load_b128 v[2:5], off, off offset:56
	scratch_load_b96 v[6:8], off, off offset:72
	s_wait_loadcnt 0x1
	v_fma_f32 v10, v13, v1, v2
	scratch_load_b128 v[11:14], off, off offset:84 ; 16-byte Folded Reload
	s_wait_loadcnt 0x1
	s_clause 0x1 ; 32-byte Folded Reload
	scratch_load_b128 v[5:8], off, off offset:212
	scratch_load_b128 v[0:3], off, off offset:56
	s_wait_loadcnt 0x1
	scratch_load_b96 v[4:6], off, off offset:72 ; 12-byte Folded Reload
	v_mov_b32_e32 v8, v9
	v_mov_b32_e32 v9, v10
	s_wait_loadcnt 0x1
	v_fma_f32 v10, v12, v7, v1
	scratch_load_b128 v[11:14], off, off offset:84 th:TH_LOAD_LU ; 16-byte Folded Reload
	s_wait_loadcnt 0x1
	s_clause 0x1 ; 32-byte Folded Reload
	scratch_load_b128 v[4:7], off, off offset:212 th:TH_LOAD_LU
	scratch_load_b128 v[0:3], off, off offset:56
	.loc	0 150 20 is_stmt 1 ; checks.hip:150:20
	s_wait_loadcnt 0x0
	global_load_b32 v0, v15, s[0:1] offset:396
	.loc	0 153 20 ; checks.hip:153:20
	scratch_load_b96 v[4:6], off, off offset:72 ; 12-byte Folded Reload
	v_fma_f32 v11, v11, v7, v2
	.loc	1 27 39 ; ./threads.hpp:27:39 @[ checks.hip:150:14 ]
	s_wait_loadcnt 0x1
	v_mul_f32_e32 v1, v0, v0
	s_wait_loadcnt 0x0
	.loc	0 150 20 ; checks.hip:150:20
	s_clause 0x2 ; 32-byte Folded Spill
	scratch_store_b128 off, v[5:8], off offset:184
	scratch_store_b96 off, v[9:11], off offset:200
	scratch_store_b32 off, v15, off offset:228
	.loc	1 27 51 ; ./threads.hpp:27:51 @[ checks.hip:150:14 ]
	v_fmac_f32_e32 v0, 0x3e800000, v1
	.loc	1 0 51 is_stmt 0 ; ./threads.hpp:0:51
	s_delay_alu instid0(VALU_DEP_1) | instskip(NEXT) | instid1(VALU_DEP_1)
	.loc	1 27 39 ; ./threads.hpp:27:39 @[ checks.hip:150:14 ]
	v_mul_f32_e32 v1, v0, v0
	.loc	1 27 51 ; ./threads.hpp:27:51 @[ checks.hip:150:14 ]
	v_fmac_f32_e32 v0, 0x3e800000, v1
	.loc	1 0 51 ; ./threads.hpp:0:51
	s_delay_alu instid0(VALU_DEP_1) | instskip(NEXT) | instid1(VALU_DEP_1)
	.loc	1 27 39 ; ./threads.hpp:27:39 @[ checks.hip:150:14 ]
	v_mul_f32_e32 v1, v0, v0
	.loc	1 27 51 ; ./threads.hpp:27:51 @[ checks.hip:150:14 ]
	v_fmac_f32_e32 v0, 0x3e800000, v1
	.loc	1 0 51 ; ./threads.hpp:0:51
	s_delay_alu instid0(VALU_DEP_1) | instskip(NEXT) | instid1(VALU_DEP_1)
	.loc	1 27 39 ; ./threads.hpp:27:39 @[ checks.hip:150:14 ]
	v_mul_f32_e32 v1, v0, v0
	.loc	1 27 51 ; ./threads.hpp:27:51 @[ checks.hip:150:14 ]
	v_fmac_f32_e32 v0, 0x3e800000, v1
	.loc	1 0 51 ; ./threads.hpp:0:51
	s_delay_alu instid0(VALU_DEP_1) | instskip(NEXT) | instid1(VALU_DEP_1)
	.loc	1 27 39 ; ./threads.hpp:27:39 @[ checks.hip:150:14 ]
	v_mul_f32_e32 v1, v0, v0
	.loc	1 27 51 ; ./threads.hpp:27:51 @[ checks.hip:150:14 ]
	v_fmac_f32_e32 v0, 0x3e800000, v1
	.loc	1 0 51 ; ./threads.hpp:0:51
	s_delay_alu instid0(VALU_DEP_1) | instskip(NEXT) | instid1(VALU_DEP_1)
	.loc	1 27 39 ; ./threads.hpp:27:39 @[ checks.hip:150:14 ]
	v_mul_f32_e32 v1, v0, v0
	.loc	1 27 51 ; ./threads.hpp:27:51 @[ checks.hip:150:14 ]
	v_fmac_f32_e32 v0, 0x3e800000, v1
	.loc	1 0 51 ; ./threads.hpp:0:51
	s_delay_alu instid0(VALU_DEP_1) | instskip(NEXT) | instid1(VALU_DEP_1)
	.loc	1 27 39 ; ./threads.hpp:27:39 @[ checks.hip:150:14 ]
	v_mul_f32_e32 v1, v0, v0
	.loc	1 27 51 ; ./threads.hpp:27:51 @[ checks.hip:150:14 ]
	v_fmac_f32_e32 v0, 0x3e800000, v1
	.loc	1 0 51 ; ./threads.hpp:0:51
	s_delay_alu instid0(VALU_DEP_1) | instskip(NEXT) | instid1(VALU_DEP_1)
	.loc	1 27 39 ; ./threads.hpp:27:39 @[ checks.hip:150:14 ]
	v_mul_f32_e32 v1, v0, v0
	.loc	1 27 51 ; ./threads.hpp:27:51 @[ checks.hip:150:14 ]
	v_fmac_f32_e32 v0, 0x3e800000, v1
	.loc	1 0 51 ; ./threads.hpp:0:51
	s_delay_alu instid0(VALU_DEP_1) | instskip(NEXT) | instid1(VALU_DEP_1)
	.loc	1 27 39 ; ./threads.hpp:27:39 @[ checks.hip:150:14 ]
	v_mul_f32_e32 v1, v0, v0
	.loc	1 27 51 ; ./threads.hpp:27:51 @[ checks.hip:150:14 ]
	v_fmac_f32_e32 v0, 0x3e800000, v1
	.loc	0 153 20 is_stmt 1 ; checks.hip:153:20
	s_clause 0x1 ; 28-byte Folded Reload
	scratch_load_b128 v[1:4], off, off offset:56
	scratch_load_b96 v[5:7], off, off offset:72
	s_wait_loadcnt 0x0
	global_load_b96 v[5:7], v15, s[2:3] offset:116
	scratch_store_b128 off, v[1:4], off offset:56 ; 16-byte Folded Spill
	s_wait_loadcnt 0x0
	scratch_store_b96 off, v[5:7], off offset:72 ; 12-byte Folded Spill
	.loc	0 149 19 ; checks.hip:149:19
	global_load_b128 v[1:4], v15, s[0:1]
	s_wait_loadcnt 0x0
	scratch_store_b128 off, v[1:4], off offset:84 ; 16-byte Folded Spill
	global_load_b128 v[4:7], v15, s[0:1] offset:112
	.loc	0 153 20 ; checks.hip:153:20
	s_clause 0x1 ; 28-byte Folded Reload
	scratch_load_b128 v[8:11], off, off
	scratch_load_b96 v[12:14], off, off offset:16
	s_wait_loadcnt 0x0
	scratch_load_b128 v[9:12], off, off offset:84 ; 16-byte Folded Reload
	s_wait_loadcnt 0x0
	v_fma_f32 v1, v10, v6, v8
	s_clause 0x1 ; 28-byte Folded Reload
	scratch_load_b128 v[8:11], off, off
	scratch_load_b96 v[12:14], off, off offset:16
	s_wait_loadcnt 0x0
	scratch_load_b128 v[10:13], off, off offset:84 ; 16-byte Folded Reload
	s_wait_loadcnt 0x0
	v_fma_f32 v2, v12, v5, v9
	s_clause 0x1 ; 28-byte Folded Reload
	scratch_load_b128 v[8:11], off, off
	scratch_load_b96 v[12:14], off, off offset:16
	s_wait_loadcnt 0x0
	scratch_load_b128 v[11:14], off, off offset:84 ; 16-byte Folded Reload
	s_wait_loadcnt 0x0
	v_fma_f32 v3, v14, v4, v10
	s_clause 0x1 ; 28-byte Folded Reload
	scratch_load_b128 v[8:11], off, off offset:56 th:TH_LOAD_LU
	scratch_load_b96 v[12:14], off, off offset:72 th:TH_LOAD_LU
	s_wait_loadcnt 0x0
	v_mov_b32_e32 v8, v11
	v_dual_mov_b32 v9, v12 :: v_dual_mov_b32 v10, v13
	v_mov_b32_e32 v11, v14
	scratch_load_b128 v[12:15], off, off offset:84 th:TH_LOAD_LU ; 16-byte Folded Reload
	s_wait_loadcnt 0x0
	v_fmac_f32_e32 v8, v15, v4
	v_fma_f32 v9, v14, v5, v9
	v_fma_f32 v10, v13, v6, v10
	v_fmac_f32_e32 v11, v12, v7
	s_clause 0x1 ; 28-byte Folded Spill
	scratch_store_b128 off, v[5:8], off offset:56
	scratch_store_b96 off, v[9:11], off offset:72
	v_fmac_f32_e32 v0, v12, v7
	s_clause 0x2 ; 32-byte Folded Reload
	scratch_load_b32 v4, off, off offset:228 th:TH_LOAD_LU
	scratch_load_b128 v[5:8], off, off offset:128 th:TH_LOAD_LU
	scratch_load_b96 v[9:11], off, off offset:144 th:TH_LOAD_LU
	s_wait_loadcnt 0x0
	global_store_b128 v4, v[8:11], s[2:3] offset:32
	s_clause 0x1 ; 28-byte Folded Reload
	scratch_load_b128 v[5:8], off, off offset:28 th:TH_LOAD_LU
	scratch_load_b96 v[9:11], off, off offset:44 th:TH_LOAD_LU
	s_wait_loadcnt 0x0
	global_store_b128 v4, v[8:11], s[2:3] offset:48
	s_clause 0x1 ; 28-byte Folded Reload
	scratch_load_b128 v[5:8], off, off offset:100 th:TH_LOAD_LU
	scratch_load_b96 v[9:11], off, off offset:116 th:TH_LOAD_LU
	s_wait_loadcnt 0x0
	global_store_b128 v4, v[8:11], s[2:3] offset:64
	s_clause 0x1 ; 28-byte Folded Reload
	scratch_load_b128 v[5:8], off, off offset:156 th:TH_LOAD_LU
	scratch_load_b96 v[9:11], off, off offset:172 th:TH_LOAD_LU
	s_wait_loadcnt 0x0
	global_store_b128 v4, v[8:11], s[2:3] offset:80
	s_clause 0x1 ; 28-byte Folded Reload
	scratch_load_b128 v[5:8], off, off offset:184 th:TH_LOAD_LU
	scratch_load_b96 v[9:11], off, off offset:200 th:TH_LOAD_LU
	s_wait_loadcnt 0x0
	global_store_b128 v4, v[8:11], s[2:3] offset:96
	s_clause 0x1 ; 28-byte Folded Reload
	scratch_load_b128 v[5:8], off, off th:TH_LOAD_LU
	scratch_load_b96 v[9:11], off, off offset:16 th:TH_LOAD_LU
	s_wait_loadcnt 0x0
	global_store_b128 v4, v[8:11], s[2:3] offset:16
	s_clause 0x1 ; 28-byte Folded Reload
	scratch_load_b128 v[5:8], off, off offset:56 th:TH_LOAD_LU
	scratch_load_b96 v[9:11], off, off offset:72 th:TH_LOAD_LU
	s_wait_loadcnt 0x0
	s_clause 0x1
	global_store_b128 v4, v[8:11], s[2:3] offset:112
	; meta instruction
	global_store_b128 v4, v[0:3], s[2:3]
	.loc	0 154 1 ; checks.hip:154:1
	s_endpgm
	.section	.rodata,"a",@progbits
	.amdhsa_kernel _Z7crowdedPKfPf
		.amdhsa_group_segment_fixed_size 0
		.amdhsa_private_segment_fixed_size 236
		.amdhsa_kernarg_size 16
		.amdhsa_user_sgpr_count 2
		.amdhsa_user_sgpr_dispatch_ptr 0
		.amdhsa_user_sgpr_queue_ptr 0
		.amdhsa_user_sgpr_kernarg_segment_ptr 1
		.amdhsa_user_sgpr_dispatch_id 0
		.amdhsa_user_sgpr_private_segment_size 0
		.amdhsa_wavefront_size32 1
		.amdhsa_uses_dynamic_stack 0
		.amdhsa_enable_private_segment 1
		.amdhsa_system_sgpr_workgroup_id_x 1
		.amdhsa_system_sgpr_workgroup_id_y 0
		.amdhsa_system_sgpr_workgroup_id_z 0
		.amdhsa_system_sgpr_workgroup_info 0
		.amdhsa_system_vgpr_workitem_id 0
		.amdhsa_next_free_vgpr 16
		.amdhsa_next_free_sgpr 4
		.amdhsa_reserve_vcc 0
		.amdhsa_float_round_mode_32 0
		.amdhsa_float_round_mode_16_64 0
		.amdhsa_float_denorm_mode_32 3
		.amdhsa_float_denorm_mode_16_64 3
		.amdhsa_fp16_overflow 0
		.amdhsa_workgroup_processor_mode 1
		.amdhsa_memory_ordered 1
		.amdhsa_forward_progress 1
		.amdhsa_inst_pref_size 26
		.amdhsa_round_robin_scheduling 0
		.amdhsa_exception_fp_ieee_invalid_op 0
		.amdhsa_exception_fp_denorm_src 0
		.amdhsa_exception_fp_ieee_div_zero 0
		.amdhsa_exception_fp_ieee_overflow 0
		.amdhsa_exception_fp_ieee_underflow 0
		.amdhsa_exception_fp_ieee_inexact 0
		.amdhsa_exception_int_div_zero 0
	.end_amdhsa_kernel
	.text
	.size	_Z7crowdedPKfPf, .Lfunc_end12-_Z7crowdedPKfPf
 ; -- End function
	.set _Z7crowdedPKfPf.num_vgpr, 16
	.set _Z7crowdedPKfPf.num_agpr, 0
	.set _Z7crowdedPKfPf.numbered_sgpr, 4
	.set _Z7crowdedPKfPf.num_named_barrier, 0
	.set _Z7crowdedPKfPf.private_seg_size, 236
	.set _Z7crowdedPKfPf.uses_vcc, 0
	.set _Z7crowdedPKfPf.uses_flat_scratch, 1
	.set _Z7crowdedPKfPf.has_dyn_sized_stack, 0
	.set _Z7crowdedPKfPf.has_recursion, 0
	.set _Z7crowdedPKfPf.has_indirect_call, 0
	.section	.AMDGPU.csdata,"",@progbits
; Kernel info:
; codeLenInByte = 3328
; TotalNumSgprs: 4
; NumVgprs: 16
; ScratchSize: 236
; MemoryBound: 0
; FloatMode: 240
; IeeeMode: 1
; LDSByteSize: 0 bytes/workgroup (compile time only)
; SGPRBlocks: 0
; VGPRBlocks: 1
; NumSGPRsForWavesPerEU: 4
; NumVGPRsForWavesPerEU: 16
; Occupancy: 16
; WaveLimiterHint : 1
; COMPUTE_PGM_RSRC2:SCRATCH_EN: 1
; COMPUTE_PGM_RSRC2:USER_SGPR: 2
; COMPUTE_PGM_RSRC2:TRAP_HANDLER: 0
; COMPUTE_PGM_RSRC2:TGID_X_EN: 1
; COMPUTE_PGM_RSRC2:TGID_Y_EN: 0
; COMPUTE_PGM_RSRC2:TGID_Z_EN: 0
; COMPUTE_PGM_RSRC2:TIDIG_COMP_CNT: 0
	.text
	.fill 96, 4, 3214868480
	.section	.AMDGPU.gpr_maximums,"",@progbits
	.set amdgpu.max_num_vgpr, 1
	.set amdgpu.max_num_agpr, 0
	.set amdgpu.max_num_sgpr, 32
	.set amdgpu.max_num_named_barrier, 0
	.text
	.type	__hip_cuid_8eb0a4166b45d281,@object ; @__hip_cuid_8eb0a4166b45d281
	.section	.bss,"aw",@nobits
	.globl	__hip_cuid_8eb0a4166b45d281
__hip_cuid_8eb0a4166b45d281:
	.byte	0 ; 0x0
	.size	__hip_cuid_8eb0a4166b45d281, 1

	.ident	"Ubuntu clang version 22.1.8 (1ubuntu1)"
	.section	".note.GNU-stack","",@progbits
	.addrsig
	.addrsig_sym __hip_cuid_8eb0a4166b45d281
	.amdgpu_metadata
---
amdhsa.kernels:
  - .args:
      - .address_space:  global
        .offset:         0
        .size:           8
        .value_kind:     global_buffer
    .group_segment_fixed_size: 256
    .kernarg_segment_align: 8
    .kernarg_segment_size: 8
    .max_flat_workgroup_size: 1024
    .name:           _Z6halvesPf
    .private_segment_fixed_size: 0
    .sgpr_count:     2
    .sgpr_spill_count: 0
    .symbol:         _Z6halvesPf.kd
    .uniform_work_group_size: 1
    .uses_dynamic_stack: false
    .vgpr_count:     5
    .vgpr_spill_count: 0
    .wavefront_size: 32
    .workgroup_processor_mode: 1
  - .args:
      - .address_space:  global
        .offset:         0
        .size:           8
        .value_kind:     global_buffer
      - .address_space:  global
        .offset:         8
        .size:           8
        .value_kind:     global_buffer
    .group_segment_fixed_size: 256
    .kernarg_segment_align: 8
    .kernarg_segment_size: 16
    .max_flat_workgroup_size: 1024
    .name:           _Z6roundsPKiPf
    .private_segment_fixed_size: 0
    .sgpr_count:     6
    .sgpr_spill_count: 0
    .symbol:         _Z6roundsPKiPf.kd
    .uniform_work_group_size: 1
    .uses_dynamic_stack: false
    .vgpr_count:     9
    .vgpr_spill_count: 0
    .wavefront_size: 32
    .workgroup_processor_mode: 1
  - .args:
      - .address_space:  global
        .offset:         0
        .size:           8
        .value_kind:     global_buffer
      - .address_space:  global
        .offset:         8
        .size:           8
        .value_kind:     global_buffer
    .group_segment_fixed_size: 256
    .kernarg_segment_align: 8
    .kernarg_segment_size: 16
    .max_flat_workgroup_size: 1024
    .name:           _Z5earlyPKfPf
    .private_segment_fixed_size: 0
    .sgpr_count:     4
    .sgpr_spill_count: 0
    .symbol:         _Z5earlyPKfPf.kd
    .uniform_work_group_size: 1
    .uses_dynamic_stack: false
    .vgpr_count:     3
    .vgpr_spill_count: 0
    .wavefront_size: 32
    .workgroup_processor_mode: 1
  - .args:
      - .address_space:  global
        .offset:         0
        .size:           8
        .value_kind:     global_buffer
    .group_segment_fixed_size: 0
    .kernarg_segment_align: 8
    .kernarg_segment_size: 8
    .max_flat_workgroup_size: 1024
    .name:           _Z5apartPf
    .private_segment_fixed_size: 0
    .sgpr_count:     4
    .sgpr_spill_count: 0
    .symbol:         _Z5apartPf.kd
    .uniform_work_group_size: 1
    .uses_dynamic_stack: false
    .vgpr_count:     7
    .vgpr_spill_count: 0
    .wavefront_size: 32
    .workgroup_processor_mode: 1
  - .args:
      - .address_space:  global
        .offset:         0
        .size:           8
        .value_kind:     global_buffer
    .group_segment_fixed_size: 0
    .kernarg_segment_align: 8
    .kernarg_segment_size: 8
    .max_flat_workgroup_size: 1024
    .name:           _Z5casesPi
    .private_segment_fixed_size: 0
    .sgpr_count:     5
    .sgpr_spill_count: 0
    .symbol:         _Z5casesPi.kd
    .uniform_work_group_size: 1
    .uses_dynamic_stack: false
    .vgpr_count:     9
    .vgpr_spill_count: 0
    .wavefront_size: 32
    .workgroup_processor_mode: 1
  - .args:
      - .address_space:  global
        .offset:         0
        .size:           8
        .value_kind:     global_buffer
      - .address_space:  global
        .offset:         8
        .size:           8
        .value_kind:     global_buffer
    .group_segment_fixed_size: 0
    .kernarg_segment_align: 8
    .kernarg_segment_size: 16
    .max_flat_workgroup_size: 1024
    .name:           _Z7by_warpPKfPf
    .private_segment_fixed_size: 0
    .sgpr_count:     6
    .sgpr_spill_count: 0
    .symbol:         _Z7by_warpPKfPf.kd
    .uniform_work_group_size: 1
    .uses_dynamic_stack: false
    .vgpr_count:     3
    .vgpr_spill_count: 0
    .wavefront_size: 32
    .workgroup_processor_mode: 1
  - .args:
      - .address_space:  global
        .offset:         0
        .size:           8
        .value_kind:     global_buffer
      - .address_space:  global
        .offset:         8
        .size:           8
        .value_kind:     global_buffer
    .group_segment_fixed_size: 0
    .kernarg_segment_align: 8
    .kernarg_segment_size: 16
    .max_flat_workgroup_size: 1024
    .name:           _Z10first_comePiPf
    .private_segment_fixed_size: 0
    .sgpr_count:     8
    .sgpr_spill_count: 0
    .symbol:         _Z10first_comePiPf.kd
    .uniform_work_group_size: 1
    .uses_dynamic_stack: false
    .vgpr_count:     3
    .vgpr_spill_count: 0
    .wavefront_size: 32
    .workgroup_processor_mode: 1
  - .args:
      - .address_space:  global
        .offset:         0
        .size:           8
        .value_kind:     global_buffer
      - .offset:         8
        .size:           4
        .value_kind:     by_value
    .group_segment_fixed_size: 0
    .kernarg_segment_align: 8
    .kernarg_segment_size: 12
    .max_flat_workgroup_size: 1024
    .name:           _Z5callsPfi
    .private_segment_fixed_size: 0
    .sgpr_count:     33
    .sgpr_spill_count: 0
    .symbol:         _Z5callsPfi.kd
    .uniform_work_group_size: 1
    .uses_dynamic_stack: false
    .vgpr_count:     4
    .vgpr_spill_count: 0
    .wavefront_size: 32
    .workgroup_processor_mode: 1
  - .args:
      - .address_space:  global
        .offset:         0
        .size:           8
        .value_kind:     global_buffer
      - .address_space:  global
        .offset:         8
        .size:           8
        .value_kind:     global_buffer
    .group_segment_fixed_size: 0
    .kernarg_segment_align: 8
    .kernarg_segment_size: 16
    .max_flat_workgroup_size: 1024
    .name:           _Z5laterPKfPf
    .private_segment_fixed_size: 0
    .sgpr_count:     9
    .sgpr_spill_count: 0
    .symbol:         _Z5laterPKfPf.kd
    .uniform_work_group_size: 1
    .uses_dynamic_stack: false
    .vgpr_count:     3
    .vgpr_spill_count: 0
    .wavefront_size: 32
    .workgroup_processor_mode: 1
  - .args:
      - .address_space:  global
        .offset:         0
        .size:           8
        .value_kind:     global_buffer
      - .address_space:  global
        .offset:         8
        .size:           8
        .value_kind:     global_buffer
      - .offset:         16
        .size:           4
        .value_kind:     by_value
    .group_segment_fixed_size: 256
    .kernarg_segment_align: 8
    .kernarg_segment_size: 20
    .max_flat_workgroup_size: 1024
    .name:           _Z8togetherPfPKii
    .private_segment_fixed_size: 0
    .sgpr_count:     10
    .sgpr_spill_count: 0
    .symbol:         _Z8togetherPfPKii.kd
    .uniform_work_group_size: 1
    .uses_dynamic_stack: false
    .vgpr_count:     7
    .vgpr_spill_count: 0
    .wavefront_size: 32
    .workgroup_processor_mode: 1
  - .args:
      - .address_space:  global
        .offset:         0
        .size:           8
        .value_kind:     global_buffer
      - .address_space:  global
        .offset:         8
        .size:           8
        .value_kind:     global_buffer
    .group_segment_fixed_size: 0
    .kernarg_segment_align: 8
    .kernarg_segment_size: 16
    .max_flat_workgroup_size: 1024
    .name:           _Z6partedPKiPf
    .private_segment_fixed_size: 0
    .sgpr_count:     6
    .sgpr_spill_count: 0
    .symbol:         _Z6partedPKiPf.kd
    .uniform_work_group_size: 1
    .uses_dynamic_stack: false
    .vgpr_count:     4
    .vgpr_spill_count: 0
    .wavefront_size: 32
    .workgroup_processor_mode: 1
  - .args:
      - .address_space:  global
        .offset:         0
        .size:           8
        .value_kind:     global_buffer
      - .address_space:  global
        .offset:         8
        .size:           8
        .value_kind:     global_buffer
    .group_segment_fixed_size: 0
    .kernarg_segment_align: 8
    .kernarg_segment_size: 16
    .max_flat_workgroup_size: 1024
    .name:           _Z7crowdedPKfPf
    .private_segment_fixed_size: 236
    .sgpr_count:     4
    .sgpr_spill_count: 0
    .symbol:         _Z7crowdedPKfPf.kd
    .uniform_work_group_size: 1
    .uses_dynamic_stack: false
    .vgpr_count:     16
    .vgpr_spill_count: 155
    .wavefront_size: 32
    .workgroup_processor_mode: 1
amdhsa.target:   amdgcn-amd-amdhsa--gfx1201
amdhsa.version:
  - 1
  - 2
...

	.end_amdgpu_metadata
