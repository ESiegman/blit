	.file	0 "/w" "checks.hip" md5 0xb7b267d7b745f7a30ff32a77e7306631
	.amdgcn_target "amdgcn-amd-amdhsa--gfx90a"
	.amdhsa_code_object_version 6
	.text
	.protected	_Z6halvesPf ; -- Begin function _Z6halvesPf
	.globl	_Z6halvesPf
	.type	_Z6halvesPf,@function
_Z6halvesPf: ; @_Z6halvesPf
	.file	1 "." "threads.hpp" md5 0x55453f068ae9503a8b0e39d532a4822e
	.loc	1 10 108 prologue_end ; ./threads.hpp:10:108 @[ checks.hip:10:19 ]
	s_load_dwordx2 s[0:1], s[4:5], 0x0
	.loc	0 11 15 ; checks.hip:11:15
	v_lshlrev_b32_e32 v1, 2, v0
	s_waitcnt lgkmcnt(0)
	global_load_dword v4, v1, s[0:1]
	v_mov_b32_e32 v3, s1
	v_add_co_u32_e32 v2, vcc, s0, v1
	v_addc_co_u32_e32 v3, vcc, 0, v3, vcc
	.loc	0 12 11 ; checks.hip:12:11
	v_cmp_gt_u32_e32 vcc, 16, v0
	.loc	0 11 13 ; checks.hip:11:13
	s_waitcnt vmcnt(0)
	ds_write_b32 v1, v4
	.loc	0 12 11 ; checks.hip:12:11
	s_and_saveexec_b64 s[0:1], vcc
	s_cbranch_execz .LBB0_2
	.loc	1 15 5 ; ./threads.hpp:15:5 @[ checks.hip:13:9 ]
	buffer_wbl2
	s_waitcnt lgkmcnt(0)
	.loc	1 16 5 ; ./threads.hpp:16:5 @[ checks.hip:13:9 ]
	s_barrier
.LBB0_2:
	.loc	1 0 5 is_stmt 0 ; ./threads.hpp:0:5
	s_or_b64 exec, exec, s[0:1]
	.loc	0 14 22 is_stmt 1 ; checks.hip:14:22
	v_add_u32_e32 v0, 16, v0
	.loc	0 14 28 is_stmt 0 ; checks.hip:14:28
	v_and_b32_e32 v0, 63, v0
	.loc	0 14 14 ; checks.hip:14:14
	v_lshlrev_b32_e32 v0, 2, v0
	ds_read_b32 v0, v0
	.loc	0 14 12 ; checks.hip:14:12
	s_waitcnt lgkmcnt(0)
	global_store_dword v[2:3], v0, off
	.loc	0 15 1 is_stmt 1 ; checks.hip:15:1
	s_endpgm
	.section	.rodata,"a",@progbits
	.amdhsa_kernel _Z6halvesPf
		.amdhsa_group_segment_fixed_size 256
		.amdhsa_private_segment_fixed_size 0
		.amdhsa_kernarg_size 8
		.amdhsa_user_sgpr_count 6
		.amdhsa_user_sgpr_private_segment_buffer 1
		.amdhsa_user_sgpr_dispatch_ptr 0
		.amdhsa_user_sgpr_queue_ptr 0
		.amdhsa_user_sgpr_kernarg_segment_ptr 1
		.amdhsa_user_sgpr_dispatch_id 0
		.amdhsa_user_sgpr_flat_scratch_init 0
		.amdhsa_user_sgpr_kernarg_preload_length 0
		.amdhsa_user_sgpr_kernarg_preload_offset 0
		.amdhsa_user_sgpr_private_segment_size 0
		.amdhsa_uses_dynamic_stack 0
		.amdhsa_system_sgpr_private_segment_wavefront_offset 0
		.amdhsa_system_sgpr_workgroup_id_x 1
		.amdhsa_system_sgpr_workgroup_id_y 0
		.amdhsa_system_sgpr_workgroup_id_z 0
		.amdhsa_system_sgpr_workgroup_info 0
		.amdhsa_system_vgpr_workitem_id 0
		.amdhsa_next_free_vgpr 5
		.amdhsa_next_free_sgpr 6
		.amdhsa_accum_offset 8
		.amdhsa_reserve_vcc 1
		.amdhsa_reserve_flat_scratch 0
		.amdhsa_float_round_mode_32 0
		.amdhsa_float_round_mode_16_64 0
		.amdhsa_float_denorm_mode_32 3
		.amdhsa_float_denorm_mode_16_64 3
		.amdhsa_dx10_clamp 1
		.amdhsa_ieee_mode 1
		.amdhsa_fp16_overflow 0
		.amdhsa_tg_split 0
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
	.set _Z6halvesPf.numbered_sgpr, 6
	.set _Z6halvesPf.num_named_barrier, 0
	.set _Z6halvesPf.private_seg_size, 0
	.set _Z6halvesPf.uses_vcc, 1
	.set _Z6halvesPf.uses_flat_scratch, 0
	.set _Z6halvesPf.has_dyn_sized_stack, 0
	.set _Z6halvesPf.has_recursion, 0
	.set _Z6halvesPf.has_indirect_call, 0
	.section	.AMDGPU.csdata,"",@progbits
; Kernel info:
; codeLenInByte = 116
; TotalNumSgprs: 10
; NumVgprs: 5
; NumAgprs: 0
; TotalNumVgprs: 5
; ScratchSize: 0
; MemoryBound: 0
; FloatMode: 240
; IeeeMode: 1
; LDSByteSize: 256 bytes/workgroup (compile time only)
; SGPRBlocks: 1
; VGPRBlocks: 0
; NumSGPRsForWavesPerEU: 10
; NumVGPRsForWavesPerEU: 5
; AccumOffset: 8
; Occupancy: 8
; WaveLimiterHint : 0
; COMPUTE_PGM_RSRC2:SCRATCH_EN: 0
; COMPUTE_PGM_RSRC2:USER_SGPR: 6
; COMPUTE_PGM_RSRC2:TRAP_HANDLER: 0
; COMPUTE_PGM_RSRC2:TGID_X_EN: 1
; COMPUTE_PGM_RSRC2:TGID_Y_EN: 0
; COMPUTE_PGM_RSRC2:TGID_Z_EN: 0
; COMPUTE_PGM_RSRC2:TIDIG_COMP_CNT: 0
; COMPUTE_PGM_RSRC3_GFX90A:ACCUM_OFFSET: 1
; COMPUTE_PGM_RSRC3_GFX90A:TG_SPLIT: 0
	.text
	.protected	_Z6roundsPKiPf ; -- Begin function _Z6roundsPKiPf
	.globl	_Z6roundsPKiPf
	.type	_Z6roundsPKiPf,@function
_Z6roundsPKiPf: ; @_Z6roundsPKiPf
	.loc	1 10 108 prologue_end ; ./threads.hpp:10:108 @[ checks.hip:20:19 ]
	s_load_dwordx4 s[4:7], s[4:5], 0x0
	.loc	1 0 108 is_stmt 0 ; ./threads.hpp:0:108
	v_lshlrev_b32_e32 v6, 2, v0
	.loc	0 21 25 is_stmt 1 ; checks.hip:21:25
	s_waitcnt lgkmcnt(0)
	global_load_dword v1, v6, s[4:5]
	v_mov_b32_e32 v3, s7
	v_add_co_u32_e64 v2, s[0:1], s6, v6
	v_addc_co_u32_e64 v3, s[0:1], 0, v3, s[0:1]
	.loc	0 21 23 is_stmt 0 ; checks.hip:21:23
	s_waitcnt vmcnt(0)
	v_cmp_gt_i32_e32 vcc, 1, v1
 ; implicit-def: $vgpr1
	.loc	0 21 5 ; checks.hip:21:5
	s_and_saveexec_b64 s[0:1], vcc
	s_xor_b64 s[0:1], exec, s[0:1]
	s_cbranch_execz .LBB1_2
	.loc	0 26 25 is_stmt 1 ; checks.hip:26:25
	global_load_dword v1, v[2:3], off
 ; implicit-def: $vgpr6
 ; implicit-def: $vgpr0
.LBB1_2:
	.loc	0 0 25 is_stmt 0 ; checks.hip:0:25
	s_andn2_saveexec_b64 s[0:1], s[0:1]
	s_cbranch_execz .LBB1_6
	.loc	0 22 19 is_stmt 1 ; checks.hip:22:19
	global_load_dword v1, v[2:3], off
	v_add_u32_e32 v0, 1, v0
	.loc	0 0 19 is_stmt 0 ; checks.hip:0:19
	v_mov_b32_e32 v5, s5
	v_add_co_u32_e32 v4, vcc, s4, v6
	v_and_b32_e32 v0, 63, v0
	v_addc_co_u32_e32 v5, vcc, 0, v5, vcc
	v_lshlrev_b32_e32 v0, 2, v0
	s_mov_b32 s4, 0
	s_mov_b64 s[2:3], 0
.LBB1_4: ; =>This Inner Loop Header: Depth=1
	.loc	0 22 28 is_stmt 1 ; checks.hip:22:28
	v_cvt_f32_u32_e32 v7, s4
	.loc	0 21 35 ; checks.hip:21:35
	s_add_i32 s4, s4, 1
	.loc	0 22 26 ; checks.hip:22:26
	s_waitcnt vmcnt(0)
	v_add_f32_e32 v1, v1, v7
	.loc	0 22 17 is_stmt 0 ; checks.hip:22:17
	ds_write_b32 v6, v1
	.loc	1 15 5 is_stmt 1 ; ./threads.hpp:15:5 @[ checks.hip:23:9 ]
	buffer_wbl2
	s_waitcnt lgkmcnt(0)
	.loc	1 16 5 ; ./threads.hpp:16:5 @[ checks.hip:23:9 ]
	s_barrier
	.loc	0 21 25 ; checks.hip:21:25
	global_load_dword v7, v[4:5], off
	.loc	0 24 16 ; checks.hip:24:16
	global_load_dword v1, v[2:3], off
	.loc	0 24 19 is_stmt 0 ; checks.hip:24:19
	ds_read_b32 v8, v0
	.loc	0 21 23 is_stmt 1 ; checks.hip:21:23
	s_waitcnt vmcnt(1)
	v_cmp_ge_i32_e32 vcc, s4, v7
	.loc	0 24 16 ; checks.hip:24:16
	s_waitcnt vmcnt(0) lgkmcnt(0)
	v_add_f32_e32 v1, v8, v1
	.loc	0 21 5 ; checks.hip:21:5
	s_or_b64 s[2:3], vcc, s[2:3]
	.loc	0 24 16 ; checks.hip:24:16
	global_store_dword v[2:3], v1, off
	.loc	0 21 5 ; checks.hip:21:5
	s_andn2_b64 exec, exec, s[2:3]
	s_cbranch_execnz .LBB1_4
	.loc	0 0 5 is_stmt 0 ; checks.hip:0:5
	s_or_b64 exec, exec, s[2:3]
.LBB1_6:
	s_or_b64 exec, exec, s[0:1]
	.loc	1 27 39 is_stmt 1 ; ./threads.hpp:27:39 @[ checks.hip:26:19 ]
	s_waitcnt vmcnt(0)
	v_mul_f32_e32 v0, v1, v1
	.loc	1 27 51 is_stmt 0 ; ./threads.hpp:27:51 @[ checks.hip:26:19 ]
	v_fmac_f32_e32 v1, 0x3e800000, v0
	.loc	1 27 39 ; ./threads.hpp:27:39 @[ checks.hip:26:19 ]
	v_mul_f32_e32 v0, v1, v1
	.loc	1 27 51 ; ./threads.hpp:27:51 @[ checks.hip:26:19 ]
	v_fmac_f32_e32 v1, 0x3e800000, v0
	.loc	1 27 39 ; ./threads.hpp:27:39 @[ checks.hip:26:19 ]
	v_mul_f32_e32 v0, v1, v1
	.loc	1 27 51 ; ./threads.hpp:27:51 @[ checks.hip:26:19 ]
	v_fmac_f32_e32 v1, 0x3e800000, v0
	.loc	1 27 39 ; ./threads.hpp:27:39 @[ checks.hip:26:19 ]
	v_mul_f32_e32 v0, v1, v1
	.loc	1 27 51 ; ./threads.hpp:27:51 @[ checks.hip:26:19 ]
	v_fmac_f32_e32 v1, 0x3e800000, v0
	.loc	1 27 39 ; ./threads.hpp:27:39 @[ checks.hip:26:19 ]
	v_mul_f32_e32 v0, v1, v1
	.loc	1 27 51 ; ./threads.hpp:27:51 @[ checks.hip:26:19 ]
	v_fmac_f32_e32 v1, 0x3e800000, v0
	.loc	1 27 39 ; ./threads.hpp:27:39 @[ checks.hip:26:19 ]
	v_mul_f32_e32 v0, v1, v1
	.loc	1 27 51 ; ./threads.hpp:27:51 @[ checks.hip:26:19 ]
	v_fmac_f32_e32 v1, 0x3e800000, v0
	.loc	1 27 39 ; ./threads.hpp:27:39 @[ checks.hip:26:19 ]
	v_mul_f32_e32 v0, v1, v1
	.loc	1 27 51 ; ./threads.hpp:27:51 @[ checks.hip:26:19 ]
	v_fmac_f32_e32 v1, 0x3e800000, v0
	.loc	1 27 39 ; ./threads.hpp:27:39 @[ checks.hip:26:19 ]
	v_mul_f32_e32 v0, v1, v1
	.loc	1 27 51 ; ./threads.hpp:27:51 @[ checks.hip:26:19 ]
	v_fmac_f32_e32 v1, 0x3e800000, v0
	.loc	1 27 39 ; ./threads.hpp:27:39 @[ checks.hip:26:19 ]
	v_mul_f32_e32 v0, v1, v1
	.loc	1 27 51 ; ./threads.hpp:27:51 @[ checks.hip:26:19 ]
	v_fmac_f32_e32 v1, 0x3e800000, v0
	.loc	0 26 17 is_stmt 1 ; checks.hip:26:17
	global_store_dword v[2:3], v1, off offset:256
	.loc	0 27 1 ; checks.hip:27:1
	s_endpgm
	.section	.rodata,"a",@progbits
	.amdhsa_kernel _Z6roundsPKiPf
		.amdhsa_group_segment_fixed_size 256
		.amdhsa_private_segment_fixed_size 0
		.amdhsa_kernarg_size 16
		.amdhsa_user_sgpr_count 6
		.amdhsa_user_sgpr_private_segment_buffer 1
		.amdhsa_user_sgpr_dispatch_ptr 0
		.amdhsa_user_sgpr_queue_ptr 0
		.amdhsa_user_sgpr_kernarg_segment_ptr 1
		.amdhsa_user_sgpr_dispatch_id 0
		.amdhsa_user_sgpr_flat_scratch_init 0
		.amdhsa_user_sgpr_kernarg_preload_length 0
		.amdhsa_user_sgpr_kernarg_preload_offset 0
		.amdhsa_user_sgpr_private_segment_size 0
		.amdhsa_uses_dynamic_stack 0
		.amdhsa_system_sgpr_private_segment_wavefront_offset 0
		.amdhsa_system_sgpr_workgroup_id_x 1
		.amdhsa_system_sgpr_workgroup_id_y 0
		.amdhsa_system_sgpr_workgroup_id_z 0
		.amdhsa_system_sgpr_workgroup_info 0
		.amdhsa_system_vgpr_workitem_id 0
		.amdhsa_next_free_vgpr 9
		.amdhsa_next_free_sgpr 8
		.amdhsa_accum_offset 12
		.amdhsa_reserve_vcc 1
		.amdhsa_reserve_flat_scratch 0
		.amdhsa_float_round_mode_32 0
		.amdhsa_float_round_mode_16_64 0
		.amdhsa_float_denorm_mode_32 3
		.amdhsa_float_denorm_mode_16_64 3
		.amdhsa_dx10_clamp 1
		.amdhsa_ieee_mode 1
		.amdhsa_fp16_overflow 0
		.amdhsa_tg_split 0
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
	.set _Z6roundsPKiPf.numbered_sgpr, 8
	.set _Z6roundsPKiPf.num_named_barrier, 0
	.set _Z6roundsPKiPf.private_seg_size, 0
	.set _Z6roundsPKiPf.uses_vcc, 1
	.set _Z6roundsPKiPf.uses_flat_scratch, 0
	.set _Z6roundsPKiPf.has_dyn_sized_stack, 0
	.set _Z6roundsPKiPf.has_recursion, 0
	.set _Z6roundsPKiPf.has_indirect_call, 0
	.section	.AMDGPU.csdata,"",@progbits
