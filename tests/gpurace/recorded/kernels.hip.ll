; ModuleID = 'kernels.hip'
source_filename = "kernels.hip"
target datalayout = "e-m:e-p:64:64-p1:64:64-p2:32:32-p3:32:32-p4:64:64-p5:32:32-p6:32:32-p7:160:256:256:32-p8:128:128:128:48-p9:192:256:256:32-i64:64-v16:16-v24:32-v32:32-v48:64-v96:128-v192:256-v256:256-v512:512-v1024:1024-v2048:2048-n32:64-S32-A5-G1-ni:7:8:9"
target triple = "amdgcn-amd-amdhsa"

%struct.View = type { ptr, ptr, i32 }

@counter.managed = protected addrspace(1) externally_initialized global i32 0, align 4
@counter = protected addrspace(1) externally_initialized global ptr addrspace(1) null
@__hip_cuid_d839de479f32fd98 = addrspace(1) global i8 0
@llvm.compiler.used = appending addrspace(1) global [3 x ptr] [ptr addrspacecast (ptr addrspace(1) @__hip_cuid_d839de479f32fd98 to ptr), ptr addrspacecast (ptr addrspace(1) @counter to ptr), ptr addrspacecast (ptr addrspace(1) @counter.managed to ptr)], section "llvm.metadata"

; Function Attrs: mustprogress nofree norecurse nosync nounwind willreturn memory(argmem: readwrite)
define protected amdgpu_kernel void @_Z10only_readsPfS_i(ptr addrspace(1) noundef readonly captures(none) %0, ptr addrspace(1) noundef writeonly captures(none) %1, i32 noundef %2) local_unnamed_addr #0 !dbg !19 {
  %4 = tail call i32 @llvm.amdgcn.workitem.id.x(), !dbg !22
  %5 = icmp slt i32 %4, %2, !dbg !28
  br i1 %5, label %6, label %12, !dbg !28

6:                                                ; preds = %3
  %7 = zext nneg i32 %4 to i64, !dbg !22
  %8 = getelementptr inbounds nuw float, ptr addrspace(1) %0, i64 %7, !dbg !29
  %9 = load float, ptr addrspace(1) %8, align 4, !dbg !29, !tbaa !32
  %10 = fmul contract float %9, 5.000000e-01, !dbg !34
  %11 = getelementptr inbounds nuw float, ptr addrspace(1) %1, i64 %7, !dbg !35
  store float %10, ptr addrspace(1) %11, align 4, !dbg !36, !tbaa !32
  br label %12, !dbg !35

12:                                               ; preds = %6, %3
  ret void, !dbg !37
}

; Function Attrs: mustprogress nofree norecurse nosync nounwind willreturn memory(readwrite, inaccessiblemem: none, target_mem0: none, target_mem1: none)
define protected amdgpu_kernel void @_Z16through_a_struct4Viewf(ptr addrspace(4) noundef readonly byref(%struct.View) align 8 captures(none) %0, float noundef %1) local_unnamed_addr #1 !dbg !38 {
  %3 = getelementptr inbounds nuw i8, ptr addrspace(4) %0, i64 16
  %4 = load i32, ptr addrspace(4) %3, align 8
  %5 = tail call i32 @llvm.amdgcn.workitem.id.x(), !dbg !39
  %6 = icmp slt i32 %5, %4, !dbg !42
  br i1 %6, label %7, label %18, !dbg !42

7:                                                ; preds = %2
  %8 = zext nneg i32 %5 to i64, !dbg !39
  %9 = getelementptr inbounds nuw i8, ptr addrspace(4) %0, i64 8
  %10 = load ptr, ptr addrspace(4) %9, align 8
  %11 = addrspacecast ptr %10 to ptr addrspace(1)
  %12 = load ptr, ptr addrspace(4) %0, align 8
  %13 = addrspacecast ptr %12 to ptr addrspace(1)
  %14 = getelementptr inbounds nuw float, ptr addrspace(1) %11, i64 %8, !dbg !43
  %15 = load float, ptr addrspace(1) %14, align 4, !dbg !43, !tbaa !32
  %16 = fmul contract float %1, %15, !dbg !44
  %17 = getelementptr inbounds nuw float, ptr addrspace(1) %13, i64 %8, !dbg !45
  store float %16, ptr addrspace(1) %17, align 4, !dbg !46, !tbaa !32
  br label %18, !dbg !45

