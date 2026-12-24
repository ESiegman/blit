; ModuleID = 'race.hip'
source_filename = "race.hip"
target datalayout = "e-m:e-p:64:64-p1:64:64-p2:32:32-p3:32:32-p4:64:64-p5:32:32-p6:32:32-p7:160:256:256:32-p8:128:128:128:48-p9:192:256:256:32-i64:64-v16:16-v24:32-v32:32-v48:64-v96:128-v192:256-v256:256-v512:512-v1024:1024-v2048:2048-n32:64-S32-A5-G1-ni:7:8:9"
target triple = "amdgcn-amd-amdhsa"

%struct.Pair = type { ptr, ptr }

@__hip_cuid_eccc88c63efe87ba = addrspace(1) global i8 0
@llvm.compiler.used = appending addrspace(1) global [1 x ptr] [ptr addrspacecast (ptr addrspace(1) @__hip_cuid_eccc88c63efe87ba to ptr)], section "llvm.metadata"

; Function Attrs: mustprogress nofree norecurse nosync nounwind willreturn memory(argmem: readwrite)
define protected amdgpu_kernel void @_Z5saxpyfPKfPfi(float noundef %0, ptr addrspace(1) noundef readonly captures(none) %1, ptr addrspace(1) noundef captures(none) %2, i32 noundef %3) local_unnamed_addr #0 !dbg !19 {
  %5 = tail call i32 @llvm.amdgcn.workitem.id.x(), !dbg !22
  %6 = tail call i32 @llvm.amdgcn.workgroup.id.x(), !dbg !28
  %7 = tail call ptr addrspace(4) @llvm.amdgcn.implicitarg.ptr(), !dbg !33
  %8 = getelementptr inbounds nuw i8, ptr addrspace(4) %7, i64 12, !dbg !33
  %9 = load i16, ptr addrspace(4) %8, align 4, !dbg !33, !tbaa !38
  %10 = zext i16 %9 to i32, !dbg !33
  %11 = mul i32 %6, %10, !dbg !40
  %12 = add i32 %11, %5, !dbg !41
  %13 = icmp slt i32 %12, %3, !dbg !42
  br i1 %13, label %14, label %22, !dbg !42

14:                                               ; preds = %4
  %15 = sext i32 %12 to i64, !dbg !43
  %16 = getelementptr inbounds float, ptr addrspace(1) %2, i64 %15, !dbg !43
  %17 = load float, ptr addrspace(1) %16, align 4, !dbg !43, !tbaa !44
  %18 = getelementptr inbounds float, ptr addrspace(1) %1, i64 %15, !dbg !46
  %19 = load float, ptr addrspace(1) %18, align 4, !dbg !46, !tbaa !44
  %20 = fmul contract float %0, %19, !dbg !47
  %21 = fadd contract float %17, %20, !dbg !48
  store float %21, ptr addrspace(1) %16, align 4, !dbg !49, !tbaa !44
  br label %22, !dbg !50

22:                                               ; preds = %14, %4
  ret void, !dbg !51
}

; Function Attrs: mustprogress nofree norecurse nosync nounwind willreturn memory(readwrite, inaccessiblemem: none, target_mem0: none, target_mem1: none)
define protected amdgpu_kernel void @_Z5twice4Pairi(ptr addrspace(4) noundef readonly byref(%struct.Pair) align 8 captures(none) %0, i32 noundef %1) local_unnamed_addr #1 !dbg !52 {
  %3 = tail call i32 @llvm.amdgcn.workitem.id.x(), !dbg !53
  %4 = icmp slt i32 %3, %1, !dbg !56
  br i1 %4, label %5, label %16, !dbg !56

5:                                                ; preds = %2
  %6 = zext nneg i32 %3 to i64, !dbg !53
  %7 = getelementptr inbounds nuw i8, ptr addrspace(4) %0, i64 8
  %8 = load ptr, ptr addrspace(4) %7, align 8
  %9 = addrspacecast ptr %8 to ptr addrspace(1)
  %10 = load ptr, ptr addrspace(4) %0, align 8
  %11 = addrspacecast ptr %10 to ptr addrspace(1)
  %12 = getelementptr inbounds nuw float, ptr addrspace(1) %9, i64 %6, !dbg !57
  %13 = load float, ptr addrspace(1) %12, align 4, !dbg !57, !tbaa !44
  %14 = fmul contract float %13, 2.000000e+00, !dbg !58
  %15 = getelementptr inbounds nuw float, ptr addrspace(1) %11, i64 %6, !dbg !59
  store float %14, ptr addrspace(1) %15, align 4, !dbg !60, !tbaa !44
  br label %16, !dbg !59