; Kernel info:
; codeLenInByte = 352
; TotalNumSgprs: 12
; NumVgprs: 9
; NumAgprs: 0
; TotalNumVgprs: 9
; ScratchSize: 0
; MemoryBound: 0
; FloatMode: 240
; IeeeMode: 1
; LDSByteSize: 256 bytes/workgroup (compile time only)
; SGPRBlocks: 1
; VGPRBlocks: 1
; NumSGPRsForWavesPerEU: 12
; NumVGPRsForWavesPerEU: 9
; AccumOffset: 12
; Occupancy: 8
; WaveLimiterHint : 0
; COMPUTE_PGM_RSRC2:SCRATCH_EN: 0
; COMPUTE_PGM_RSRC2:USER_SGPR: 6
; COMPUTE_PGM_RSRC2:TRAP_HANDLER: 0
; COMPUTE_PGM_RSRC2:TGID_X_EN: 1
; COMPUTE_PGM_RSRC2:TGID_Y_EN: 0
; COMPUTE_PGM_RSRC2:TGID_Z_EN: 0
; COMPUTE_PGM_RSRC2:TIDIG_COMP_CNT: 0
; COMPUTE_PGM_RSRC3_GFX90A:ACCUM_OFFSET: 2
; COMPUTE_PGM_RSRC3_GFX90A:TG_SPLIT: 0
	.text
	.protected	_Z5earlyPKfPf ; -- Begin function _Z5earlyPKfPf
	.globl	_Z5earlyPKfPf
	.type	_Z5earlyPKfPf,@function
_Z5earlyPKfPf: ; @_Z5earlyPKfPf
	.loc	1 10 108 prologue_end ; ./threads.hpp:10:108 @[ checks.hip:32:19 ]
	s_load_dwordx4 s[0:3], s[4:5], 0x0
	.loc	0 33 9 ; checks.hip:33:9
	v_lshlrev_b32_e32 v1, 2, v0
	s_waitcnt lgkmcnt(0)
	global_load_dword v1, v1, s[0:1]
	.loc	0 33 15 is_stmt 0 ; checks.hip:33:15
	s_waitcnt vmcnt(0)
	v_cmp_ngt_f32_e32 vcc, 0, v1
	s_and_saveexec_b64 s[0:1], vcc
	s_cbranch_execz .LBB2_2
	.loc	0 35 5 is_stmt 1 ; checks.hip:35:5
	v_lshlrev_b32_e32 v2, 2, v0
	.loc	0 37 22 ; checks.hip:37:22
	v_add_u32_e32 v0, 1, v0
	.loc	0 37 27 is_stmt 0 ; checks.hip:37:27
	v_and_b32_e32 v0, 63, v0
	.loc	0 37 14 ; checks.hip:37:14
	v_lshlrev_b32_e32 v0, 2, v0
	.loc	0 35 13 is_stmt 1 ; checks.hip:35:13
	ds_write_b32 v2, v1
	.loc	1 15 5 ; ./threads.hpp:15:5 @[ checks.hip:36:5 ]
	buffer_wbl2
	s_waitcnt lgkmcnt(0)
	.loc	1 16 5 ; ./threads.hpp:16:5 @[ checks.hip:36:5 ]
	s_barrier
	.loc	0 37 14 ; checks.hip:37:14
	ds_read_b32 v0, v0
	.loc	0 37 12 is_stmt 0 ; checks.hip:37:12
	s_waitcnt lgkmcnt(0)
	global_store_dword v2, v0, s[2:3]
.LBB2_2:
	.loc	0 38 1 is_stmt 1 ; checks.hip:38:1
	s_endpgm
	.section	.rodata,"a",@progbits
	.amdhsa_kernel _Z5earlyPKfPf
		.amdhsa_group_segment_fixed_size 256
		.amdhsa_private_segment_fixed_size 0
		.amdhsa_kernarg_size 16
		.amdhsa_user_sgpr_count 6
		.amdhsa_user_sgpr_private_segment_buffer 1
		.amdhsa_user_sgpr_dispatch_ptr 0
		.amdhsa_user_sgpr_queue_ptr 0
		.amdhsa_user_sgpr_kernarg_segment_ptr 1
		.amdhsa_user_sgpr_dispatch_id 0
		.amdhsa_user_sgpr_flat_scratch_init 0
		.amdhsa_user_sgpr_kernarg_preload_length 0
		.amdhsa_user_sgpr_kernarg_preload_offset 0
		.amdhsa_user_sgpr_private_segment_size 0
		.amdhsa_uses_dynamic_stack 0
		.amdhsa_system_sgpr_private_segment_wavefront_offset 0
		.amdhsa_system_sgpr_workgroup_id_x 1
		.amdhsa_system_sgpr_workgroup_id_y 0
		.amdhsa_system_sgpr_workgroup_id_z 0
		.amdhsa_system_sgpr_workgroup_info 0
		.amdhsa_system_vgpr_workitem_id 0
		.amdhsa_next_free_vgpr 3
		.amdhsa_next_free_sgpr 6
		.amdhsa_accum_offset 4
		.amdhsa_reserve_vcc 1
		.amdhsa_reserve_flat_scratch 0
		.amdhsa_float_round_mode_32 0
		.amdhsa_float_round_mode_16_64 0
		.amdhsa_float_denorm_mode_32 3
		.amdhsa_float_denorm_mode_16_64 3
		.amdhsa_dx10_clamp 1
		.amdhsa_ieee_mode 1
		.amdhsa_fp16_overflow 0
		.amdhsa_tg_split 0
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
	.set _Z5earlyPKfPf.numbered_sgpr, 6
	.set _Z5earlyPKfPf.num_named_barrier, 0
	.set _Z5earlyPKfPf.private_seg_size, 0
	.set _Z5earlyPKfPf.uses_vcc, 1
	.set _Z5earlyPKfPf.uses_flat_scratch, 0
	.set _Z5earlyPKfPf.has_dyn_sized_stack, 0
	.set _Z5earlyPKfPf.has_recursion, 0
	.set _Z5earlyPKfPf.has_indirect_call, 0
	.section	.AMDGPU.csdata,"",@progbits
; Kernel info:
; codeLenInByte = 104
; TotalNumSgprs: 10
; NumVgprs: 3
; NumAgprs: 0
; TotalNumVgprs: 3
; ScratchSize: 0
; MemoryBound: 0
; FloatMode: 240
; IeeeMode: 1
; LDSByteSize: 256 bytes/workgroup (compile time only)
; SGPRBlocks: 1
; VGPRBlocks: 0
; NumSGPRsForWavesPerEU: 10
; NumVGPRsForWavesPerEU: 3
; AccumOffset: 4
; Occupancy: 8
; WaveLimiterHint : 0
; COMPUTE_PGM_RSRC2:SCRATCH_EN: 0
; COMPUTE_PGM_RSRC2:USER_SGPR: 6
; COMPUTE_PGM_RSRC2:TRAP_HANDLER: 0
; COMPUTE_PGM_RSRC2:TGID_X_EN: 1
; COMPUTE_PGM_RSRC2:TGID_Y_EN: 0
; COMPUTE_PGM_RSRC2:TGID_Z_EN: 0
; COMPUTE_PGM_RSRC2:TIDIG_COMP_CNT: 0
; COMPUTE_PGM_RSRC3_GFX90A:ACCUM_OFFSET: 0
; COMPUTE_PGM_RSRC3_GFX90A:TG_SPLIT: 0
	.text
	.protected	_Z5apartPf ; -- Begin function _Z5apartPf
	.globl	_Z5apartPf
	.type	_Z5apartPf,@function
_Z5apartPf: ; @_Z5apartPf
	.loc	1 10 108 prologue_end ; ./threads.hpp:10:108 @[ checks.hip:42:19 ]
	s_load_dwordx2 s[0:1], s[4:5], 0x0
	.loc	0 0 0 is_stmt 0 ; checks.hip:0
	v_lshlrev_b32_e32 v1, 2, v0
	.loc	0 43 9 is_stmt 1 ; checks.hip:43:9
	v_and_b32_e32 v0, 1, v0
	v_cmp_eq_u32_e32 vcc, 1, v0
	.loc	0 0 0 is_stmt 0 ; checks.hip:0
	s_waitcnt lgkmcnt(0)
	global_load_dword v5, v1, s[0:1]
	v_mov_b32_e32 v2, s1
	v_add_co_u32_e64 v0, s[0:1], s0, v1
	v_addc_co_u32_e64 v1, s[0:1], 0, v2, s[0:1]
	.loc	0 43 9 ; checks.hip:43:9
	s_and_saveexec_b64 s[0:1], vcc
	s_xor_b64 s[0:1], exec, s[0:1]
	s_cbranch_execz .LBB3_2
	.loc	0 44 14 is_stmt 1 ; checks.hip:44:14
	s_waitcnt vmcnt(0)
	v_add_f32_e32 v2, v5, v5
	global_store_dword v[0:1], v2, off
	.loc	1 15 5 ; ./threads.hpp:15:5 @[ checks.hip:45:9 ]
	buffer_wbl2
	s_waitcnt vmcnt(0)
	.loc	1 16 5 ; ./threads.hpp:16:5 @[ checks.hip:45:9 ]
	s_barrier
 ; implicit-def: $vgpr5
.LBB3_2:
	.loc	1 0 5 is_stmt 0 ; ./threads.hpp:0:5
	s_or_saveexec_b64 s[0:1], s[0:1]
	v_mov_b32_e32 v2, 0x100
	v_mov_b32_e32 v4, 1.0
	v_mov_b32_e32 v3, 0
	v_mov_b32_e32 v6, 1.0
	s_xor_b64 exec, exec, s[0:1]
	s_cbranch_execz .LBB3_4
	.loc	0 48 14 is_stmt 1 ; checks.hip:48:14
	s_waitcnt vmcnt(0)
	v_add_f32_e32 v2, 0x40e00000, v5
	global_store_dword v[0:1], v2, off
	.loc	1 15 5 ; ./threads.hpp:15:5 @[ checks.hip:49:9 ]
	buffer_wbl2
	s_waitcnt vmcnt(0)
	.loc	1 16 5 ; ./threads.hpp:16:5 @[ checks.hip:49:9 ]
	s_barrier
	.loc	0 50 21 ; checks.hip:50:21
	global_load_dword v6, v[0:1], off
	v_mov_b32_e32 v2, 0x18c
	v_mov_b32_e32 v3, 0
.LBB3_4:
	.loc	0 0 21 is_stmt 0 ; checks.hip:0:21
	s_or_b64 exec, exec, s[0:1]
	v_add_co_u32_e32 v2, vcc, v0, v2
	v_addc_co_u32_e32 v3, vcc, v1, v3, vcc
	s_waitcnt vmcnt(0)
	global_store_dword v[2:3], v6, off
	.loc	0 52 16 is_stmt 1 ; checks.hip:52:16
	global_store_dword v[0:1], v4, off offset:2000
	.loc	0 53 1 ; checks.hip:53:1
	s_endpgm
	.section	.rodata,"a",@progbits
	.amdhsa_kernel _Z5apartPf
		.amdhsa_group_segment_fixed_size 0
		.amdhsa_private_segment_fixed_size 0
		.amdhsa_kernarg_size 8
		.amdhsa_user_sgpr_count 6
		.amdhsa_user_sgpr_private_segment_buffer 1
		.amdhsa_user_sgpr_dispatch_ptr 0
		.amdhsa_user_sgpr_queue_ptr 0
		.amdhsa_user_sgpr_kernarg_segment_ptr 1
		.amdhsa_user_sgpr_dispatch_id 0
		.amdhsa_user_sgpr_flat_scratch_init 0
		.amdhsa_user_sgpr_kernarg_preload_length 0
		.amdhsa_user_sgpr_kernarg_preload_offset 0
		.amdhsa_user_sgpr_private_segment_size 0
		.amdhsa_uses_dynamic_stack 0
		.amdhsa_system_sgpr_private_segment_wavefront_offset 0
		.amdhsa_system_sgpr_workgroup_id_x 1
		.amdhsa_system_sgpr_workgroup_id_y 0
		.amdhsa_system_sgpr_workgroup_id_z 0
		.amdhsa_system_sgpr_workgroup_info 0
		.amdhsa_system_vgpr_workitem_id 0
		.amdhsa_next_free_vgpr 7
		.amdhsa_next_free_sgpr 6
		.amdhsa_accum_offset 8
		.amdhsa_reserve_vcc 1
		.amdhsa_reserve_flat_scratch 0
		.amdhsa_float_round_mode_32 0
		.amdhsa_float_round_mode_16_64 0
		.amdhsa_float_denorm_mode_32 3
		.amdhsa_float_denorm_mode_16_64 3
		.amdhsa_dx10_clamp 1
		.amdhsa_ieee_mode 1
		.amdhsa_fp16_overflow 0
		.amdhsa_tg_split 0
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
	.set _Z5apartPf.numbered_sgpr, 6
	.set _Z5apartPf.num_named_barrier, 0
	.set _Z5apartPf.private_seg_size, 0
	.set _Z5apartPf.uses_vcc, 1
	.set _Z5apartPf.uses_flat_scratch, 0
	.set _Z5apartPf.has_dyn_sized_stack, 0
	.set _Z5apartPf.has_recursion, 0
	.set _Z5apartPf.has_indirect_call, 0
	.section	.AMDGPU.csdata,"",@progbits
; Kernel info:
; codeLenInByte = 220
; TotalNumSgprs: 10
; NumVgprs: 7
; NumAgprs: 0
; TotalNumVgprs: 7
; ScratchSize: 0
; MemoryBound: 0
; FloatMode: 240
; IeeeMode: 1
; LDSByteSize: 0 bytes/workgroup (compile time only)
; SGPRBlocks: 1
; VGPRBlocks: 0
; NumSGPRsForWavesPerEU: 10
; NumVGPRsForWavesPerEU: 7
; AccumOffset: 8
; Occupancy: 8
; WaveLimiterHint : 0
; COMPUTE_PGM_RSRC2:SCRATCH_EN: 0
; COMPUTE_PGM_RSRC2:USER_SGPR: 6
; COMPUTE_PGM_RSRC2:TRAP_HANDLER: 0
; COMPUTE_PGM_RSRC2:TGID_X_EN: 1
; COMPUTE_PGM_RSRC2:TGID_Y_EN: 0
; COMPUTE_PGM_RSRC2:TGID_Z_EN: 0
; COMPUTE_PGM_RSRC2:TIDIG_COMP_CNT: 0
; COMPUTE_PGM_RSRC3_GFX90A:ACCUM_OFFSET: 1
; COMPUTE_PGM_RSRC3_GFX90A:TG_SPLIT: 0
	.text
	.protected	_Z5casesPi ; -- Begin function _Z5casesPi
	.globl	_Z5casesPi
	.type	_Z5casesPi,@function