18:                                               ; preds = %7, %2
  %19 = icmp eq i32 %5, 0, !dbg !47
  br i1 %19, label %20, label %22, !dbg !47

20:                                               ; preds = %18
  %21 = load ptr addrspace(1), ptr addrspace(1) @counter, align 8
  store i32 1, ptr addrspace(1) %21, align 4, !dbg !48, !tbaa !10
  br label %22, !dbg !49

22:                                               ; preds = %20, %18
  ret void, !dbg !50
}

; Function Attrs: mustprogress nofree norecurse nounwind willreturn memory(argmem: readwrite)
define protected amdgpu_kernel void @_Z6countsPiPKi(ptr addrspace(1) noundef captures(none) %0, ptr addrspace(1) noundef readonly captures(none) %1) local_unnamed_addr #2 !dbg !51 {
  %3 = tail call i32 @llvm.amdgcn.workitem.id.x(), !dbg !52
  %4 = zext nneg i32 %3 to i64, !dbg !52
  %5 = getelementptr inbounds nuw i32, ptr addrspace(1) %1, i64 %4, !dbg !55
  %6 = load i32, ptr addrspace(1) %5, align 4, !dbg !55, !tbaa !10
  %7 = sext i32 %6 to i64, !dbg !56
  %8 = getelementptr inbounds i32, ptr addrspace(1) %0, i64 %7, !dbg !56
  %9 = atomicrmw add ptr addrspace(1) %8, i32 1 syncscope("agent") monotonic, align 4, !dbg !57, !noalias.addrspace !61, !amdgpu.no.fine.grained.memory !21, !amdgpu.no.remote.memory !21
  ret void, !dbg !62
}

; Function Attrs: mustprogress nofree norecurse nosync nounwind willreturn memory(argmem: write)
define protected amdgpu_kernel void @_Z6unusedPfS_(ptr addrspace(1) noundef readnone captures(none) %0, ptr addrspace(1) noundef writeonly captures(none) %1) local_unnamed_addr #3 !dbg !63 {
  %3 = tail call i32 @llvm.amdgcn.workitem.id.x(), !dbg !64
  %4 = zext nneg i32 %3 to i64, !dbg !64
  %5 = getelementptr inbounds nuw float, ptr addrspace(1) %1, i64 %4, !dbg !67
  store float 0.000000e+00, ptr addrspace(1) %5, align 4, !dbg !68, !tbaa !32
  ret void, !dbg !69
}

; Function Attrs: mustprogress nocallback nofree nosync nounwind speculatable willreturn memory(none)
declare noundef range(i32 0, 1024) i32 @llvm.amdgcn.workitem.id.x() #4