16:                                               ; preds = %5, %2
  ret void, !dbg !61
}

; Function Attrs: mustprogress nofree norecurse nosync nounwind memory(argmem: readwrite)
define protected amdgpu_kernel void @_Z5totalPfS_i(ptr addrspace(1) noundef readonly captures(none) %0, ptr addrspace(1) noundef writeonly captures(none) %1, i32 noundef %2) local_unnamed_addr #2 !dbg !62 {
  %4 = tail call i32 @llvm.amdgcn.workitem.id.x(), !dbg !63
  %5 = icmp eq i32 %4, 0, !dbg !66
  br i1 %5, label %6, label %19, !dbg !66

6:                                                ; preds = %3
  %7 = icmp sgt i32 %2, 0, !dbg !67
  br i1 %7, label %10, label %8, !dbg !68

8:                                                ; preds = %10, %6
  %9 = phi float [ 0.000000e+00, %6 ], [ %16, %10 ], !dbg !69
  store float %9, ptr addrspace(1) %1, align 4, !dbg !70, !tbaa !44
  br label %19, !dbg !71

10:                                               ; preds = %6, %10
  %11 = phi i32 [ %17, %10 ], [ 0, %6 ]
  %12 = phi float [ %16, %10 ], [ 0.000000e+00, %6 ]
  %13 = zext nneg i32 %11 to i64, !dbg !72
  %14 = getelementptr inbounds nuw float, ptr addrspace(1) %0, i64 %13, !dbg !72
  %15 = load float, ptr addrspace(1) %14, align 4, !dbg !72, !tbaa !44
  %16 = fadd contract float %12, %15, !dbg !73
  %17 = add nuw nsw i32 %11, 1, !dbg !74
  %18 = icmp eq i32 %17, %2, !dbg !67
  br i1 %18, label %8, label %10, !dbg !68, !llvm.loop !75

19:                                               ; preds = %3, %8
  ret void, !dbg !71
}

; Function Attrs: mustprogress nocallback nofree nosync nounwind speculatable willreturn memory(none)
declare noundef range(i32 0, 1024) i32 @llvm.amdgcn.workitem.id.x() #3

; Function Attrs: mustprogress nocallback nofree nosync nounwind speculatable willreturn memory(none)
declare noundef align 4 ptr addrspace(4) @llvm.amdgcn.implicitarg.ptr() #3

; Function Attrs: mustprogress nocallback nofree nosync nounwind speculatable willreturn memory(none)
declare noundef i32 @llvm.amdgcn.workgroup.id.x() #3