_Z5casesPi: ; @_Z5casesPi
	.loc	1 10 108 prologue_end ; ./threads.hpp:10:108 @[ checks.hip:57:19 ]
	s_load_dwordx2 s[0:1], s[4:5], 0x0
	.loc	0 58 13 ; checks.hip:58:13
	v_lshlrev_b32_e32 v0, 2, v0
	s_waitcnt lgkmcnt(0)
	global_load_dword v2, v0, s[0:1]
	v_mov_b32_e32 v1, s1
	v_add_co_u32_e32 v0, vcc, s0, v0
	v_addc_co_u32_e32 v1, vcc, 0, v1, vcc
	.loc	0 58 18 is_stmt 0 ; checks.hip:58:18
	s_waitcnt vmcnt(0)
	v_and_b32_e32 v3, 7, v2
	v_cmp_lt_i32_e32 vcc, 3, v3
	s_and_saveexec_b64 s[0:1], vcc
	s_xor_b64 s[0:1], exec, s[0:1]
	s_cbranch_execz .LBB4_12
	.loc	0 0 18 ; checks.hip:0:18
	v_cmp_lt_i32_e32 vcc, 5, v3
	s_and_saveexec_b64 s[2:3], vcc
	s_xor_b64 s[2:3], exec, s[2:3]
	s_cbranch_execz .LBB4_5
	v_cmp_gt_i32_e32 vcc, 7, v3
	s_and_saveexec_b64 s[4:5], vcc
	s_cbranch_execz .LBB4_4
	v_mov_b32_e32 v2, 3
	.loc	0 65 22 is_stmt 1 ; checks.hip:65:22
	global_store_dword v[0:1], v2, off
.LBB4_4:
	.loc	0 0 22 is_stmt 0 ; checks.hip:0:22
	s_or_b64 exec, exec, s[4:5]
 ; implicit-def: $vgpr2
 ; implicit-def: $vgpr3
.LBB4_5:
	s_andn2_saveexec_b64 s[2:3], s[2:3]
	s_cbranch_execz .LBB4_11
	v_cmp_lt_i32_e32 vcc, 4, v3
	s_and_saveexec_b64 s[4:5], vcc
	s_xor_b64 s[4:5], exec, s[4:5]
	s_cbranch_execz .LBB4_8
	.loc	0 64 33 is_stmt 1 ; checks.hip:64:33
	v_mul_lo_u32 v2, v2, v2
	.loc	0 64 26 is_stmt 0 ; checks.hip:64:26
	global_store_dword v[0:1], v2, off offset:12
 ; implicit-def: $vgpr2
.LBB4_8:
	.loc	0 0 26 ; checks.hip:0:26
	s_andn2_saveexec_b64 s[4:5], s[4:5]
	s_cbranch_execz .LBB4_10
	s_mov_b32 s6, 0x3531dec1
	.loc	0 63 22 is_stmt 1 ; checks.hip:63:22
	v_mul_hi_i32 v3, v2, s6
	v_lshrrev_b32_e32 v4, 31, v3
	v_ashrrev_i32_e32 v3, 4, v3
	v_add_u32_e32 v3, v3, v4
	s_movk_i32 s6, 0x4d
	v_mul_lo_u32 v3, v3, s6
	v_sub_u32_e32 v2, v2, v3
	global_store_dword v[0:1], v2, off
.LBB4_10:
	.loc	0 0 22 is_stmt 0 ; checks.hip:0:22
	s_or_b64 exec, exec, s[4:5]
.LBB4_11:
	s_or_b64 exec, exec, s[2:3]
 ; implicit-def: $vgpr3
 ; implicit-def: $vgpr2
.LBB4_12:
	s_andn2_saveexec_b64 s[0:1], s[0:1]
	s_cbranch_execz .LBB4_26
	v_cmp_lt_i32_e32 vcc, 1, v3
	s_and_saveexec_b64 s[2:3], vcc
	s_xor_b64 s[2:3], exec, s[2:3]
	s_cbranch_execz .LBB4_19
	v_cmp_lt_i32_e32 vcc, 2, v3
	s_and_saveexec_b64 s[4:5], vcc
	s_xor_b64 s[4:5], exec, s[4:5]
	s_cbranch_execz .LBB4_16
	.loc	1 15 5 is_stmt 1 ; ./threads.hpp:15:5 @[ checks.hip:62:17 ]
	buffer_wbl2
	s_waitcnt vmcnt(0)
	.loc	1 16 5 ; ./threads.hpp:16:5 @[ checks.hip:62:17 ]
	s_barrier
 ; implicit-def: $vgpr2
.LBB4_16:
	.loc	1 0 5 is_stmt 0 ; ./threads.hpp:0:5
	s_andn2_saveexec_b64 s[4:5], s[4:5]
	s_cbranch_execz .LBB4_18
	.loc	0 61 26 is_stmt 1 ; checks.hip:61:26
	global_load_dword v3, v[0:1], off offset:8
	v_sub_u32_e32 v4, 0, v2
	v_max_i32_e32 v4, v4, v2
	v_cvt_f32_u32_e32 v5, v4
	v_sub_u32_e32 v6, 0, v4
	v_rcp_iflag_f32_e32 v5, v5
	v_mul_f32_e32 v5, 0x4f7ffffe, v5
	v_cvt_u32_f32_e32 v5, v5
	v_mul_lo_u32 v6, v6, v5
	v_mul_hi_u32 v6, v5, v6
	v_add_u32_e32 v5, v5, v6
	s_waitcnt vmcnt(0)
	v_sub_u32_e32 v6, 0, v3
	v_xor_b32_e32 v2, v3, v2
	v_max_i32_e32 v3, v6, v3
	v_mul_hi_u32 v5, v3, v5
	v_mul_lo_u32 v6, v5, v4
	v_sub_u32_e32 v3, v3, v6
	v_add_u32_e32 v7, 1, v5
	v_cmp_ge_u32_e32 vcc, v3, v4
	v_sub_u32_e32 v6, v3, v4
	v_cndmask_b32_e32 v5, v5, v7, vcc
	v_cndmask_b32_e32 v3, v3, v6, vcc
	v_add_u32_e32 v6, 1, v5
	v_cmp_ge_u32_e32 vcc, v3, v4
	v_ashrrev_i32_e32 v2, 31, v2
	v_cndmask_b32_e32 v3, v5, v6, vcc
	v_xor_b32_e32 v3, v3, v2
	v_sub_u32_e32 v2, v3, v2
	global_store_dword v[0:1], v2, off offset:8
.LBB4_18:
	.loc	0 0 26 is_stmt 0 ; checks.hip:0:26
	s_or_b64 exec, exec, s[4:5]
 ; implicit-def: $vgpr3
.LBB4_19:
	s_andn2_saveexec_b64 s[2:3], s[2:3]
	s_cbranch_execz .LBB4_25
	v_cmp_ne_u32_e32 vcc, 1, v3
	s_and_saveexec_b64 s[4:5], vcc
	s_xor_b64 s[4:5], exec, s[4:5]
	s_cbranch_execz .LBB4_22
	v_mov_b32_e32 v2, 1
	.loc	0 59 22 is_stmt 1 ; checks.hip:59:22
	global_store_dword v[0:1], v2, off
.LBB4_22:
	.loc	0 0 22 is_stmt 0 ; checks.hip:0:22
	s_andn2_saveexec_b64 s[4:5], s[4:5]
	s_cbranch_execz .LBB4_24
	.loc	0 60 26 is_stmt 1 ; checks.hip:60:26
	global_load_dword v2, v[0:1], off offset:36
	s_waitcnt vmcnt(0)
	v_lshl_add_u32 v2, v2, 2, v2
	global_store_dword v[0:1], v2, off offset:36
.LBB4_24:
	.loc	0 0 26 is_stmt 0 ; checks.hip:0:26
	s_or_b64 exec, exec, s[4:5]
.LBB4_25:
	s_or_b64 exec, exec, s[2:3]
.LBB4_26:
	s_or_b64 exec, exec, s[0:1]
	v_mov_b32_e32 v2, 4
	.loc	0 67 15 is_stmt 1 ; checks.hip:67:15
	global_store_dword v[0:1], v2, off offset:396
	.loc	0 68 1 ; checks.hip:68:1
	s_endpgm
	.section	.rodata,"a",@progbits
	.amdhsa_kernel _Z5casesPi
		.amdhsa_group_segment_fixed_size 0
		.amdhsa_private_segment_fixed_size 0
		.amdhsa_kernarg_size 8
		.amdhsa_user_sgpr_count 6
		.amdhsa_user_sgpr_private_segment_buffer 1
		.amdhsa_user_sgpr_dispatch_ptr 0
		.amdhsa_user_sgpr_queue_ptr 0
		.amdhsa_user_sgpr_kernarg_segment_ptr 1
		.amdhsa_user_sgpr_dispatch_id 0
		.amdhsa_user_sgpr_flat_scratch_init 0
		.amdhsa_user_sgpr_kernarg_preload_length 0
		.amdhsa_user_sgpr_kernarg_preload_offset 0
		.amdhsa_user_sgpr_private_segment_size 0
		.amdhsa_uses_dynamic_stack 0
		.amdhsa_system_sgpr_private_segment_wavefront_offset 0
		.amdhsa_system_sgpr_workgroup_id_x 1
		.amdhsa_system_sgpr_workgroup_id_y 0
		.amdhsa_system_sgpr_workgroup_id_z 0
		.amdhsa_system_sgpr_workgroup_info 0
		.amdhsa_system_vgpr_workitem_id 0
		.amdhsa_next_free_vgpr 8
		.amdhsa_next_free_sgpr 7
		.amdhsa_accum_offset 8
		.amdhsa_reserve_vcc 1
		.amdhsa_reserve_flat_scratch 0
		.amdhsa_float_round_mode_32 0
		.amdhsa_float_round_mode_16_64 0
		.amdhsa_float_denorm_mode_32 3
		.amdhsa_float_denorm_mode_16_64 3
		.amdhsa_dx10_clamp 1
		.amdhsa_ieee_mode 1
		.amdhsa_fp16_overflow 0
		.amdhsa_tg_split 0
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
	.set _Z5casesPi.num_vgpr, 8
	.set _Z5casesPi.num_agpr, 0
	.set _Z5casesPi.numbered_sgpr, 7
	.set _Z5casesPi.num_named_barrier, 0
	.set _Z5casesPi.private_seg_size, 0
	.set _Z5casesPi.uses_vcc, 1
	.set _Z5casesPi.uses_flat_scratch, 0
	.set _Z5casesPi.has_dyn_sized_stack, 0
	.set _Z5casesPi.has_recursion, 0
	.set _Z5casesPi.has_indirect_call, 0
	.section	.AMDGPU.csdata,"",@progbits
; Kernel info:
; codeLenInByte = 528
; TotalNumSgprs: 11
; NumVgprs: 8
; NumAgprs: 0
; TotalNumVgprs: 8
; ScratchSize: 0
; MemoryBound: 0
; FloatMode: 240
; IeeeMode: 1
; LDSByteSize: 0 bytes/workgroup (compile time only)
; SGPRBlocks: 1
; VGPRBlocks: 0
; NumSGPRsForWavesPerEU: 11
; NumVGPRsForWavesPerEU: 8
; AccumOffset: 8
; Occupancy: 8
; WaveLimiterHint : 0
; COMPUTE_PGM_RSRC2:SCRATCH_EN: 0
; COMPUTE_PGM_RSRC2:USER_SGPR: 6
; COMPUTE_PGM_RSRC2:TRAP_HANDLER: 0
; COMPUTE_PGM_RSRC2:TGID_X_EN: 1
; COMPUTE_PGM_RSRC2:TGID_Y_EN: 0
; COMPUTE_PGM_RSRC2:TGID_Z_EN: 0
; COMPUTE_PGM_RSRC2:TIDIG_COMP_CNT: 0
; COMPUTE_PGM_RSRC3_GFX90A:ACCUM_OFFSET: 1
; COMPUTE_PGM_RSRC3_GFX90A:TG_SPLIT: 0
	.text
	.protected	_Z7by_warpPKfPf ; -- Begin function _Z7by_warpPKfPf
	.globl	_Z7by_warpPKfPf
	.type	_Z7by_warpPKfPf,@function
_Z7by_warpPKfPf: ; @_Z7by_warpPKfPf
	.loc	1 10 108 prologue_end ; ./threads.hpp:10:108 @[ checks.hip:72:19 ]
	s_load_dwordx4 s[0:3], s[4:5], 0x0
	.loc	0 73 18 ; checks.hip:73:18
	v_lshlrev_b32_e32 v2, 2, v0
	v_lshlrev_b32_e32 v0, 2, v0
	s_waitcnt lgkmcnt(0)
	global_load_dword v1, v2, s[0:1]
	.loc	1 18 66 ; ./threads.hpp:18:66 @[ checks.hip:73:9 ]
	s_waitcnt vmcnt(0)
	v_cmp_lt_f32_e32 vcc, 1.0, v1
	.loc	0 73 9 ; checks.hip:73:9
	s_cbranch_vccz .LBB5_2
	.loc	1 27 39 ; ./threads.hpp:27:39 @[ checks.hip:74:18 ]
	v_mul_f32_e32 v4, v1, v1
	.loc	1 27 51 is_stmt 0 ; ./threads.hpp:27:51 @[ checks.hip:74:18 ]
	v_fmac_f32_e32 v1, 0x3e800000, v4
	.loc	1 27 39 ; ./threads.hpp:27:39 @[ checks.hip:74:18 ]
	v_mul_f32_e32 v4, v1, v1
	.loc	1 27 51 ; ./threads.hpp:27:51 @[ checks.hip:74:18 ]
	v_fmac_f32_e32 v1, 0x3e800000, v4
	.loc	1 27 39 ; ./threads.hpp:27:39 @[ checks.hip:74:18 ]
	v_mul_f32_e32 v4, v1, v1
	.loc	1 27 51 ; ./threads.hpp:27:51 @[ checks.hip:74:18 ]
	v_fmac_f32_e32 v1, 0x3e800000, v4
	.loc	1 27 39 ; ./threads.hpp:27:39 @[ checks.hip:74:18 ]
	v_mul_f32_e32 v4, v1, v1
	.loc	1 27 51 ; ./threads.hpp:27:51 @[ checks.hip:74:18 ]
	v_fmac_f32_e32 v1, 0x3e800000, v4
	.loc	1 27 39 ; ./threads.hpp:27:39 @[ checks.hip:74:18 ]
	v_mul_f32_e32 v4, v1, v1
	.loc	1 27 51 ; ./threads.hpp:27:51 @[ checks.hip:74:18 ]
	v_fmac_f32_e32 v1, 0x3e800000, v4
	.loc	1 27 39 ; ./threads.hpp:27:39 @[ checks.hip:74:18 ]
	v_mul_f32_e32 v4, v1, v1
	.loc	1 27 51 ; ./threads.hpp:27:51 @[ checks.hip:74:18 ]
	v_fmac_f32_e32 v1, 0x3e800000, v4
	.loc	1 27 39 ; ./threads.hpp:27:39 @[ checks.hip:74:18 ]
	v_mul_f32_e32 v4, v1, v1
	.loc	1 27 51 ; ./threads.hpp:27:51 @[ checks.hip:74:18 ]
	v_fmac_f32_e32 v1, 0x3e800000, v4
	.loc	1 27 39 ; ./threads.hpp:27:39 @[ checks.hip:74:18 ]
	v_mul_f32_e32 v4, v1, v1
	.loc	1 27 51 ; ./threads.hpp:27:51 @[ checks.hip:74:18 ]
	v_fmac_f32_e32 v1, 0x3e800000, v4
	.loc	0 0 0 ; checks.hip:0
	v_mov_b32_e32 v3, s1
	v_add_co_u32_e32 v2, vcc, s0, v2
	.loc	1 27 39 ; ./threads.hpp:27:39 @[ checks.hip:74:18 ]
	v_mul_f32_e32 v4, v1, v1
	.loc	0 0 0 ; checks.hip:0
	v_addc_co_u32_e32 v3, vcc, 0, v3, vcc
	.loc	1 27 51 ; ./threads.hpp:27:51 @[ checks.hip:74:18 ]
	v_fmac_f32_e32 v1, 0x3e800000, v4
	.loc	0 74 16 is_stmt 1 ; checks.hip:74:16
	global_store_dword v0, v1, s[2:3]
	.loc	1 15 5 ; ./threads.hpp:15:5 @[ checks.hip:75:9 ]
	buffer_wbl2
	s_waitcnt vmcnt(0)
	.loc	1 16 5 ; ./threads.hpp:16:5 @[ checks.hip:75:9 ]
	s_barrier
	.loc	0 76 28 ; checks.hip:76:28
	global_load_dword v1, v[2:3], off offset:4
	.loc	1 27 39 ; ./threads.hpp:27:39 @[ checks.hip:76:22 ]
	s_waitcnt vmcnt(0)
	v_mul_f32_e32 v2, v1, v1
	.loc	1 27 51 is_stmt 0 ; ./threads.hpp:27:51 @[ checks.hip:76:22 ]
	v_fmac_f32_e32 v1, 0x3e800000, v2
	.loc	1 27 39 ; ./threads.hpp:27:39 @[ checks.hip:76:22 ]
	v_mul_f32_e32 v2, v1, v1
	.loc	1 27 51 ; ./threads.hpp:27:51 @[ checks.hip:76:22 ]
	v_fmac_f32_e32 v1, 0x3e800000, v2
	.loc	1 27 39 ; ./threads.hpp:27:39 @[ checks.hip:76:22 ]
	v_mul_f32_e32 v2, v1, v1
	.loc	1 27 51 ; ./threads.hpp:27:51 @[ checks.hip:76:22 ]
	v_fmac_f32_e32 v1, 0x3e800000, v2
	.loc	1 27 39 ; ./threads.hpp:27:39 @[ checks.hip:76:22 ]
	v_mul_f32_e32 v2, v1, v1
	.loc	1 27 51 ; ./threads.hpp:27:51 @[ checks.hip:76:22 ]
	v_fmac_f32_e32 v1, 0x3e800000, v2
	.loc	1 27 39 ; ./threads.hpp:27:39 @[ checks.hip:76:22 ]
	v_mul_f32_e32 v2, v1, v1
	.loc	1 27 51 ; ./threads.hpp:27:51 @[ checks.hip:76:22 ]
	v_fmac_f32_e32 v1, 0x3e800000, v2
	.loc	1 27 39 ; ./threads.hpp:27:39 @[ checks.hip:76:22 ]
	v_mul_f32_e32 v2, v1, v1
	.loc	1 27 51 ; ./threads.hpp:27:51 @[ checks.hip:76:22 ]
	v_fmac_f32_e32 v1, 0x3e800000, v2
	.loc	1 27 39 ; ./threads.hpp:27:39 @[ checks.hip:76:22 ]
	v_mul_f32_e32 v2, v1, v1
	.loc	1 27 51 ; ./threads.hpp:27:51 @[ checks.hip:76:22 ]
	v_fmac_f32_e32 v1, 0x3e800000, v2
	.loc	1 27 39 ; ./threads.hpp:27:39 @[ checks.hip:76:22 ]
	v_mul_f32_e32 v2, v1, v1
	.loc	1 27 51 ; ./threads.hpp:27:51 @[ checks.hip:76:22 ]
	v_fmac_f32_e32 v1, 0x3e800000, v2
	.loc	1 27 39 ; ./threads.hpp:27:39 @[ checks.hip:76:22 ]
	v_mul_f32_e32 v2, v1, v1
	.loc	1 27 51 ; ./threads.hpp:27:51 @[ checks.hip:76:22 ]
	v_fmac_f32_e32 v1, 0x3e800000, v2
	.loc	0 76 20 is_stmt 1 ; checks.hip:76:20
	global_store_dword v0, v1, s[2:3] offset:4