attributes #0 = { mustprogress nofree norecurse nosync nounwind willreturn memory(argmem: readwrite) "amdgpu-flat-work-group-size"="1,1024" "amdgpu-no-cluster-id-x" "amdgpu-no-cluster-id-y" "amdgpu-no-cluster-id-z" "amdgpu-no-completion-action" "amdgpu-no-default-queue" "amdgpu-no-dispatch-id" "amdgpu-no-dispatch-ptr" "amdgpu-no-flat-scratch-init" "amdgpu-no-heap-ptr" "amdgpu-no-hostcall-ptr" "amdgpu-no-implicitarg-ptr" "amdgpu-no-lds-kernel-id" "amdgpu-no-multigrid-sync-arg" "amdgpu-no-queue-ptr" "amdgpu-no-workgroup-id-x" "amdgpu-no-workgroup-id-y" "amdgpu-no-workgroup-id-z" "amdgpu-no-workitem-id-x" "amdgpu-no-workitem-id-y" "amdgpu-no-workitem-id-z" "no-trapping-math"="true" "stack-protector-buffer-size"="8" "target-cpu"="gfx1100" "target-features"="+16-bit-insts,+atomic-fadd-rtn-insts,+atomic-fmin-fmax-global-f32,+ci-insts,+cube-insts,+cvt-pknorm-vop2-insts,+dl-insts,+dot10-insts,+dot12-insts,+dot5-insts,+dot7-insts,+dot8-insts,+dot9-insts,+dpp,+gfx10-3-insts,+gfx10-insts,+gfx11-insts,+gfx8-insts,+gfx9-insts,+lerp-inst,+qsad-insts,+sad-insts,+wavefrontsize32" "uniform-work-group-size"="true" }
attributes #1 = { mustprogress nofree norecurse nosync nounwind willreturn memory(readwrite, inaccessiblemem: none, target_mem0: none, target_mem1: none) "amdgpu-flat-work-group-size"="1,1024" "amdgpu-no-cluster-id-x" "amdgpu-no-cluster-id-y" "amdgpu-no-cluster-id-z" "amdgpu-no-completion-action" "amdgpu-no-default-queue" "amdgpu-no-dispatch-id" "amdgpu-no-dispatch-ptr" "amdgpu-no-flat-scratch-init" "amdgpu-no-heap-ptr" "amdgpu-no-hostcall-ptr" "amdgpu-no-implicitarg-ptr" "amdgpu-no-lds-kernel-id" "amdgpu-no-multigrid-sync-arg" "amdgpu-no-queue-ptr" "amdgpu-no-workgroup-id-x" "amdgpu-no-workgroup-id-y" "amdgpu-no-workgroup-id-z" "amdgpu-no-workitem-id-x" "amdgpu-no-workitem-id-y" "amdgpu-no-workitem-id-z" "no-trapping-math"="true" "stack-protector-buffer-size"="8" "target-cpu"="gfx1100" "target-features"="+16-bit-insts,+atomic-fadd-rtn-insts,+atomic-fmin-fmax-global-f32,+ci-insts,+cube-insts,+cvt-pknorm-vop2-insts,+dl-insts,+dot10-insts,+dot12-insts,+dot5-insts,+dot7-insts,+dot8-insts,+dot9-insts,+dpp,+gfx10-3-insts,+gfx10-insts,+gfx11-insts,+gfx8-insts,+gfx9-insts,+lerp-inst,+qsad-insts,+sad-insts,+wavefrontsize32" "uniform-work-group-size"="true" }
attributes #2 = { mustprogress nofree norecurse nounwind willreturn memory(argmem: readwrite) "amdgpu-flat-work-group-size"="1,1024" "amdgpu-no-cluster-id-x" "amdgpu-no-cluster-id-y" "amdgpu-no-cluster-id-z" "amdgpu-no-completion-action" "amdgpu-no-default-queue" "amdgpu-no-dispatch-id" "amdgpu-no-dispatch-ptr" "amdgpu-no-flat-scratch-init" "amdgpu-no-heap-ptr" "amdgpu-no-hostcall-ptr" "amdgpu-no-implicitarg-ptr" "amdgpu-no-lds-kernel-id" "amdgpu-no-multigrid-sync-arg" "amdgpu-no-queue-ptr" "amdgpu-no-workgroup-id-x" "amdgpu-no-workgroup-id-y" "amdgpu-no-workgroup-id-z" "amdgpu-no-workitem-id-x" "amdgpu-no-workitem-id-y" "amdgpu-no-workitem-id-z" "no-trapping-math"="true" "stack-protector-buffer-size"="8" "target-cpu"="gfx1100" "target-features"="+16-bit-insts,+atomic-fadd-rtn-insts,+atomic-fmin-fmax-global-f32,+ci-insts,+cube-insts,+cvt-pknorm-vop2-insts,+dl-insts,+dot10-insts,+dot12-insts,+dot5-insts,+dot7-insts,+dot8-insts,+dot9-insts,+dpp,+gfx10-3-insts,+gfx10-insts,+gfx11-insts,+gfx8-insts,+gfx9-insts,+lerp-inst,+qsad-insts,+sad-insts,+wavefrontsize32" "uniform-work-group-size"="true" }
attributes #3 = { mustprogress nofree norecurse nosync nounwind willreturn memory(argmem: write) "amdgpu-flat-work-group-size"="1,1024" "amdgpu-no-cluster-id-x" "amdgpu-no-cluster-id-y" "amdgpu-no-cluster-id-z" "amdgpu-no-completion-action" "amdgpu-no-default-queue" "amdgpu-no-dispatch-id" "amdgpu-no-dispatch-ptr" "amdgpu-no-flat-scratch-init" "amdgpu-no-heap-ptr" "amdgpu-no-hostcall-ptr" "amdgpu-no-implicitarg-ptr" "amdgpu-no-lds-kernel-id" "amdgpu-no-multigrid-sync-arg" "amdgpu-no-queue-ptr" "amdgpu-no-workgroup-id-x" "amdgpu-no-workgroup-id-y" "amdgpu-no-workgroup-id-z" "amdgpu-no-workitem-id-x" "amdgpu-no-workitem-id-y" "amdgpu-no-workitem-id-z" "no-trapping-math"="true" "stack-protector-buffer-size"="8" "target-cpu"="gfx1100" "target-features"="+16-bit-insts,+atomic-fadd-rtn-insts,+atomic-fmin-fmax-global-f32,+ci-insts,+cube-insts,+cvt-pknorm-vop2-insts,+dl-insts,+dot10-insts,+dot12-insts,+dot5-insts,+dot7-insts,+dot8-insts,+dot9-insts,+dpp,+gfx10-3-insts,+gfx10-insts,+gfx11-insts,+gfx8-insts,+gfx9-insts,+lerp-inst,+qsad-insts,+sad-insts,+wavefrontsize32" "uniform-work-group-size"="true" }
attributes #4 = { mustprogress nocallback nofree nosync nounwind speculatable willreturn memory(none) }