attributes #0 = { mustprogress nofree norecurse nosync nounwind willreturn memory(argmem: readwrite) "amdgpu-flat-work-group-size"="1,1024" "amdgpu-no-cluster-id-x" "amdgpu-no-cluster-id-y" "amdgpu-no-cluster-id-z" "amdgpu-no-completion-action" "amdgpu-no-default-queue" "amdgpu-no-dispatch-id" "amdgpu-no-dispatch-ptr" "amdgpu-no-flat-scratch-init" "amdgpu-no-heap-ptr" "amdgpu-no-hostcall-ptr" "amdgpu-no-lds-kernel-id" "amdgpu-no-multigrid-sync-arg" "amdgpu-no-queue-ptr" "amdgpu-no-workgroup-id-x" "amdgpu-no-workgroup-id-y" "amdgpu-no-workgroup-id-z" "amdgpu-no-workitem-id-x" "amdgpu-no-workitem-id-y" "amdgpu-no-workitem-id-z" "no-trapping-math"="true" "stack-protector-buffer-size"="8" "target-cpu"="gfx1100" "target-features"="+16-bit-insts,+atomic-fadd-rtn-insts,+atomic-fmin-fmax-global-f32,+ci-insts,+cube-insts,+cvt-pknorm-vop2-insts,+dl-insts,+dot10-insts,+dot12-insts,+dot5-insts,+dot7-insts,+dot8-insts,+dot9-insts,+dpp,+gfx10-3-insts,+gfx10-insts,+gfx11-insts,+gfx8-insts,+gfx9-insts,+lerp-inst,+qsad-insts,+sad-insts,+wavefrontsize32" "uniform-work-group-size"="true" }
attributes #1 = { mustprogress nofree norecurse nosync nounwind willreturn memory(readwrite, inaccessiblemem: none, target_mem0: none, target_mem1: none) "amdgpu-flat-work-group-size"="1,1024" "amdgpu-no-cluster-id-x" "amdgpu-no-cluster-id-y" "amdgpu-no-cluster-id-z" "amdgpu-no-completion-action" "amdgpu-no-default-queue" "amdgpu-no-dispatch-id" "amdgpu-no-dispatch-ptr" "amdgpu-no-flat-scratch-init" "amdgpu-no-heap-ptr" "amdgpu-no-hostcall-ptr" "amdgpu-no-implicitarg-ptr" "amdgpu-no-lds-kernel-id" "amdgpu-no-multigrid-sync-arg" "amdgpu-no-queue-ptr" "amdgpu-no-workgroup-id-x" "amdgpu-no-workgroup-id-y" "amdgpu-no-workgroup-id-z" "amdgpu-no-workitem-id-x" "amdgpu-no-workitem-id-y" "amdgpu-no-workitem-id-z" "no-trapping-math"="true" "stack-protector-buffer-size"="8" "target-cpu"="gfx1100" "target-features"="+16-bit-insts,+atomic-fadd-rtn-insts,+atomic-fmin-fmax-global-f32,+ci-insts,+cube-insts,+cvt-pknorm-vop2-insts,+dl-insts,+dot10-insts,+dot12-insts,+dot5-insts,+dot7-insts,+dot8-insts,+dot9-insts,+dpp,+gfx10-3-insts,+gfx10-insts,+gfx11-insts,+gfx8-insts,+gfx9-insts,+lerp-inst,+qsad-insts,+sad-insts,+wavefrontsize32" "uniform-work-group-size"="true" }
attributes #2 = { mustprogress nofree norecurse nosync nounwind memory(argmem: readwrite) "amdgpu-flat-work-group-size"="1,1024" "amdgpu-no-cluster-id-x" "amdgpu-no-cluster-id-y" "amdgpu-no-cluster-id-z" "amdgpu-no-completion-action" "amdgpu-no-default-queue" "amdgpu-no-dispatch-id" "amdgpu-no-dispatch-ptr" "amdgpu-no-flat-scratch-init" "amdgpu-no-heap-ptr" "amdgpu-no-hostcall-ptr" "amdgpu-no-implicitarg-ptr" "amdgpu-no-lds-kernel-id" "amdgpu-no-multigrid-sync-arg" "amdgpu-no-queue-ptr" "amdgpu-no-workgroup-id-x" "amdgpu-no-workgroup-id-y" "amdgpu-no-workgroup-id-z" "amdgpu-no-workitem-id-x" "amdgpu-no-workitem-id-y" "amdgpu-no-workitem-id-z" "no-trapping-math"="true" "stack-protector-buffer-size"="8" "target-cpu"="gfx1100" "target-features"="+16-bit-insts,+atomic-fadd-rtn-insts,+atomic-fmin-fmax-global-f32,+ci-insts,+cube-insts,+cvt-pknorm-vop2-insts,+dl-insts,+dot10-insts,+dot12-insts,+dot5-insts,+dot7-insts,+dot8-insts,+dot9-insts,+dpp,+gfx10-3-insts,+gfx10-insts,+gfx11-insts,+gfx8-insts,+gfx9-insts,+lerp-inst,+qsad-insts,+sad-insts,+wavefrontsize32" "uniform-work-group-size"="true" }
attributes #3 = { mustprogress nocallback nofree nosync nounwind speculatable willreturn memory(none) }