.LBB5_2:
	.loc	0 0 20 is_stmt 0 ; checks.hip:0:20
	v_mov_b32_e32 v1, 1.0
	.loc	0 78 17 is_stmt 1 ; checks.hip:78:17
	global_store_dword v0, v1, s[2:3] offset:256
	.loc	0 79 1 ; checks.hip:79:1
	s_endpgm
	.section	.rodata,"a",@progbits
	.amdhsa_kernel _Z7by_warpPKfPf
		.amdhsa_group_segment_fixed_size 0
		.amdhsa_private_segment_fixed_size 0
		.amdhsa_kernarg_size 16
		.amdhsa_user_sgpr_count 6
		.amdhsa_user_sgpr_private_segment_buffer 1
		.amdhsa_user_sgpr_dispatch_ptr 0
		.amdhsa_user_sgpr_queue_ptr 0
		.amdhsa_user_sgpr_kernarg_segment_ptr 1
		.amdhsa_user_sgpr_dispatch_id 0
		.amdhsa_user_sgpr_flat_scratch_init 0
		.amdhsa_user_sgpr_kernarg_preload_length 0
		.amdhsa_user_sgpr_kernarg_preload_offset 0
		.amdhsa_user_sgpr_private_segment_size 0
		.amdhsa_uses_dynamic_stack 0
		.amdhsa_system_sgpr_private_segment_wavefront_offset 0
		.amdhsa_system_sgpr_workgroup_id_x 1
		.amdhsa_system_sgpr_workgroup_id_y 0
		.amdhsa_system_sgpr_workgroup_id_z 0
		.amdhsa_system_sgpr_workgroup_info 0
		.amdhsa_system_vgpr_workitem_id 0
		.amdhsa_next_free_vgpr 5
		.amdhsa_next_free_sgpr 6
		.amdhsa_accum_offset 8
		.amdhsa_reserve_vcc 1
		.amdhsa_reserve_flat_scratch 0
		.amdhsa_float_round_mode_32 0
		.amdhsa_float_round_mode_16_64 0
		.amdhsa_float_denorm_mode_32 3
		.amdhsa_float_denorm_mode_16_64 3
		.amdhsa_dx10_clamp 1
		.amdhsa_ieee_mode 1
		.amdhsa_fp16_overflow 0
		.amdhsa_tg_split 0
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
	.set _Z7by_warpPKfPf.num_vgpr, 5
	.set _Z7by_warpPKfPf.num_agpr, 0
	.set _Z7by_warpPKfPf.numbered_sgpr, 6
	.set _Z7by_warpPKfPf.num_named_barrier, 0
	.set _Z7by_warpPKfPf.private_seg_size, 0
	.set _Z7by_warpPKfPf.uses_vcc, 1
	.set _Z7by_warpPKfPf.uses_flat_scratch, 0
	.set _Z7by_warpPKfPf.has_dyn_sized_stack, 0
	.set _Z7by_warpPKfPf.has_recursion, 0
	.set _Z7by_warpPKfPf.has_indirect_call, 0
	.section	.AMDGPU.csdata,"",@progbits
; Kernel info:
; codeLenInByte = 328
; TotalNumSgprs: 10
; NumVgprs: 5
; NumAgprs: 0
; TotalNumVgprs: 5
; ScratchSize: 0
; MemoryBound: 0
; FloatMode: 240
; IeeeMode: 1
; LDSByteSize: 0 bytes/workgroup (compile time only)
; SGPRBlocks: 1
; VGPRBlocks: 0
; NumSGPRsForWavesPerEU: 10
; NumVGPRsForWavesPerEU: 5
; AccumOffset: 8
; Occupancy: 8
; WaveLimiterHint : 0
; COMPUTE_PGM_RSRC2:SCRATCH_EN: 0
; COMPUTE_PGM_RSRC2:USER_SGPR: 6
; COMPUTE_PGM_RSRC2:TRAP_HANDLER: 0
; COMPUTE_PGM_RSRC2:TGID_X_EN: 1
; COMPUTE_PGM_RSRC2:TGID_Y_EN: 0
; COMPUTE_PGM_RSRC2:TGID_Z_EN: 0
; COMPUTE_PGM_RSRC2:TIDIG_COMP_CNT: 0
; COMPUTE_PGM_RSRC3_GFX90A:ACCUM_OFFSET: 1
; COMPUTE_PGM_RSRC3_GFX90A:TG_SPLIT: 0
	.text
	.protected	_Z10first_comePiPf ; -- Begin function _Z10first_comePiPf
	.globl	_Z10first_comePiPf
	.type	_Z10first_comePiPf,@function
_Z10first_comePiPf: ; @_Z10first_comePiPf
	.loc	1 19 64 prologue_end ; ./threads.hpp:19:64 @[ checks.hip:83:22 ]
	s_load_dwordx4 s[0:3], s[4:5], 0x0
	s_mov_b64 s[6:7], exec
	v_mbcnt_lo_u32_b32 v0, s6, 0
	v_mbcnt_hi_u32_b32 v0, s7, v0
	v_cmp_eq_u32_e32 vcc, 0, v0
 ; implicit-def: $vgpr1
	s_and_saveexec_b64 s[4:5], vcc
	s_cbranch_execz .LBB6_2
	s_bcnt1_i32_b64 s6, s[6:7]
	v_mov_b32_e32 v1, 0
	v_mov_b32_e32 v2, s6
	s_waitcnt lgkmcnt(0)
	global_atomic_add v1, v1, v2, s[0:1] glc
.LBB6_2:
	.loc	1 0 64 is_stmt 0 ; ./threads.hpp:0:64
	s_or_b64 exec, exec, s[4:5]
	.loc	1 19 64 ; ./threads.hpp:19:64 @[ checks.hip:83:22 ]
	s_waitcnt vmcnt(0) lgkmcnt(0)
	v_readfirstlane_b32 s0, v1
	v_add_u32_e32 v0, s0, v0
	.loc	0 84 14 is_stmt 1 ; checks.hip:84:14
	v_cmp_eq_u32_e32 vcc, 0, v0
	s_and_saveexec_b64 s[0:1], vcc
	s_cbranch_execz .LBB6_4
	.loc	1 15 5 ; ./threads.hpp:15:5 @[ checks.hip:85:9 ]
	buffer_wbl2
	.loc	1 16 5 ; ./threads.hpp:16:5 @[ checks.hip:85:9 ]
	s_barrier
.LBB6_4:
	.loc	1 0 5 is_stmt 0 ; ./threads.hpp:0:5
	s_or_b64 exec, exec, s[0:1]
	.loc	0 86 5 is_stmt 1 ; checks.hip:86:5
	v_ashrrev_i32_e32 v1, 31, v0
	v_lshlrev_b64 v[0:1], 2, v[0:1]
	v_mov_b32_e32 v2, s3
	v_add_co_u32_e32 v0, vcc, s2, v0
	v_addc_co_u32_e32 v1, vcc, v2, v1, vcc
	v_mov_b32_e32 v2, 1.0
	.loc	0 86 15 is_stmt 0 ; checks.hip:86:15
	global_store_dword v[0:1], v2, off
	.loc	0 87 1 is_stmt 1 ; checks.hip:87:1
	s_endpgm
	.section	.rodata,"a",@progbits
	.amdhsa_kernel _Z10first_comePiPf
		.amdhsa_group_segment_fixed_size 0
		.amdhsa_private_segment_fixed_size 0
		.amdhsa_kernarg_size 16
		.amdhsa_user_sgpr_count 6
		.amdhsa_user_sgpr_private_segment_buffer 1
		.amdhsa_user_sgpr_dispatch_ptr 0
		.amdhsa_user_sgpr_queue_ptr 0
		.amdhsa_user_sgpr_kernarg_segment_ptr 1
		.amdhsa_user_sgpr_dispatch_id 0
		.amdhsa_user_sgpr_flat_scratch_init 0
		.amdhsa_user_sgpr_kernarg_preload_length 0
		.amdhsa_user_sgpr_kernarg_preload_offset 0
		.amdhsa_user_sgpr_private_segment_size 0
		.amdhsa_uses_dynamic_stack 0
		.amdhsa_system_sgpr_private_segment_wavefront_offset 0
		.amdhsa_system_sgpr_workgroup_id_x 1
		.amdhsa_system_sgpr_workgroup_id_y 0
		.amdhsa_system_sgpr_workgroup_id_z 0
		.amdhsa_system_sgpr_workgroup_info 0
		.amdhsa_system_vgpr_workitem_id 0
		.amdhsa_next_free_vgpr 3
		.amdhsa_next_free_sgpr 8
		.amdhsa_accum_offset 4
		.amdhsa_reserve_vcc 1
		.amdhsa_reserve_flat_scratch 0
		.amdhsa_float_round_mode_32 0
		.amdhsa_float_round_mode_16_64 0
		.amdhsa_float_denorm_mode_32 3
		.amdhsa_float_denorm_mode_16_64 3
		.amdhsa_dx10_clamp 1
		.amdhsa_ieee_mode 1
		.amdhsa_fp16_overflow 0
		.amdhsa_tg_split 0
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
	.set _Z10first_comePiPf.numbered_sgpr, 8
	.set _Z10first_comePiPf.num_named_barrier, 0
	.set _Z10first_comePiPf.private_seg_size, 0
	.set _Z10first_comePiPf.uses_vcc, 1
	.set _Z10first_comePiPf.uses_flat_scratch, 0
	.set _Z10first_comePiPf.has_dyn_sized_stack, 0
	.set _Z10first_comePiPf.has_recursion, 0
	.set _Z10first_comePiPf.has_indirect_call, 0
	.section	.AMDGPU.csdata,"",@progbits
; Kernel info:
; codeLenInByte = 148
; TotalNumSgprs: 12
; NumVgprs: 3
; NumAgprs: 0
; TotalNumVgprs: 3
; ScratchSize: 0
; MemoryBound: 0
; FloatMode: 240
; IeeeMode: 1
; LDSByteSize: 0 bytes/workgroup (compile time only)
; SGPRBlocks: 1
; VGPRBlocks: 0
; NumSGPRsForWavesPerEU: 12
; NumVGPRsForWavesPerEU: 3
; AccumOffset: 4
; Occupancy: 8
; WaveLimiterHint : 0
; COMPUTE_PGM_RSRC2:SCRATCH_EN: 0
; COMPUTE_PGM_RSRC2:USER_SGPR: 6
; COMPUTE_PGM_RSRC2:TRAP_HANDLER: 0
; COMPUTE_PGM_RSRC2:TGID_X_EN: 1
; COMPUTE_PGM_RSRC2:TGID_Y_EN: 0
; COMPUTE_PGM_RSRC2:TGID_Z_EN: 0
; COMPUTE_PGM_RSRC2:TIDIG_COMP_CNT: 0
; COMPUTE_PGM_RSRC3_GFX90A:ACCUM_OFFSET: 0
; COMPUTE_PGM_RSRC3_GFX90A:TG_SPLIT: 0
	.text
	.type	_Z7wait_ifi,@function
_Z7wait_ifi: ; @_Z7wait_ifi
	.loc	0 90 0 ; checks.hip:90:0
	s_waitcnt vmcnt(0) expcnt(0) lgkmcnt(0)
	.loc	0 91 9 prologue_end ; checks.hip:91:9
	v_cmp_ne_u32_e32 vcc, 0, v0
	s_and_saveexec_b64 s[4:5], vcc
	s_cbranch_execz .LBB7_2
	.loc	1 15 5 ; ./threads.hpp:15:5 @[ checks.hip:92:9 ]
	buffer_wbl2
	.loc	1 16 5 ; ./threads.hpp:16:5 @[ checks.hip:92:9 ]
	s_barrier
.LBB7_2:
	.loc	1 0 5 is_stmt 0 ; ./threads.hpp:0:5
	s_or_b64 exec, exec, s[4:5]
	s_setpc_b64 s[30:31]
	.size	_Z7wait_ifi, .Lfunc_end7-_Z7wait_ifi
 ; -- End function
	.set .L_Z7wait_ifi.num_vgpr, 1
	.set .L_Z7wait_ifi.num_agpr, 0
	.set .L_Z7wait_ifi.numbered_sgpr, 32
	.set .L_Z7wait_ifi.num_named_barrier, 0
	.set .L_Z7wait_ifi.private_seg_size, 0
	.set .L_Z7wait_ifi.uses_vcc, 1
	.set .L_Z7wait_ifi.uses_flat_scratch, 0
	.set .L_Z7wait_ifi.has_dyn_sized_stack, 0
	.set .L_Z7wait_ifi.has_recursion, 0
	.set .L_Z7wait_ifi.has_indirect_call, 0
	.section	.AMDGPU.csdata,"",@progbits