!llvm.dbg.cu = !{!0}
!llvm.module.flags = !{!2, !3, !4, !5, !6, !7}
!llvm.ident = !{!8, !9}
!llvm.errno.tbaa = !{!10, !14}
!opencl.ocl.version = !{!18}

!0 = distinct !DICompileUnit(language: DW_LANG_C_plus_plus_14, file: !1, producer: "Ubuntu clang version 22.1.8 (1ubuntu1)", isOptimized: true, runtimeVersion: 0, emissionKind: LineTablesOnly, splitDebugInlining: false, nameTableKind: None)
!1 = !DIFile(filename: "kernels.hip", directory: "/p", checksumkind: CSK_MD5, checksum: "ea6da1013467a667e0c215eacf4e7a04")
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
!19 = distinct !DISubprogram(name: "only_reads", scope: !1, file: !1, line: 18, type: !20, scopeLine: 18, flags: DIFlagPrototyped | DIFlagAllCallsDescribed, spFlags: DISPFlagDefinition | DISPFlagOptimized, unit: !0)
!20 = !DISubroutineType(types: !21)
!21 = !{}
!22 = !DILocation(line: 248, column: 59, scope: !23, inlinedAt: !25)
!23 = distinct !DISubprogram(name: "__hip_get_thread_idx_x", scope: !24, file: !24, line: 248, type: !20, scopeLine: 248, flags: DIFlagPrototyped | DIFlagAllCallsDescribed, spFlags: DISPFlagLocalToUnit | DISPFlagDefinition | DISPFlagOptimized, unit: !0)
!24 = !DIFile(filename: "/usr/include/hip/amd_detail/amd_hip_runtime.h", directory: "", checksumkind: CSK_MD5, checksum: "e1e2844c29b46b290fe1912868fc4e78")
!25 = distinct !DILocation(line: 299, column: 36, scope: !26, inlinedAt: !27)
!26 = distinct !DISubprogram(name: "__get_x", scope: !24, file: !24, line: 299, type: !20, scopeLine: 299, flags: DIFlagPrototyped | DIFlagAllCallsDescribed, spFlags: DISPFlagLocalToUnit | DISPFlagDefinition | DISPFlagOptimized, unit: !0)
!27 = distinct !DILocation(line: 19, column: 13, scope: !19)
!28 = !DILocation(line: 20, column: 11, scope: !19)
!29 = !DILocation(line: 15, column: 12, scope: !30, inlinedAt: !31)
!30 = distinct !DISubprogram(name: "half_of", scope: !1, file: !1, line: 14, type: !20, scopeLine: 14, flags: DIFlagPrototyped | DIFlagAllCallsDescribed, spFlags: DISPFlagDefinition | DISPFlagOptimized, unit: !0)
!31 = distinct !DILocation(line: 21, column: 18, scope: !19)
!32 = !{!33, !33, i64 0}
!33 = !{!"float", !12, i64 0}
!34 = !DILocation(line: 15, column: 20, scope: !30, inlinedAt: !31)
!35 = !DILocation(line: 21, column: 9, scope: !19)
!36 = !DILocation(line: 21, column: 16, scope: !19)
!37 = !DILocation(line: 22, column: 1, scope: !19)
!38 = distinct !DISubprogram(name: "through_a_struct", scope: !1, file: !1, line: 23, type: !20, scopeLine: 23, flags: DIFlagPrototyped | DIFlagAllCallsDescribed, spFlags: DISPFlagDefinition | DISPFlagOptimized, unit: !0)
!39 = !DILocation(line: 248, column: 59, scope: !23, inlinedAt: !40)
!40 = distinct !DILocation(line: 299, column: 36, scope: !26, inlinedAt: !41)
!41 = distinct !DILocation(line: 24, column: 13, scope: !38)
!42 = !DILocation(line: 25, column: 11, scope: !38)
!43 = !DILocation(line: 25, column: 30, scope: !38)
!44 = !DILocation(line: 25, column: 41, scope: !38)
!45 = !DILocation(line: 25, column: 18, scope: !38)
!46 = !DILocation(line: 25, column: 28, scope: !38)
!47 = !DILocation(line: 26, column: 11, scope: !38)
!48 = !DILocation(line: 26, column: 25, scope: !38)
!49 = !DILocation(line: 26, column: 17, scope: !38)
!50 = !DILocation(line: 27, column: 1, scope: !38)
!51 = distinct !DISubprogram(name: "counts", scope: !1, file: !1, line: 28, type: !20, scopeLine: 28, flags: DIFlagPrototyped | DIFlagAllCallsDescribed, spFlags: DISPFlagDefinition | DISPFlagOptimized, unit: !0)
!52 = !DILocation(line: 248, column: 59, scope: !23, inlinedAt: !53)
!53 = distinct !DILocation(line: 299, column: 36, scope: !26, inlinedAt: !54)
!54 = distinct !DILocation(line: 29, column: 28, scope: !51)
!55 = !DILocation(line: 29, column: 21, scope: !51)
!56 = !DILocation(line: 29, column: 16, scope: !51)
!57 = !DILocation(line: 206, column: 10, scope: !58, inlinedAt: !60)
!58 = distinct !DISubprogram(name: "atomicAdd", scope: !59, file: !59, line: 205, type: !20, scopeLine: 205, flags: DIFlagPrototyped | DIFlagAllCallsDescribed, spFlags: DISPFlagDefinition | DISPFlagOptimized, unit: !0)
!59 = !DIFile(filename: "/usr/include/hip/amd_detail/amd_hip_atomic.h", directory: "", checksumkind: CSK_MD5, checksum: "d6915fa1b7e40493f7b7464fef3d3eb3")
!60 = distinct !DILocation(line: 29, column: 5, scope: !51)
!61 = !{i32 5, i32 6}
!62 = !DILocation(line: 30, column: 1, scope: !51)
!63 = distinct !DISubprogram(name: "unused", scope: !1, file: !1, line: 31, type: !20, scopeLine: 31, flags: DIFlagPrototyped | DIFlagAllCallsDescribed, spFlags: DISPFlagDefinition | DISPFlagOptimized, unit: !0)
!64 = !DILocation(line: 248, column: 59, scope: !23, inlinedAt: !65)
!65 = distinct !DILocation(line: 299, column: 36, scope: !26, inlinedAt: !66)
!66 = distinct !DILocation(line: 32, column: 12, scope: !63)
!67 = !DILocation(line: 32, column: 5, scope: !63)
!68 = !DILocation(line: 32, column: 25, scope: !63)
!69 = !DILocation(line: 33, column: 1, scope: !63)