!llvm.dbg.cu = !{!0}
!llvm.module.flags = !{!2, !3, !4, !5, !6, !7}
!llvm.ident = !{!8, !9}
!llvm.errno.tbaa = !{!10, !14}
!opencl.ocl.version = !{!18}

!0 = distinct !DICompileUnit(language: DW_LANG_C_plus_plus_14, file: !1, producer: "Ubuntu clang version 22.1.8 (1ubuntu1)", isOptimized: true, runtimeVersion: 0, emissionKind: LineTablesOnly, splitDebugInlining: false, nameTableKind: None)
!1 = !DIFile(filename: "race.hip", directory: "/p", checksumkind: CSK_MD5, checksum: "4b90cbd1bbcf793265ffe68db1414c51")
!2 = !{i32 1, !"amdhsa_code_object_version", i32 600}
!3 = !{i32 1, !"amdgpu_printf_kind", !"hostcall"}
!4 = !{i32 7, !"Dwarf Version", i32 5}
!5 = !{i32 2, !"Debug Info Version", i32 3}
!6 = !{i32 1, !"wchar_size", i32 4}
!7 = !{i32 8, !"PIC Level", i32 2}
!8 = !{!"Ubuntu clang version 22.1.8 (1ubuntu1)"}
!9 = !{!"Ubuntu clang version 22.1.5 (1ubuntu1)"}
!10 = !{!11, !11, i64 0}
!11 = !{!"int", !12, i64 0}
!12 = !{!"omnipotent char", !13, i64 0}
!13 = !{!"Simple C++ TBAA"}
!14 = !{!15, !15, i64 0}
!15 = !{!"int", !16, i64 0}
!16 = !{!"omnipotent char", !17, i64 0}
!17 = !{!"Simple C/C++ TBAA"}
!18 = !{i32 2, i32 0}
!19 = distinct !DISubprogram(name: "saxpy", scope: !1, file: !1, line: 18, type: !20, scopeLine: 18, flags: DIFlagPrototyped | DIFlagAllCallsDescribed, spFlags: DISPFlagDefinition | DISPFlagOptimized, unit: !0)
!20 = !DISubroutineType(types: !21)
!21 = !{}
!22 = !DILocation(line: 248, column: 59, scope: !23, inlinedAt: !25)
!23 = distinct !DISubprogram(name: "__hip_get_thread_idx_x", scope: !24, file: !24, line: 248, type: !20, scopeLine: 248, flags: DIFlagPrototyped | DIFlagAllCallsDescribed, spFlags: DISPFlagLocalToUnit | DISPFlagDefinition | DISPFlagOptimized, unit: !0)
!24 = !DIFile(filename: "/usr/include/hip/amd_detail/amd_hip_runtime.h", directory: "", checksumkind: CSK_MD5, checksum: "e1e2844c29b46b290fe1912868fc4e78")
!25 = distinct !DILocation(line: 299, column: 36, scope: !26, inlinedAt: !27)
!26 = distinct !DISubprogram(name: "__get_x", scope: !24, file: !24, line: 299, type: !20, scopeLine: 299, flags: DIFlagPrototyped | DIFlagAllCallsDescribed, spFlags: DISPFlagLocalToUnit | DISPFlagDefinition | DISPFlagOptimized, unit: !0)
!27 = distinct !DILocation(line: 19, column: 13, scope: !19)
!28 = !DILocation(line: 253, column: 58, scope: !29, inlinedAt: !30)
!29 = distinct !DISubprogram(name: "__hip_get_block_idx_x", scope: !24, file: !24, line: 253, type: !20, scopeLine: 253, flags: DIFlagPrototyped | DIFlagAllCallsDescribed, spFlags: DISPFlagLocalToUnit | DISPFlagDefinition | DISPFlagOptimized, unit: !0)
!30 = distinct !DILocation(line: 308, column: 27, scope: !31, inlinedAt: !32)
!31 = distinct !DISubprogram(name: "__get_x", scope: !24, file: !24, line: 308, type: !20, scopeLine: 308, flags: DIFlagPrototyped | DIFlagAllCallsDescribed, spFlags: DISPFlagDefinition | DISPFlagOptimized, unit: !0)
!32 = distinct !DILocation(line: 19, column: 27, scope: !19)
!33 = !DILocation(line: 258, column: 58, scope: !34, inlinedAt: !35)
!34 = distinct !DISubprogram(name: "__hip_get_block_dim_x", scope: !24, file: !24, line: 258, type: !20, scopeLine: 258, flags: DIFlagPrototyped | DIFlagAllCallsDescribed, spFlags: DISPFlagLocalToUnit | DISPFlagDefinition | DISPFlagOptimized, unit: !0)
!35 = distinct !DILocation(line: 317, column: 36, scope: !36, inlinedAt: !37)
!36 = distinct !DISubprogram(name: "__get_x", scope: !24, file: !24, line: 317, type: !20, scopeLine: 317, flags: DIFlagPrototyped | DIFlagAllCallsDescribed, spFlags: DISPFlagLocalToUnit | DISPFlagDefinition | DISPFlagOptimized, unit: !0)
!37 = distinct !DILocation(line: 19, column: 40, scope: !19)
!38 = !{!39, !39, i64 0}
!39 = !{!"short", !16, i64 0}
!40 = !DILocation(line: 19, column: 38, scope: !19)
!41 = !DILocation(line: 19, column: 25, scope: !19)
!42 = !DILocation(line: 20, column: 11, scope: !19)
!43 = !DILocation(line: 21, column: 24, scope: !19)
!44 = !{!45, !45, i64 0}
!45 = !{!"float", !12, i64 0}
!46 = !DILocation(line: 22, column: 20, scope: !19)
!47 = !DILocation(line: 22, column: 18, scope: !19)
!48 = !DILocation(line: 22, column: 25, scope: !19)
!49 = !DILocation(line: 22, column: 14, scope: !19)
!50 = !DILocation(line: 23, column: 5, scope: !19)
!51 = !DILocation(line: 24, column: 1, scope: !19)
!52 = distinct !DISubprogram(name: "twice", scope: !1, file: !1, line: 25, type: !20, scopeLine: 25, flags: DIFlagPrototyped | DIFlagAllCallsDescribed, spFlags: DISPFlagDefinition | DISPFlagOptimized, unit: !0)
!53 = !DILocation(line: 248, column: 59, scope: !23, inlinedAt: !54)
!54 = distinct !DILocation(line: 299, column: 36, scope: !26, inlinedAt: !55)
!55 = distinct !DILocation(line: 26, column: 13, scope: !52)
!56 = !DILocation(line: 27, column: 11, scope: !52)
!57 = !DILocation(line: 27, column: 31, scope: !52)
!58 = !DILocation(line: 27, column: 29, scope: !52)
!59 = !DILocation(line: 27, column: 16, scope: !52)
!60 = !DILocation(line: 27, column: 25, scope: !52)
!61 = !DILocation(line: 28, column: 1, scope: !52)
!62 = distinct !DISubprogram(name: "total", scope: !1, file: !1, line: 29, type: !20, scopeLine: 29, flags: DIFlagPrototyped | DIFlagAllCallsDescribed, spFlags: DISPFlagDefinition | DISPFlagOptimized, unit: !0)
!63 = !DILocation(line: 248, column: 59, scope: !23, inlinedAt: !64)
!64 = distinct !DILocation(line: 299, column: 36, scope: !26, inlinedAt: !65)
!65 = distinct !DILocation(line: 30, column: 9, scope: !62)
!66 = !DILocation(line: 30, column: 9, scope: !62)
!67 = !DILocation(line: 32, column: 23, scope: !62)
!68 = !DILocation(line: 32, column: 5, scope: !62)
!69 = !DILocation(line: 0, scope: !62)
!70 = !DILocation(line: 33, column: 10, scope: !62)
!71 = !DILocation(line: 34, column: 1, scope: !62)
!72 = !DILocation(line: 32, column: 40, scope: !62)
!73 = !DILocation(line: 32, column: 37, scope: !62)
!74 = !DILocation(line: 32, column: 28, scope: !62)
!75 = distinct !{!75, !68, !76, !77, !78}
!76 = !DILocation(line: 32, column: 48, scope: !62)
!77 = !{!"llvm.loop.mustprogress"}
!78 = !{!"llvm.loop.unroll.disable"}