; Function info:
; codeLenInByte = 36
; TotalNumSgprs: 36
; NumVgprs: 1
; NumAgprs: 0
; TotalNumVgprs: 1
; ScratchSize: 0
; MemoryBound: 0
	.text
	.protected	_Z5callsPfi ; -- Begin function _Z5callsPfi
	.globl	_Z5callsPfi
	.type	_Z5callsPfi,@function
_Z5callsPfi: ; @_Z5callsPfi
	.loc	0 94 0 is_stmt 1 ; checks.hip:94:0
	s_add_u32 s0, s0, s7
	.loc	0 95 5 prologue_end ; checks.hip:95:5
	s_load_dword s10, s[4:5], 0x8
	s_load_dwordx2 s[8:9], s[4:5], 0x0
	s_addc_u32 s1, s1, 0
	v_mov_b32_e32 v1, v0
	s_getpc_b64 s[6:7]
	s_add_u32 s6, s6, _Z7wait_ifi@rel32@lo+4
	s_addc_u32 s7, s7, _Z7wait_ifi@rel32@hi+12
	s_waitcnt lgkmcnt(0)
	v_mov_b32_e32 v0, s10
	s_mov_b32 s32, 0
	s_swappc_b64 s[30:31], s[6:7]
	.loc	0 97 18 ; checks.hip:97:18
	v_lshlrev_b32_e32 v1, 2, v1
	global_load_dword v0, v1, s[8:9]
	v_mov_b32_e32 v3, s9
	v_add_co_u32_e32 v2, vcc, s8, v1
	s_mov_b32 s4, 0x40400000
	v_addc_co_u32_e32 v3, vcc, 0, v3, vcc
	.loc	1 27 39 ; ./threads.hpp:27:39 @[ checks.hip:97:12 ]
	s_waitcnt vmcnt(0)
	v_mul_f32_e32 v4, v0, v0
	.loc	1 27 51 is_stmt 0 ; ./threads.hpp:27:51 @[ checks.hip:97:12 ]
	v_fmac_f32_e32 v0, 0x3e800000, v4
	.loc	1 27 39 ; ./threads.hpp:27:39 @[ checks.hip:97:12 ]
	v_mul_f32_e32 v4, v0, v0
	.loc	1 27 51 ; ./threads.hpp:27:51 @[ checks.hip:97:12 ]
	v_fmac_f32_e32 v0, 0x3e800000, v4
	.loc	1 27 39 ; ./threads.hpp:27:39 @[ checks.hip:97:12 ]
	v_mul_f32_e32 v4, v0, v0
	.loc	1 27 51 ; ./threads.hpp:27:51 @[ checks.hip:97:12 ]
	v_fmac_f32_e32 v0, 0x3e800000, v4
	.loc	1 27 39 ; ./threads.hpp:27:39 @[ checks.hip:97:12 ]
	v_mul_f32_e32 v4, v0, v0
	.loc	1 27 51 ; ./threads.hpp:27:51 @[ checks.hip:97:12 ]
	v_fmac_f32_e32 v0, 0x3e800000, v4
	.loc	1 27 39 ; ./threads.hpp:27:39 @[ checks.hip:97:12 ]
	v_mul_f32_e32 v4, v0, v0
	.loc	1 27 51 ; ./threads.hpp:27:51 @[ checks.hip:97:12 ]
	v_fmac_f32_e32 v0, 0x3e800000, v4
	.loc	1 27 39 ; ./threads.hpp:27:39 @[ checks.hip:97:12 ]
	v_mul_f32_e32 v4, v0, v0
	.loc	1 27 51 ; ./threads.hpp:27:51 @[ checks.hip:97:12 ]
	v_fmac_f32_e32 v0, 0x3e800000, v4
	.loc	1 27 39 ; ./threads.hpp:27:39 @[ checks.hip:97:12 ]
	v_mul_f32_e32 v4, v0, v0
	.loc	1 27 51 ; ./threads.hpp:27:51 @[ checks.hip:97:12 ]
	v_fmac_f32_e32 v0, 0x3e800000, v4
	.loc	1 27 39 ; ./threads.hpp:27:39 @[ checks.hip:97:12 ]
	v_mul_f32_e32 v4, v0, v0
	.loc	1 27 51 ; ./threads.hpp:27:51 @[ checks.hip:97:12 ]
	v_fmac_f32_e32 v0, 0x3e800000, v4
	.loc	1 27 39 ; ./threads.hpp:27:39 @[ checks.hip:97:12 ]
	v_mul_f32_e32 v4, v0, v0
	.loc	1 27 51 ; ./threads.hpp:27:51 @[ checks.hip:97:12 ]
	v_fmac_f32_e32 v0, 0x3e800000, v4
	.loc	0 98 14 is_stmt 1 ; checks.hip:98:14
	v_cmp_lt_f32_e32 vcc, s4, v0
	.loc	0 97 10 ; checks.hip:97:10
	global_store_dword v1, v0, s[8:9]
	.loc	0 98 14 ; checks.hip:98:14
	s_and_saveexec_b64 s[8:9], vcc
	s_cbranch_execz .LBB8_2
	.loc	0 99 9 ; checks.hip:99:9
	v_mov_b32_e32 v0, 1
	s_swappc_b64 s[30:31], s[6:7]
	.loc	0 100 10 ; checks.hip:100:10
	global_load_dword v0, v[2:3], off
.LBB8_2:
	.loc	0 0 10 is_stmt 0 ; checks.hip:0:10
	s_or_b64 exec, exec, s[8:9]
	.loc	0 100 10 is_stmt 1 ; checks.hip:100:10
	s_waitcnt vmcnt(0)
	v_mul_f32_e32 v0, 0x40400000, v0
	global_store_dword v[2:3], v0, off
	.loc	0 101 1 ; checks.hip:101:1
	s_endpgm
	.section	.rodata,"a",@progbits
	.amdhsa_kernel _Z5callsPfi
		.amdhsa_group_segment_fixed_size 0
		.amdhsa_private_segment_fixed_size 0
		.amdhsa_kernarg_size 12
		.amdhsa_user_sgpr_count 6
		.amdhsa_user_sgpr_private_segment_buffer 1
		.amdhsa_user_sgpr_dispatch_ptr 0
		.amdhsa_user_sgpr_queue_ptr 0
		.amdhsa_user_sgpr_kernarg_segment_ptr 1
		.amdhsa_user_sgpr_dispatch_id 0
		.amdhsa_user_sgpr_flat_scratch_init 0
		.amdhsa_user_sgpr_kernarg_preload_length 0
		.amdhsa_user_sgpr_kernarg_preload_offset 0
		.amdhsa_user_sgpr_private_segment_size 0
		.amdhsa_uses_dynamic_stack 0
		.amdhsa_system_sgpr_private_segment_wavefront_offset 0
		.amdhsa_system_sgpr_workgroup_id_x 1
		.amdhsa_system_sgpr_workgroup_id_y 0
		.amdhsa_system_sgpr_workgroup_id_z 0
		.amdhsa_system_sgpr_workgroup_info 0
		.amdhsa_system_vgpr_workitem_id 0
		.amdhsa_next_free_vgpr 5
		.amdhsa_next_free_sgpr 33
		.amdhsa_accum_offset 8
		.amdhsa_reserve_vcc 1
		.amdhsa_reserve_flat_scratch 0
		.amdhsa_float_round_mode_32 0
		.amdhsa_float_round_mode_16_64 0
		.amdhsa_float_denorm_mode_32 3
		.amdhsa_float_denorm_mode_16_64 3
		.amdhsa_dx10_clamp 1
		.amdhsa_ieee_mode 1
		.amdhsa_fp16_overflow 0
		.amdhsa_tg_split 0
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
	.set _Z5callsPfi.num_vgpr, max(5, .L_Z7wait_ifi.num_vgpr)
	.set _Z5callsPfi.num_agpr, max(0, .L_Z7wait_ifi.num_agpr)
	.set _Z5callsPfi.numbered_sgpr, max(33, .L_Z7wait_ifi.numbered_sgpr)
	.set _Z5callsPfi.num_named_barrier, max(0, .L_Z7wait_ifi.num_named_barrier)
	.set _Z5callsPfi.private_seg_size, 0+max(.L_Z7wait_ifi.private_seg_size)
	.set _Z5callsPfi.uses_vcc, or(1, .L_Z7wait_ifi.uses_vcc)
	.set _Z5callsPfi.uses_flat_scratch, or(0, .L_Z7wait_ifi.uses_flat_scratch)
	.set _Z5callsPfi.has_dyn_sized_stack, or(0, .L_Z7wait_ifi.has_dyn_sized_stack)
	.set _Z5callsPfi.has_recursion, or(0, .L_Z7wait_ifi.has_recursion)
	.set _Z5callsPfi.has_indirect_call, or(0, .L_Z7wait_ifi.has_indirect_call)
	.section	.AMDGPU.csdata,"",@progbits
; Kernel info:
; codeLenInByte = 272
; TotalNumSgprs: 37
; NumVgprs: 5
; NumAgprs: 0
; TotalNumVgprs: 5
; ScratchSize: 0
; MemoryBound: 0
; FloatMode: 240
; IeeeMode: 1
; LDSByteSize: 0 bytes/workgroup (compile time only)
; SGPRBlocks: 4
; VGPRBlocks: 0
; NumSGPRsForWavesPerEU: 37
; NumVGPRsForWavesPerEU: 5
; AccumOffset: 8
; Occupancy: 8
; WaveLimiterHint : 0
; COMPUTE_PGM_RSRC2:SCRATCH_EN: 0
; COMPUTE_PGM_RSRC2:USER_SGPR: 6
; COMPUTE_PGM_RSRC2:TRAP_HANDLER: 0
; COMPUTE_PGM_RSRC2:TGID_X_EN: 1
; COMPUTE_PGM_RSRC2:TGID_Y_EN: 0
; COMPUTE_PGM_RSRC2:TGID_Z_EN: 0
; COMPUTE_PGM_RSRC2:TIDIG_COMP_CNT: 0
; COMPUTE_PGM_RSRC3_GFX90A:ACCUM_OFFSET: 1
; COMPUTE_PGM_RSRC3_GFX90A:TG_SPLIT: 0
	.text
	.protected	_Z5laterPKfPf ; -- Begin function _Z5laterPKfPf
	.globl	_Z5laterPKfPf
	.type	_Z5laterPKfPf,@function
_Z5laterPKfPf: ; @_Z5laterPKfPf
	.loc	1 10 108 prologue_end ; ./threads.hpp:10:108 @[ checks.hip:105:19 ]
	s_load_dwordx4 s[0:3], s[4:5], 0x0
	.loc	1 0 108 is_stmt 0 ; ./threads.hpp:0:108
	v_lshlrev_b32_e32 v1, 2, v0
	s_mov_b32 s6, -1
	s_mov_b64 s[4:5], 0
	s_waitcnt lgkmcnt(0)
	global_load_dword v1, v1, s[0:1]
.LBB9_1: ; =>This Inner Loop Header: Depth=1
	.loc	0 107 12 is_stmt 1 ; checks.hip:107:12
	s_load_dword s7, s[0:1], 0x0
	.loc	0 107 5 is_stmt 0 ; checks.hip:107:5
	s_add_i32 s6, s6, 1
	s_add_u32 s0, s0, 4
	s_addc_u32 s1, s1, 0
	v_mov_b32_e32 v2, s6
	.loc	0 107 18 ; checks.hip:107:18
	s_waitcnt vmcnt(0) lgkmcnt(0)
	v_cmp_nlt_f32_e32 vcc, s7, v1
	.loc	0 107 5 ; checks.hip:107:5
	s_or_b64 s[4:5], vcc, s[4:5]
	s_andn2_b64 exec, exec, s[4:5]
	s_cbranch_execnz .LBB9_1
	.loc	0 0 5 ; checks.hip:0:5
	s_or_b64 exec, exec, s[4:5]
	.loc	0 109 11 is_stmt 1 ; checks.hip:109:11
	v_cmp_lt_u32_e32 vcc, 9, v2
	s_and_saveexec_b64 s[0:1], vcc
	s_cbranch_execz .LBB9_4
	.loc	1 15 5 ; ./threads.hpp:15:5 @[ checks.hip:110:9 ]
	buffer_wbl2
	.loc	1 16 5 ; ./threads.hpp:16:5 @[ checks.hip:110:9 ]
	s_barrier
.LBB9_4:
	.loc	1 0 5 is_stmt 0 ; ./threads.hpp:0:5
	s_or_b64 exec, exec, s[0:1]
	.loc	0 111 14 is_stmt 1 ; checks.hip:111:14
	v_cvt_f32_u32_e32 v1, v2
	.loc	0 111 5 is_stmt 0 ; checks.hip:111:5
	v_lshlrev_b32_e32 v0, 2, v0
	.loc	0 111 12 ; checks.hip:111:12
	global_store_dword v0, v1, s[2:3]
	.loc	0 112 1 is_stmt 1 ; checks.hip:112:1
	s_endpgm
	.section	.rodata,"a",@progbits
	.amdhsa_kernel _Z5laterPKfPf
		.amdhsa_group_segment_fixed_size 0
		.amdhsa_private_segment_fixed_size 0
		.amdhsa_kernarg_size 16
		.amdhsa_user_sgpr_count 6
		.amdhsa_user_sgpr_private_segment_buffer 1
		.amdhsa_user_sgpr_dispatch_ptr 0
		.amdhsa_user_sgpr_queue_ptr 0
		.amdhsa_user_sgpr_kernarg_segment_ptr 1
		.amdhsa_user_sgpr_dispatch_id 0
		.amdhsa_user_sgpr_flat_scratch_init 0
		.amdhsa_user_sgpr_kernarg_preload_length 0
		.amdhsa_user_sgpr_kernarg_preload_offset 0
		.amdhsa_user_sgpr_private_segment_size 0
		.amdhsa_uses_dynamic_stack 0
		.amdhsa_system_sgpr_private_segment_wavefront_offset 0
		.amdhsa_system_sgpr_workgroup_id_x 1
		.amdhsa_system_sgpr_workgroup_id_y 0
		.amdhsa_system_sgpr_workgroup_id_z 0
		.amdhsa_system_sgpr_workgroup_info 0
		.amdhsa_system_vgpr_workitem_id 0
		.amdhsa_next_free_vgpr 3
		.amdhsa_next_free_sgpr 8
		.amdhsa_accum_offset 4
		.amdhsa_reserve_vcc 1
		.amdhsa_reserve_flat_scratch 0
		.amdhsa_float_round_mode_32 0
		.amdhsa_float_round_mode_16_64 0
		.amdhsa_float_denorm_mode_32 3
		.amdhsa_float_denorm_mode_16_64 3
		.amdhsa_dx10_clamp 1
		.amdhsa_ieee_mode 1
		.amdhsa_fp16_overflow 0
		.amdhsa_tg_split 0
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
	.set _Z5laterPKfPf.numbered_sgpr, 8
	.set _Z5laterPKfPf.num_named_barrier, 0
	.set _Z5laterPKfPf.private_seg_size, 0
	.set _Z5laterPKfPf.uses_vcc, 1
	.set _Z5laterPKfPf.uses_flat_scratch, 0
	.set _Z5laterPKfPf.has_dyn_sized_stack, 0
	.set _Z5laterPKfPf.has_recursion, 0
	.set _Z5laterPKfPf.has_indirect_call, 0
	.section	.AMDGPU.csdata,"",@progbits
; Kernel info:
; codeLenInByte = 128
; TotalNumSgprs: 12
; NumVgprs: 3
; NumAgprs: 0
; TotalNumVgprs: 3
; ScratchSize: 0
; MemoryBound: 0
; FloatMode: 240
; IeeeMode: 1
; LDSByteSize: 0 bytes/workgroup (compile time only)
; SGPRBlocks: 1
; VGPRBlocks: 0
; NumSGPRsForWavesPerEU: 12
; NumVGPRsForWavesPerEU: 3
; AccumOffset: 4
; Occupancy: 8
; WaveLimiterHint : 0
; COMPUTE_PGM_RSRC2:SCRATCH_EN: 0
; COMPUTE_PGM_RSRC2:USER_SGPR: 6
; COMPUTE_PGM_RSRC2:TRAP_HANDLER: 0
; COMPUTE_PGM_RSRC2:TGID_X_EN: 1
; COMPUTE_PGM_RSRC2:TGID_Y_EN: 0
; COMPUTE_PGM_RSRC2:TGID_Z_EN: 0
; COMPUTE_PGM_RSRC2:TIDIG_COMP_CNT: 0
; COMPUTE_PGM_RSRC3_GFX90A:ACCUM_OFFSET: 0
; COMPUTE_PGM_RSRC3_GFX90A:TG_SPLIT: 0
	.text
	.protected	_Z8togetherPfPKii ; -- Begin function _Z8togetherPfPKii
	.globl	_Z8togetherPfPKii
	.type	_Z8togetherPfPKii,@function
_Z8togetherPfPKii: ; @_Z8togetherPfPKii
	.loc	1 10 108 prologue_end ; ./threads.hpp:10:108 @[ checks.hip:117:19 ]
	s_load_dwordx4 s[0:3], s[4:5], 0x0
	.loc	0 118 15 ; checks.hip:118:15
	v_lshlrev_b32_e32 v1, 2, v0
	s_waitcnt lgkmcnt(0)
	global_load_dword v4, v1, s[0:1]
	v_mov_b32_e32 v3, s1
	v_add_co_u32_e32 v2, vcc, s0, v1
	v_addc_co_u32_e32 v3, vcc, 0, v3, vcc
	.loc	0 120 16 ; checks.hip:120:16
	s_waitcnt vmcnt(0)
	v_cmp_lt_f32_e32 vcc, 0, v4
	.loc	0 118 13 ; checks.hip:118:13
	ds_write_b32 v1, v4
	.loc	0 120 16 ; checks.hip:120:16
	s_and_saveexec_b64 s[0:1], vcc
	s_cbranch_execz .LBB10_2
	.loc	1 27 39 ; ./threads.hpp:27:39 @[ checks.hip:121:23 ]
	v_mul_f32_e32 v5, v4, v4
	.loc	1 27 51 is_stmt 0 ; ./threads.hpp:27:51 @[ checks.hip:121:23 ]
	v_fmac_f32_e32 v4, 0x3e800000, v5
	.loc	1 27 39 ; ./threads.hpp:27:39 @[ checks.hip:121:23 ]
	v_mul_f32_e32 v5, v4, v4
	.loc	1 27 51 ; ./threads.hpp:27:51 @[ checks.hip:121:23 ]
	v_fmac_f32_e32 v4, 0x3e800000, v5
	.loc	1 27 39 ; ./threads.hpp:27:39 @[ checks.hip:121:23 ]
	v_mul_f32_e32 v5, v4, v4
	.loc	1 27 51 ; ./threads.hpp:27:51 @[ checks.hip:121:23 ]
	v_fmac_f32_e32 v4, 0x3e800000, v5
	.loc	1 27 39 ; ./threads.hpp:27:39 @[ checks.hip:121:23 ]
	v_mul_f32_e32 v5, v4, v4
	.loc	1 27 51 ; ./threads.hpp:27:51 @[ checks.hip:121:23 ]
	v_fmac_f32_e32 v4, 0x3e800000, v5
	.loc	1 27 39 ; ./threads.hpp:27:39 @[ checks.hip:121:23 ]
	v_mul_f32_e32 v5, v4, v4
	.loc	1 27 51 ; ./threads.hpp:27:51 @[ checks.hip:121:23 ]
	v_fmac_f32_e32 v4, 0x3e800000, v5
	.loc	1 27 39 ; ./threads.hpp:27:39 @[ checks.hip:121:23 ]
	v_mul_f32_e32 v5, v4, v4
	.loc	1 27 51 ; ./threads.hpp:27:51 @[ checks.hip:121:23 ]
	v_fmac_f32_e32 v4, 0x3e800000, v5
	.loc	1 27 39 ; ./threads.hpp:27:39 @[ checks.hip:121:23 ]
	v_mul_f32_e32 v5, v4, v4
	.loc	1 27 51 ; ./threads.hpp:27:51 @[ checks.hip:121:23 ]
	v_fmac_f32_e32 v4, 0x3e800000, v5
	.loc	1 27 39 ; ./threads.hpp:27:39 @[ checks.hip:121:23 ]
	v_mul_f32_e32 v5, v4, v4
	.loc	1 27 51 ; ./threads.hpp:27:51 @[ checks.hip:121:23 ]
	v_fmac_f32_e32 v4, 0x3e800000, v5
	.loc	1 27 39 ; ./threads.hpp:27:39 @[ checks.hip:121:23 ]
	v_mul_f32_e32 v5, v4, v4
	.loc	1 27 51 ; ./threads.hpp:27:51 @[ checks.hip:121:23 ]
	v_fmac_f32_e32 v4, 0x3e800000, v5
	.loc	0 121 21 is_stmt 1 ; checks.hip:121:21
	global_store_dword v[2:3], v4, off offset:256
.LBB10_2:
	.loc	0 0 21 is_stmt 0 ; checks.hip:0:21
	s_or_b64 exec, exec, s[0:1]
	.loc	1 10 108 is_stmt 1 ; ./threads.hpp:10:108 @[ checks.hip:117:19 ]
	s_load_dword s4, s[4:5], 0x10
	.loc	0 122 11 ; checks.hip:122:11
	s_waitcnt lgkmcnt(0)
	s_cmp_lt_i32 s4, 5
	s_cselect_b64 s[0:1], -1, 0
	s_cmp_eq_u32 s6, 0
	s_cselect_b64 s[6:7], -1, 0
	.loc	0 122 15 is_stmt 0 ; checks.hip:122:15
	s_or_b64 s[0:1], s[6:7], s[0:1]
	s_and_b64 vcc, exec, s[0:1]
	s_cbranch_vccnz .LBB10_4
	.loc	1 15 5 is_stmt 1 ; ./threads.hpp:15:5 @[ checks.hip:123:9 ]
	buffer_wbl2
	s_waitcnt vmcnt(0)
	.loc	1 16 5 ; ./threads.hpp:16:5 @[ checks.hip:123:9 ]
	s_barrier
.LBB10_4:
	.loc	1 10 108 ; ./threads.hpp:10:108 @[ checks.hip:117:19 ]
	v_mov_b32_e32 v4, 0
	.loc	0 124 12 ; checks.hip:124:12
	global_load_dword v5, v4, s[2:3] offset:4
	.loc	0 124 24 is_stmt 0 ; checks.hip:124:24
	s_waitcnt vmcnt(0)
	v_cmp_ge_i32_e32 vcc, s4, v5
	.loc	0 124 5 ; checks.hip:124:5
	s_cbranch_vccnz .LBB10_9
	s_add_u32 s0, s2, 8
	s_addc_u32 s1, s3, 0
	v_add_u32_e32 v0, 1, v0
	.loc	0 0 5 ; checks.hip:0:5
	s_mov_b32 s2, 0x40a00000
	s_branch .LBB10_7
.LBB10_6: ;   in Loop: Header=BB10_7 Depth=1
	.loc	0 124 12 is_stmt 1 ; checks.hip:124:12
	global_load_dword v5, v4, s[0:1]
	.loc	0 124 5 is_stmt 0 ; checks.hip:124:5
	s_add_u32 s0, s0, 4
	s_addc_u32 s1, s1, 0
	v_add_u32_e32 v0, 1, v0
	.loc	0 124 24 ; checks.hip:124:24
	s_waitcnt vmcnt(0)
	v_cmp_lt_i32_e32 vcc, s4, v5
	.loc	0 124 5 ; checks.hip:124:5
	s_cbranch_vccz .LBB10_9
.LBB10_7: ; =>This Inner Loop Header: Depth=1
	.loc	0 125 36 is_stmt 1 ; checks.hip:125:36
	v_and_b32_e32 v5, 63, v0
	.loc	0 125 19 is_stmt 0 ; checks.hip:125:19
	v_lshlrev_b32_e32 v5, 2, v5
	.loc	0 125 16 ; checks.hip:125:16
	global_load_dword v6, v[2:3], off
	.loc	0 125 19 ; checks.hip:125:19
	ds_read_b32 v5, v5
	.loc	0 125 16 ; checks.hip:125:16
	s_waitcnt vmcnt(0) lgkmcnt(0)
	v_add_f32_e32 v5, v5, v6
	global_store_dword v[2:3], v5, off
	.loc	1 15 5 is_stmt 1 ; ./threads.hpp:15:5 @[ checks.hip:126:9 ]
	buffer_wbl2
	s_waitcnt vmcnt(0)
	.loc	1 16 5 ; ./threads.hpp:16:5 @[ checks.hip:126:9 ]
	s_barrier
	.loc	0 127 19 ; checks.hip:127:19
	global_load_dword v5, v[2:3], off
	.loc	0 127 17 is_stmt 0 ; checks.hip:127:17
	s_waitcnt vmcnt(0)
	ds_write_b32 v1, v5
	.loc	0 128 13 is_stmt 1 ; checks.hip:128:13
	ds_read_b32 v5, v4
	.loc	0 128 21 is_stmt 0 ; checks.hip:128:21
	s_waitcnt lgkmcnt(0)
	v_cmp_nlt_f32_e32 vcc, s2, v5
	s_cbranch_vccnz .LBB10_6
	.loc	1 15 5 is_stmt 1 ; ./threads.hpp:15:5 @[ checks.hip:129:13 ]
	buffer_wbl2
	.loc	1 16 5 ; ./threads.hpp:16:5 @[ checks.hip:129:13 ]
	s_barrier
	s_branch .LBB10_6
.LBB10_9:
	.loc	0 132 1 ; checks.hip:132:1
	s_endpgm
	.section	.rodata,"a",@progbits
	.amdhsa_kernel _Z8togetherPfPKii
		.amdhsa_group_segment_fixed_size 256
		.amdhsa_private_segment_fixed_size 0
		.amdhsa_kernarg_size 20
		.amdhsa_user_sgpr_count 6
		.amdhsa_user_sgpr_private_segment_buffer 1
		.amdhsa_user_sgpr_dispatch_ptr 0
		.amdhsa_user_sgpr_queue_ptr 0
		.amdhsa_user_sgpr_kernarg_segment_ptr 1
		.amdhsa_user_sgpr_dispatch_id 0
		.amdhsa_user_sgpr_flat_scratch_init 0
		.amdhsa_user_sgpr_kernarg_preload_length 0
		.amdhsa_user_sgpr_kernarg_preload_offset 0
		.amdhsa_user_sgpr_private_segment_size 0
		.amdhsa_uses_dynamic_stack 0
		.amdhsa_system_sgpr_private_segment_wavefront_offset 0
		.amdhsa_system_sgpr_workgroup_id_x 1
		.amdhsa_system_sgpr_workgroup_id_y 0
		.amdhsa_system_sgpr_workgroup_id_z 0
		.amdhsa_system_sgpr_workgroup_info 0
		.amdhsa_system_vgpr_workitem_id 0
		.amdhsa_next_free_vgpr 7
		.amdhsa_next_free_sgpr 8
		.amdhsa_accum_offset 8
		.amdhsa_reserve_vcc 1
		.amdhsa_reserve_flat_scratch 0
		.amdhsa_float_round_mode_32 0
		.amdhsa_float_round_mode_16_64 0
		.amdhsa_float_denorm_mode_32 3
		.amdhsa_float_denorm_mode_16_64 3
		.amdhsa_dx10_clamp 1
		.amdhsa_ieee_mode 1
		.amdhsa_fp16_overflow 0
		.amdhsa_tg_split 0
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
; codeLenInByte = 432
; TotalNumSgprs: 12
; NumVgprs: 7
; NumAgprs: 0
; TotalNumVgprs: 7
; ScratchSize: 0
; MemoryBound: 0
; FloatMode: 240
; IeeeMode: 1
; LDSByteSize: 256 bytes/workgroup (compile time only)
; SGPRBlocks: 1
; VGPRBlocks: 0
; NumSGPRsForWavesPerEU: 12
; NumVGPRsForWavesPerEU: 7
; AccumOffset: 8
; Occupancy: 8
; WaveLimiterHint : 0
; COMPUTE_PGM_RSRC2:SCRATCH_EN: 0
; COMPUTE_PGM_RSRC2:USER_SGPR: 6
; COMPUTE_PGM_RSRC2:TRAP_HANDLER: 0
; COMPUTE_PGM_RSRC2:TGID_X_EN: 1
; COMPUTE_PGM_RSRC2:TGID_Y_EN: 0
; COMPUTE_PGM_RSRC2:TGID_Z_EN: 0
; COMPUTE_PGM_RSRC2:TIDIG_COMP_CNT: 0
; COMPUTE_PGM_RSRC3_GFX90A:ACCUM_OFFSET: 1
; COMPUTE_PGM_RSRC3_GFX90A:TG_SPLIT: 0
	.text
	.protected	_Z6partedPKiPf ; -- Begin function _Z6partedPKiPf
	.globl	_Z6partedPKiPf
	.type	_Z6partedPKiPf,@function
_Z6partedPKiPf: ; @_Z6partedPKiPf
	.loc	1 10 108 prologue_end ; ./threads.hpp:10:108 @[ checks.hip:136:19 ]
	s_load_dwordx4 s[0:3], s[4:5], 0x0
	.loc	0 137 9 ; checks.hip:137:9
	v_lshlrev_b32_e32 v0, 2, v0
	s_waitcnt lgkmcnt(0)
	global_load_dword v1, v0, s[0:1]
	.loc	0 0 0 is_stmt 0 ; checks.hip:0
	v_mov_b32_e32 v2, s3
	v_add_co_u32_e64 v0, s[0:1], s2, v0
	.loc	0 137 17 ; checks.hip:137:17
	s_waitcnt vmcnt(0)
	v_cmp_ne_u32_e32 vcc, 3, v1
	.loc	0 0 0 ; checks.hip:0
	v_addc_co_u32_e64 v1, s[0:1], 0, v2, s[0:1]
 ; implicit-def: $vgpr2
	.loc	0 137 17 ; checks.hip:137:17
	s_and_saveexec_b64 s[0:1], vcc
	s_xor_b64 s[0:1], exec, s[0:1]
	s_cbranch_execz .LBB11_2
	.loc	0 140 18 is_stmt 1 ; checks.hip:140:18
	global_load_dword v2, v[0:1], off offset:256
	.loc	0 140 32 is_stmt 0 ; checks.hip:140:32
	global_load_dword v3, v[0:1], off offset:512
	.loc	0 140 30 ; checks.hip:140:30
	s_waitcnt vmcnt(0)
	v_mul_f32_e32 v2, v2, v3
.LBB11_2:
	.loc	0 0 30 ; checks.hip:0:30
	s_andn2_saveexec_b64 s[0:1], s[0:1]
	s_cbranch_execz .LBB11_4
	.loc	0 138 24 is_stmt 1 ; checks.hip:138:24
	global_load_dword v2, v[0:1], off
	.loc	1 27 39 ; ./threads.hpp:27:39 @[ checks.hip:138:18 ]
	s_waitcnt vmcnt(0)
	v_mul_f32_e32 v3, v2, v2
	.loc	1 27 51 is_stmt 0 ; ./threads.hpp:27:51 @[ checks.hip:138:18 ]
	v_fmac_f32_e32 v2, 0x3e800000, v3
	.loc	1 27 39 ; ./threads.hpp:27:39 @[ checks.hip:138:18 ]
	v_mul_f32_e32 v3, v2, v2
	.loc	1 27 51 ; ./threads.hpp:27:51 @[ checks.hip:138:18 ]
	v_fmac_f32_e32 v2, 0x3e800000, v3
	.loc	1 27 39 ; ./threads.hpp:27:39 @[ checks.hip:138:18 ]
	v_mul_f32_e32 v3, v2, v2
	.loc	1 27 51 ; ./threads.hpp:27:51 @[ checks.hip:138:18 ]
	v_fmac_f32_e32 v2, 0x3e800000, v3
	.loc	1 27 39 ; ./threads.hpp:27:39 @[ checks.hip:138:18 ]
	v_mul_f32_e32 v3, v2, v2
	.loc	1 27 51 ; ./threads.hpp:27:51 @[ checks.hip:138:18 ]
	v_fmac_f32_e32 v2, 0x3e800000, v3
	.loc	1 27 39 ; ./threads.hpp:27:39 @[ checks.hip:138:18 ]
	v_mul_f32_e32 v3, v2, v2
	.loc	1 27 51 ; ./threads.hpp:27:51 @[ checks.hip:138:18 ]
	v_fmac_f32_e32 v2, 0x3e800000, v3
	.loc	1 27 39 ; ./threads.hpp:27:39 @[ checks.hip:138:18 ]
	v_mul_f32_e32 v3, v2, v2
	.loc	1 27 51 ; ./threads.hpp:27:51 @[ checks.hip:138:18 ]
	v_fmac_f32_e32 v2, 0x3e800000, v3
	.loc	1 27 39 ; ./threads.hpp:27:39 @[ checks.hip:138:18 ]
	v_mul_f32_e32 v3, v2, v2
	.loc	1 27 51 ; ./threads.hpp:27:51 @[ checks.hip:138:18 ]
	v_fmac_f32_e32 v2, 0x3e800000, v3
	.loc	1 27 39 ; ./threads.hpp:27:39 @[ checks.hip:138:18 ]
	v_mul_f32_e32 v3, v2, v2
	.loc	1 27 51 ; ./threads.hpp:27:51 @[ checks.hip:138:18 ]
	v_fmac_f32_e32 v2, 0x3e800000, v3
	.loc	1 27 39 ; ./threads.hpp:27:39 @[ checks.hip:138:18 ]
	v_mul_f32_e32 v3, v2, v2
	.loc	1 27 51 ; ./threads.hpp:27:51 @[ checks.hip:138:18 ]
	v_fmac_f32_e32 v2, 0x3e800000, v3
.LBB11_4:
	.loc	1 0 51 ; ./threads.hpp:0:51
	s_or_b64 exec, exec, s[0:1]
	global_store_dword v[0:1], v2, off
	.loc	0 141 1 is_stmt 1 ; checks.hip:141:1
	s_endpgm
	.section	.rodata,"a",@progbits
	.amdhsa_kernel _Z6partedPKiPf
		.amdhsa_group_segment_fixed_size 0
		.amdhsa_private_segment_fixed_size 0
		.amdhsa_kernarg_size 16
		.amdhsa_user_sgpr_count 6
		.amdhsa_user_sgpr_private_segment_buffer 1
		.amdhsa_user_sgpr_dispatch_ptr 0
		.amdhsa_user_sgpr_queue_ptr 0
		.amdhsa_user_sgpr_kernarg_segment_ptr 1
		.amdhsa_user_sgpr_dispatch_id 0
		.amdhsa_user_sgpr_flat_scratch_init 0
		.amdhsa_user_sgpr_kernarg_preload_length 0
		.amdhsa_user_sgpr_kernarg_preload_offset 0
		.amdhsa_user_sgpr_private_segment_size 0
		.amdhsa_uses_dynamic_stack 0
		.amdhsa_system_sgpr_private_segment_wavefront_offset 0
		.amdhsa_system_sgpr_workgroup_id_x 1
		.amdhsa_system_sgpr_workgroup_id_y 0
		.amdhsa_system_sgpr_workgroup_id_z 0
		.amdhsa_system_sgpr_workgroup_info 0
		.amdhsa_system_vgpr_workitem_id 0
		.amdhsa_next_free_vgpr 4
		.amdhsa_next_free_sgpr 6
		.amdhsa_accum_offset 4
		.amdhsa_reserve_vcc 1
		.amdhsa_reserve_flat_scratch 0
		.amdhsa_float_round_mode_32 0
		.amdhsa_float_round_mode_16_64 0
		.amdhsa_float_denorm_mode_32 3
		.amdhsa_float_denorm_mode_16_64 3
		.amdhsa_dx10_clamp 1
		.amdhsa_ieee_mode 1
		.amdhsa_fp16_overflow 0
		.amdhsa_tg_split 0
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
	.set _Z6partedPKiPf.numbered_sgpr, 6
	.set _Z6partedPKiPf.num_named_barrier, 0
	.set _Z6partedPKiPf.private_seg_size, 0
	.set _Z6partedPKiPf.uses_vcc, 1
	.set _Z6partedPKiPf.uses_flat_scratch, 0
	.set _Z6partedPKiPf.has_dyn_sized_stack, 0
	.set _Z6partedPKiPf.has_recursion, 0
	.set _Z6partedPKiPf.has_indirect_call, 0
	.section	.AMDGPU.csdata,"",@progbits
; Kernel info:
; codeLenInByte = 232
; TotalNumSgprs: 10
; NumVgprs: 4
; NumAgprs: 0
; TotalNumVgprs: 4
; ScratchSize: 0
; MemoryBound: 0
; FloatMode: 240
; IeeeMode: 1
; LDSByteSize: 0 bytes/workgroup (compile time only)
; SGPRBlocks: 1
; VGPRBlocks: 0
; NumSGPRsForWavesPerEU: 10
; NumVGPRsForWavesPerEU: 4
; AccumOffset: 4
; Occupancy: 8
; WaveLimiterHint : 1
; COMPUTE_PGM_RSRC2:SCRATCH_EN: 0
; COMPUTE_PGM_RSRC2:USER_SGPR: 6
; COMPUTE_PGM_RSRC2:TRAP_HANDLER: 0
; COMPUTE_PGM_RSRC2:TGID_X_EN: 1
; COMPUTE_PGM_RSRC2:TGID_Y_EN: 0
; COMPUTE_PGM_RSRC2:TGID_Z_EN: 0
; COMPUTE_PGM_RSRC2:TIDIG_COMP_CNT: 0
; COMPUTE_PGM_RSRC3_GFX90A:ACCUM_OFFSET: 0
; COMPUTE_PGM_RSRC3_GFX90A:TG_SPLIT: 0
	.text
	.protected	_Z7crowdedPKfPf ; -- Begin function _Z7crowdedPKfPf
	.globl	_Z7crowdedPKfPf
	.type	_Z7crowdedPKfPf,@function
_Z7crowdedPKfPf: ; @_Z7crowdedPKfPf
	.loc	0 144 0 ; checks.hip:144:0
	s_mov_b64 s[10:11], s[2:3]
	s_mov_b64 s[8:9], s[0:1]
	.loc	1 10 108 prologue_end ; ./threads.hpp:10:108 @[ checks.hip:145:19 ]
	s_load_dwordx4 s[0:3], s[4:5], 0x0
	.loc	0 149 19 ; checks.hip:149:19
	v_lshlrev_b32_e32 v30, 2, v0
	.loc	0 0 19 is_stmt 0 ; checks.hip:0:19
	s_add_u32 s8, s8, s7
	s_addc_u32 s9, s9, 0
	.loc	0 153 20 is_stmt 1 ; checks.hip:153:20
	s_waitcnt lgkmcnt(0)
	global_load_dwordx4 v[18:21], v30, s[2:3] offset:4
	s_waitcnt vmcnt(0)
	buffer_store_dword v18, off, s[8:11], 0 ; 4-byte Folded Spill
	s_nop 0
	buffer_store_dword v19, off, s[8:11], 0 offset:4 ; 4-byte Folded Spill
	buffer_store_dword v20, off, s[8:11], 0 offset:8 ; 4-byte Folded Spill
	buffer_store_dword v21, off, s[8:11], 0 offset:12 ; 4-byte Folded Spill
	global_load_dwordx4 v[12:15], v30, s[2:3] offset:20
	.loc	0 149 19 ; checks.hip:149:19
	global_load_dwordx4 v[4:7], v30, s[0:1] offset:16
	global_load_dwordx4 v[8:11], v30, s[0:1] offset:96
	.loc	0 153 20 ; checks.hip:153:20
	s_nop 0
	global_load_dwordx4 v[16:19], v30, s[2:3] offset:36
	.loc	0 149 19 ; checks.hip:149:19
	global_load_dwordx4 v[0:3], v30, s[0:1] offset:32
	.loc	0 153 20 ; checks.hip:153:20
	v_mov_b32_e32 v20, v21
	s_waitcnt vmcnt(4)
	v_mov_b32_e32 v21, v12
	v_mov_b32_e32 v22, v13
	v_mov_b32_e32 v23, v14
	.loc	0 153 31 is_stmt 0 ; checks.hip:153:31
	s_waitcnt vmcnt(2)
	v_pk_mul_f32 v[12:13], v[4:5], v[10:11] op_sel:[0,1] op_sel_hi:[1,0]
	.loc	0 153 20 ; checks.hip:153:20
	v_pk_fma_f32 v[20:21], v[4:5], v[10:11], v[20:21] op_sel:[0,1,0] op_sel_hi:[1,0,1]
	v_pk_fma_f32 v[22:23], v[6:7], v[8:9], v[22:23] op_sel:[0,1,0] op_sel_hi:[1,0,1]
	.loc	0 153 31 ; checks.hip:153:31
	v_pk_mul_f32 v[4:5], v[6:7], v[8:9] op_sel:[0,1] op_sel_hi:[1,0]
	.loc	0 149 19 is_stmt 1 ; checks.hip:149:19
	global_load_dwordx4 v[6:9], v30, s[0:1] offset:80
	s_nop 0
	buffer_store_dword v20, off, s[8:11], 0 offset:16 ; 4-byte Folded Spill
	s_nop 0
	buffer_store_dword v21, off, s[8:11], 0 offset:20 ; 4-byte Folded Spill
	buffer_store_dword v22, off, s[8:11], 0 offset:24 ; 4-byte Folded Spill
	buffer_store_dword v23, off, s[8:11], 0 offset:28 ; 4-byte Folded Spill
	.loc	0 153 20 ; checks.hip:153:20
	v_mov_b32_e32 v10, v15
	s_waitcnt vmcnt(6)
	v_mov_b32_e32 v11, v16
	v_mov_b32_e32 v14, v17
	v_mov_b32_e32 v15, v18
	s_waitcnt vmcnt(4)
	v_pk_fma_f32 v[20:21], v[0:1], v[8:9], v[10:11] op_sel:[0,1,0] op_sel_hi:[1,0,1]
	v_pk_fma_f32 v[22:23], v[2:3], v[6:7], v[14:15] op_sel:[0,1,0] op_sel_hi:[1,0,1]
	.loc	0 153 31 is_stmt 0 ; checks.hip:153:31
	v_pk_mul_f32 v[0:1], v[0:1], v[8:9] op_sel:[0,1] op_sel_hi:[1,0]
	v_pk_mul_f32 v[2:3], v[2:3], v[6:7] op_sel:[0,1] op_sel_hi:[1,0]
	.loc	0 153 20 ; checks.hip:153:20
	global_load_dwordx3 v[6:8], v30, s[2:3] offset:52
	s_nop 0
	buffer_store_dword v20, off, s[8:11], 0 offset:32 ; 4-byte Folded Spill
	s_nop 0
	buffer_store_dword v21, off, s[8:11], 0 offset:36 ; 4-byte Folded Spill
	buffer_store_dword v22, off, s[8:11], 0 offset:40 ; 4-byte Folded Spill
	buffer_store_dword v23, off, s[8:11], 0 offset:44 ; 4-byte Folded Spill
	global_load_dwordx4 v[22:25], v30, s[2:3] offset:112
	v_mov_b32_e32 v20, v19
	s_waitcnt vmcnt(5)
	v_mov_b32_e32 v10, v7
	v_mov_b32_e32 v11, v8
	v_mov_b32_e32 v21, v6
	.loc	0 149 19 is_stmt 1 ; checks.hip:149:19
	global_load_dwordx4 v[6:9], v30, s[0:1] offset:48
	global_load_dwordx4 v[14:17], v30, s[0:1] offset:64
	.loc	0 153 20 ; checks.hip:153:20
	s_waitcnt vmcnt(0)
	v_pk_fma_f32 v[18:19], v[6:7], v[16:17], v[20:21] op_sel:[0,1,0] op_sel_hi:[1,0,1]
	v_pk_fma_f32 v[20:21], v[8:9], v[14:15], v[10:11] op_sel:[0,1,0] op_sel_hi:[1,0,1]
	.loc	0 153 31 is_stmt 0 ; checks.hip:153:31
	v_pk_mul_f32 v[10:11], v[6:7], v[16:17] op_sel:[0,1] op_sel_hi:[1,0]
	v_pk_mul_f32 v[14:15], v[8:9], v[14:15] op_sel:[0,1] op_sel_hi:[1,0]
	.loc	0 153 20 ; checks.hip:153:20
	global_load_dwordx4 v[6:9], v30, s[2:3] offset:64
	s_nop 0
	buffer_store_dword v18, off, s[8:11], 0 offset:48 ; 4-byte Folded Spill
	s_nop 0
	buffer_store_dword v19, off, s[8:11], 0 offset:52 ; 4-byte Folded Spill
	buffer_store_dword v20, off, s[8:11], 0 offset:56 ; 4-byte Folded Spill
	buffer_store_dword v21, off, s[8:11], 0 offset:60 ; 4-byte Folded Spill
	s_waitcnt vmcnt(4)
	v_pk_add_f32 v[28:29], v[10:11], v[8:9] op_sel:[1,0] op_sel_hi:[0,1]
	global_load_dwordx4 v[8:11], v30, s[2:3] offset:80
	v_pk_add_f32 v[26:27], v[14:15], v[6:7] op_sel:[1,0] op_sel_hi:[0,1]
	s_waitcnt vmcnt(0)
	v_pk_add_f32 v[8:9], v[2:3], v[8:9] op_sel:[1,0] op_sel_hi:[0,1]
	v_pk_add_f32 v[10:11], v[0:1], v[10:11] op_sel:[1,0] op_sel_hi:[0,1]
	global_load_dwordx4 v[0:3], v30, s[2:3] offset:96
	s_waitcnt vmcnt(0)
	v_pk_add_f32 v[0:1], v[4:5], v[0:1] op_sel:[1,0] op_sel_hi:[0,1]
	.loc	0 149 19 is_stmt 1 ; checks.hip:149:19
	global_load_dwordx4 v[4:7], v30, s[0:1]
	global_load_dwordx4 v[14:17], v30, s[0:1] offset:112
	.loc	0 153 20 ; checks.hip:153:20
	v_pk_add_f32 v[2:3], v[12:13], v[2:3] op_sel:[1,0] op_sel_hi:[0,1]
	.loc	0 153 31 is_stmt 0 ; checks.hip:153:31
	s_waitcnt vmcnt(0)
	v_pk_mul_f32 v[18:19], v[4:5], v[16:17] op_sel:[0,1] op_sel_hi:[1,0]
	.loc	0 153 20 ; checks.hip:153:20
	v_pk_add_f32 v[24:25], v[18:19], v[24:25] op_sel:[1,0] op_sel_hi:[0,1]
	buffer_load_dword v18, off, s[8:11], 0 offset:16 ; 4-byte Folded Reload
	buffer_load_dword v19, off, s[8:11], 0 offset:20 ; 4-byte Folded Reload
	buffer_load_dword v20, off, s[8:11], 0 offset:24 ; 4-byte Folded Reload
	buffer_load_dword v21, off, s[8:11], 0 offset:28 ; 4-byte Folded Reload
	.loc	0 153 31 ; checks.hip:153:31
	v_pk_mul_f32 v[12:13], v[6:7], v[14:15] op_sel:[0,1] op_sel_hi:[1,0]
	.loc	0 153 20 ; checks.hip:153:20
	v_pk_add_f32 v[22:23], v[12:13], v[22:23] op_sel:[1,0] op_sel_hi:[0,1]
	.loc	0 150 20 is_stmt 1 ; checks.hip:150:20
	global_load_dword v12, v30, s[0:1] offset:396
	.loc	0 153 20 ; checks.hip:153:20
	s_nop 0
	global_store_dwordx4 v30, v[0:3], s[2:3] offset:96
	s_waitcnt vmcnt(2)
	global_store_dwordx4 v30, v[18:21], s[2:3] offset:16
	buffer_load_dword v18, off, s[8:11], 0 offset:32 ; 4-byte Folded Reload
	s_nop 0
	buffer_load_dword v19, off, s[8:11], 0 offset:36 ; 4-byte Folded Reload
	buffer_load_dword v20, off, s[8:11], 0 offset:40 ; 4-byte Folded Reload
	buffer_load_dword v21, off, s[8:11], 0 offset:44 ; 4-byte Folded Reload
	s_waitcnt vmcnt(0)
	global_store_dwordx4 v30, v[18:21], s[2:3] offset:32
	buffer_load_dword v18, off, s[8:11], 0 offset:48 ; 4-byte Folded Reload
	s_nop 0
	buffer_load_dword v19, off, s[8:11], 0 offset:52 ; 4-byte Folded Reload
	buffer_load_dword v20, off, s[8:11], 0 offset:56 ; 4-byte Folded Reload
	buffer_load_dword v21, off, s[8:11], 0 offset:60 ; 4-byte Folded Reload
	s_waitcnt vmcnt(0)
	global_store_dwordx4 v30, v[18:21], s[2:3] offset:48
	global_store_dwordx4 v30, v[26:29], s[2:3] offset:64
	global_store_dwordx4 v30, v[8:11], s[2:3] offset:80
	.loc	0 0 20 is_stmt 0 ; checks.hip:0:20
	buffer_load_dword v18, off, s[8:11], 0 ; 4-byte Folded Reload
	s_nop 0
	buffer_load_dword v19, off, s[8:11], 0 offset:4 ; 4-byte Folded Reload
	buffer_load_dword v20, off, s[8:11], 0 offset:8 ; 4-byte Folded Reload
	buffer_load_dword v21, off, s[8:11], 0 offset:12 ; 4-byte Folded Reload
	.loc	1 27 39 is_stmt 1 ; ./threads.hpp:27:39 @[ checks.hip:150:14 ]
	v_mul_f32_e32 v8, v12, v12
	.loc	1 27 51 is_stmt 0 ; ./threads.hpp:27:51 @[ checks.hip:150:14 ]
	v_fmac_f32_e32 v12, 0x3e800000, v8
	.loc	1 27 39 ; ./threads.hpp:27:39 @[ checks.hip:150:14 ]
	v_mul_f32_e32 v0, v12, v12
	.loc	1 27 51 ; ./threads.hpp:27:51 @[ checks.hip:150:14 ]
	v_fmac_f32_e32 v12, 0x3e800000, v0
	.loc	1 27 39 ; ./threads.hpp:27:39 @[ checks.hip:150:14 ]
	v_mul_f32_e32 v0, v12, v12
	.loc	1 27 51 ; ./threads.hpp:27:51 @[ checks.hip:150:14 ]
	v_fmac_f32_e32 v12, 0x3e800000, v0
	.loc	1 27 39 ; ./threads.hpp:27:39 @[ checks.hip:150:14 ]
	v_mul_f32_e32 v0, v12, v12
	.loc	1 27 51 ; ./threads.hpp:27:51 @[ checks.hip:150:14 ]
	v_fmac_f32_e32 v12, 0x3e800000, v0
	.loc	1 27 39 ; ./threads.hpp:27:39 @[ checks.hip:150:14 ]
	v_mul_f32_e32 v0, v12, v12
	.loc	1 27 51 ; ./threads.hpp:27:51 @[ checks.hip:150:14 ]
	v_fmac_f32_e32 v12, 0x3e800000, v0
	.loc	1 27 39 ; ./threads.hpp:27:39 @[ checks.hip:150:14 ]
	v_mul_f32_e32 v0, v12, v12
	.loc	1 27 51 ; ./threads.hpp:27:51 @[ checks.hip:150:14 ]
	v_fmac_f32_e32 v12, 0x3e800000, v0
	.loc	1 27 39 ; ./threads.hpp:27:39 @[ checks.hip:150:14 ]
	v_mul_f32_e32 v0, v12, v12
	.loc	1 27 51 ; ./threads.hpp:27:51 @[ checks.hip:150:14 ]
	v_fmac_f32_e32 v12, 0x3e800000, v0
	.loc	1 27 39 ; ./threads.hpp:27:39 @[ checks.hip:150:14 ]
	v_mul_f32_e32 v0, v12, v12
	.loc	1 27 51 ; ./threads.hpp:27:51 @[ checks.hip:150:14 ]
	v_fmac_f32_e32 v12, 0x3e800000, v0
	.loc	1 27 39 ; ./threads.hpp:27:39 @[ checks.hip:150:14 ]
	v_mul_f32_e32 v0, v12, v12
	.loc	1 27 51 ; ./threads.hpp:27:51 @[ checks.hip:150:14 ]
	v_fmac_f32_e32 v12, 0x3e800000, v0
	.loc	0 153 20 is_stmt 1 ; checks.hip:153:20
	s_waitcnt vmcnt(3)
	v_mov_b32_e32 v13, v18
	s_waitcnt vmcnt(2)
	v_mov_b32_e32 v8, v19
	s_waitcnt vmcnt(1)
	v_mov_b32_e32 v9, v20
	v_pk_fma_f32 v[2:3], v[6:7], v[14:15], v[8:9] op_sel:[0,1,0] op_sel_hi:[1,0,1]
	v_pk_fma_f32 v[0:1], v[4:5], v[16:17], v[12:13] op_sel:[0,1,0] op_sel_hi:[1,0,1]
	global_store_dwordx4 v30, v[0:3], s[2:3]
	global_store_dwordx4 v30, v[22:25], s[2:3] offset:112
	.loc	0 154 1 ; checks.hip:154:1
	s_endpgm
	.section	.rodata,"a",@progbits
	.amdhsa_kernel _Z7crowdedPKfPf
		.amdhsa_group_segment_fixed_size 0
		.amdhsa_private_segment_fixed_size 68
		.amdhsa_kernarg_size 16
		.amdhsa_user_sgpr_count 6
		.amdhsa_user_sgpr_private_segment_buffer 1
		.amdhsa_user_sgpr_dispatch_ptr 0
		.amdhsa_user_sgpr_queue_ptr 0
		.amdhsa_user_sgpr_kernarg_segment_ptr 1
		.amdhsa_user_sgpr_dispatch_id 0
		.amdhsa_user_sgpr_flat_scratch_init 0
		.amdhsa_user_sgpr_kernarg_preload_length 0
		.amdhsa_user_sgpr_kernarg_preload_offset 0
		.amdhsa_user_sgpr_private_segment_size 0
		.amdhsa_uses_dynamic_stack 0
		.amdhsa_system_sgpr_private_segment_wavefront_offset 1
		.amdhsa_system_sgpr_workgroup_id_x 1
		.amdhsa_system_sgpr_workgroup_id_y 0
		.amdhsa_system_sgpr_workgroup_id_z 0
		.amdhsa_system_sgpr_workgroup_info 0
		.amdhsa_system_vgpr_workitem_id 0
		.amdhsa_next_free_vgpr 31
		.amdhsa_next_free_sgpr 12
		.amdhsa_accum_offset 32
		.amdhsa_reserve_vcc 0
		.amdhsa_reserve_flat_scratch 0
		.amdhsa_float_round_mode_32 0
		.amdhsa_float_round_mode_16_64 0
		.amdhsa_float_denorm_mode_32 3
		.amdhsa_float_denorm_mode_16_64 3
		.amdhsa_dx10_clamp 1
		.amdhsa_ieee_mode 1
		.amdhsa_fp16_overflow 0
		.amdhsa_tg_split 0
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
	.set _Z7crowdedPKfPf.num_vgpr, 31
	.set _Z7crowdedPKfPf.num_agpr, 0
	.set _Z7crowdedPKfPf.numbered_sgpr, 12
	.set _Z7crowdedPKfPf.num_named_barrier, 0
	.set _Z7crowdedPKfPf.private_seg_size, 68
	.set _Z7crowdedPKfPf.uses_vcc, 0
	.set _Z7crowdedPKfPf.uses_flat_scratch, 0
	.set _Z7crowdedPKfPf.has_dyn_sized_stack, 0
	.set _Z7crowdedPKfPf.has_recursion, 0
	.set _Z7crowdedPKfPf.has_indirect_call, 0
	.section	.AMDGPU.csdata,"",@progbits
; Kernel info:
; codeLenInByte = 968
; TotalNumSgprs: 16
; NumVgprs: 31
; NumAgprs: 0
; TotalNumVgprs: 31
; ScratchSize: 68
; MemoryBound: 0
; FloatMode: 240
; IeeeMode: 1
; LDSByteSize: 0 bytes/workgroup (compile time only)
; SGPRBlocks: 1
; VGPRBlocks: 3
; NumSGPRsForWavesPerEU: 16
; NumVGPRsForWavesPerEU: 31
; AccumOffset: 32
; Occupancy: 8
; WaveLimiterHint : 0
; COMPUTE_PGM_RSRC2:SCRATCH_EN: 1
; COMPUTE_PGM_RSRC2:USER_SGPR: 6
; COMPUTE_PGM_RSRC2:TRAP_HANDLER: 0
; COMPUTE_PGM_RSRC2:TGID_X_EN: 1
; COMPUTE_PGM_RSRC2:TGID_Y_EN: 0
; COMPUTE_PGM_RSRC2:TGID_Z_EN: 0
; COMPUTE_PGM_RSRC2:TIDIG_COMP_CNT: 0
; COMPUTE_PGM_RSRC3_GFX90A:ACCUM_OFFSET: 7
; COMPUTE_PGM_RSRC3_GFX90A:TG_SPLIT: 0
	.text
	.fill 256, 4, 3212836864
	.section	.AMDGPU.gpr_maximums,"",@progbits
	.set amdgpu.max_num_vgpr, 1
	.set amdgpu.max_num_agpr, 0
	.set amdgpu.max_num_sgpr, 32
	.set amdgpu.max_num_named_barrier, 0
	.text
	.type	__hip_cuid_ba18fb5480323332,@object ; @__hip_cuid_ba18fb5480323332
	.section	.bss,"aw",@nobits
	.globl	__hip_cuid_ba18fb5480323332
__hip_cuid_ba18fb5480323332:
	.byte	0 ; 0x0
	.size	__hip_cuid_ba18fb5480323332, 1

	.ident	"Ubuntu clang version 22.1.8 (1ubuntu1)"
	.section	".note.GNU-stack","",@progbits
	.addrsig
	.addrsig_sym __hip_cuid_ba18fb5480323332
	.amdgpu_metadata
---
amdhsa.kernels:
  - .agpr_count:     0
    .args:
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
    .sgpr_count:     10
    .sgpr_spill_count: 0
    .symbol:         _Z6halvesPf.kd
    .uniform_work_group_size: 1
    .uses_dynamic_stack: false
    .vgpr_count:     5
    .vgpr_spill_count: 0
    .wavefront_size: 64
  - .agpr_count:     0
    .args:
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
    .sgpr_count:     12
    .sgpr_spill_count: 0
    .symbol:         _Z6roundsPKiPf.kd
    .uniform_work_group_size: 1
    .uses_dynamic_stack: false
    .vgpr_count:     9
    .vgpr_spill_count: 0
    .wavefront_size: 64
  - .agpr_count:     0
    .args:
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
    .sgpr_count:     10
    .sgpr_spill_count: 0
    .symbol:         _Z5earlyPKfPf.kd
    .uniform_work_group_size: 1
    .uses_dynamic_stack: false
    .vgpr_count:     3
    .vgpr_spill_count: 0
    .wavefront_size: 64
  - .agpr_count:     0
    .args:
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
    .sgpr_count:     10
    .sgpr_spill_count: 0
    .symbol:         _Z5apartPf.kd
    .uniform_work_group_size: 1
    .uses_dynamic_stack: false
    .vgpr_count:     7
    .vgpr_spill_count: 0
    .wavefront_size: 64
  - .agpr_count:     0
    .args:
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
    .sgpr_count:     11
    .sgpr_spill_count: 0
    .symbol:         _Z5casesPi.kd
    .uniform_work_group_size: 1
    .uses_dynamic_stack: false
    .vgpr_count:     8
    .vgpr_spill_count: 0
    .wavefront_size: 64
  - .agpr_count:     0
    .args:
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
    .sgpr_count:     10
    .sgpr_spill_count: 0
    .symbol:         _Z7by_warpPKfPf.kd
    .uniform_work_group_size: 1
    .uses_dynamic_stack: false
    .vgpr_count:     5
    .vgpr_spill_count: 0
    .wavefront_size: 64
  - .agpr_count:     0
    .args:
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
    .sgpr_count:     12
    .sgpr_spill_count: 0
    .symbol:         _Z10first_comePiPf.kd
    .uniform_work_group_size: 1
    .uses_dynamic_stack: false
    .vgpr_count:     3
    .vgpr_spill_count: 0
    .wavefront_size: 64
  - .agpr_count:     0
    .args:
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
    .sgpr_count:     37
    .sgpr_spill_count: 0
    .symbol:         _Z5callsPfi.kd
    .uniform_work_group_size: 1
    .uses_dynamic_stack: false
    .vgpr_count:     5
    .vgpr_spill_count: 0
    .wavefront_size: 64
  - .agpr_count:     0
    .args:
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
    .sgpr_count:     12
    .sgpr_spill_count: 0
    .symbol:         _Z5laterPKfPf.kd
    .uniform_work_group_size: 1
    .uses_dynamic_stack: false
    .vgpr_count:     3
    .vgpr_spill_count: 0
    .wavefront_size: 64
  - .agpr_count:     0
    .args:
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
    .sgpr_count:     12
    .sgpr_spill_count: 0
    .symbol:         _Z8togetherPfPKii.kd
    .uniform_work_group_size: 1
    .uses_dynamic_stack: false
    .vgpr_count:     7
    .vgpr_spill_count: 0
    .wavefront_size: 64
  - .agpr_count:     0
    .args:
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
    .sgpr_count:     10
    .sgpr_spill_count: 0
    .symbol:         _Z6partedPKiPf.kd
    .uniform_work_group_size: 1
    .uses_dynamic_stack: false
    .vgpr_count:     4
    .vgpr_spill_count: 0
    .wavefront_size: 64
  - .agpr_count:     0
    .args:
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
    .private_segment_fixed_size: 68
    .sgpr_count:     16
    .sgpr_spill_count: 0
    .symbol:         _Z7crowdedPKfPf.kd
    .uniform_work_group_size: 1
    .uses_dynamic_stack: false
    .vgpr_count:     31
    .vgpr_spill_count: 16
    .wavefront_size: 64
amdhsa.target:   amdgcn-amd-amdhsa--gfx90a
amdhsa.version:
  - 1
  - 2
...

	.end_amdgpu_metadata
