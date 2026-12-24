; ModuleID = 'blur.metal'
source_filename = "blur.metal"
target datalayout = "e-i64:64-v16:16-v24:32-v32:32-v48:64-v96:128-v192:256-v256:256-v512:512-v1024:1024-G1"
target triple = "air64-apple-macosx14.0.0"

%struct.Cell = type { <3 x float>, float, [12 x i8] }

@weights = dso_local local_unnamed_addr addrspace(2) constant [4 x float] [float 1.000000e+00, float 2.000000e+00, float 3.000000e+00, float 4.000000e+00], align 4, !dbg !0
@blur.tile = internal unnamed_addr addrspace(3) global [16 x %struct.Cell] undef, align 16, !dbg !5

; Function Attrs: mustprogress nofree norecurse nosync nounwind willreturn memory(none)
define dso_local noundef float @scaled(float noundef %0) local_unnamed_addr #0 !dbg !43 {
    #dbg_value(float %0, !47, !DIExpression(DW_OP_constu, 0, DW_OP_swap, DW_OP_xderef), !48)
  %2 = tail call float @air.fast_fma.f32(float %0, float 5.000000e-01, float 1.000000e+00), !dbg !49
  ret float %2, !dbg !50
}

; Function Attrs: mustprogress nocallback nocreateundeforpoison nofree nosync nounwind speculatable willreturn memory(none)
declare float @air.fast_fma.f32(float, float, float) #1

; Function Attrs: convergent norecurse nounwind
define dso_local void @blur(ptr addrspace(1) noundef align 4 captures(none) %0, ptr addrspace(2) noundef readonly align 4 captures(none) %1) local_unnamed_addr #2 !dbg !51 {
    #dbg_value(ptr addrspace(1) %0, !53, !DIExpression(DW_OP_constu, 0, DW_OP_swap, DW_OP_xderef), !58)
    #dbg_value(ptr addrspace(2) %1, !54, !DIExpression(DW_OP_constu, 0, DW_OP_swap, DW_OP_xderef), !58)
    #dbg_value(ptr addrspace(1) %0, !15, !DIExpression(DW_OP_constu, 0, DW_OP_swap, DW_OP_xderef), !59)
    #dbg_value(ptr addrspace(2) %1, !16, !DIExpression(DW_OP_constu, 0, DW_OP_swap, DW_OP_xderef), !59)
  %3 = tail call i64 @air.get_thread_position(i32 noundef 0) #6, !dbg !61
  %4 = trunc i64 %3 to i32, !dbg !61
    #dbg_value(i32 %4, !17, !DIExpression(DW_OP_constu, 0, DW_OP_swap, DW_OP_xderef), !59)
  %5 = sext i32 %4 to i64, !dbg !62
  %6 = getelementptr inbounds float, ptr addrspace(1) %0, i64 %5, !dbg !62
  %7 = load float, ptr addrspace(1) %6, align 4, !dbg !62, !tbaa !63
  %8 = and i64 %3, 3, !dbg !65
  %9 = getelementptr inbounds nuw float, ptr addrspace(2) @weights, i64 %8, !dbg !65
  %10 = load float, ptr addrspace(2) %9, align 4, !dbg !65, !tbaa !63
  %11 = fmul float %7, %10, !dbg !66
  %12 = and i64 %3, 15, !dbg !67
  %13 = getelementptr inbounds nuw %struct.Cell, ptr addrspace(3) @blur.tile, i64 %12, !dbg !67
  %14 = getelementptr inbounds nuw i8, ptr addrspace(3) %13, i64 16, !dbg !68
  store float %11, ptr addrspace(3) %14, align 16, !dbg !69, !tbaa !70
  tail call void @air.wg.barrier(i32 2, i32 1) #7, !dbg !72
  %15 = load i32, ptr addrspace(2) %1, align 4, !dbg !73, !tbaa !39
  %16 = icmp sgt i32 %15, %4, !dbg !75
  br i1 %16, label %17, label %25, !dbg !75

17:                                               ; preds = %2
  %18 = add nsw i32 %4, 1, !dbg !76
  %19 = and i32 %18, 15, !dbg !77
  %20 = zext nneg i32 %19 to i64, !dbg !78
  %21 = getelementptr inbounds nuw %struct.Cell, ptr addrspace(3) @blur.tile, i64 %20, !dbg !78
  %22 = getelementptr inbounds nuw i8, ptr addrspace(3) %21, i64 16, !dbg !79
  %23 = load float, ptr addrspace(3) %22, align 16, !dbg !79, !tbaa !70
    #dbg_value(float %23, !47, !DIExpression(DW_OP_constu, 0, DW_OP_swap, DW_OP_xderef), !80)
  %24 = tail call noundef float @air.fast_fma.f32(float %23, float 5.000000e-01, float 1.000000e+00), !dbg !82
  store float %24, ptr addrspace(1) %6, align 4, !dbg !83, !tbaa !63
  br label %25, !dbg !84

25:                                               ; preds = %2, %17
  ret void, !dbg !85
}

attributes #0 = { mustprogress nofree norecurse nosync nounwind willreturn memory(none) "frame-pointer"="all" "no-trapping-math"="true" "stack-protector-buffer-size"="8" }
attributes #1 = { mustprogress nocallback nocreateundeforpoison nofree nosync nounwind speculatable willreturn memory(none) }
attributes #2 = { convergent norecurse nounwind "frame-pointer"="all" "no-trapping-math"="true" "stack-protector-buffer-size"="8" "uniform-work-group-size"="true" }
attributes #3 = { alwaysinline convergent norecurse nounwind "frame-pointer"="all" "no-trapping-math"="true" "stack-protector-buffer-size"="8" "uniform-work-group-size"="true" }
attributes #4 = { convergent mustprogress nofree nounwind willreturn memory(none) "frame-pointer"="all" "no-trapping-math"="true" "stack-protector-buffer-size"="8" }
attributes #5 = { convergent nounwind "frame-pointer"="all" "no-trapping-math"="true" "stack-protector-buffer-size"="8" }
attributes #6 = { convergent nounwind willreturn memory(none) }
attributes #7 = { convergent nounwind }

!llvm.dbg.cu = !{!2}
!llvm.module.flags = !{!33, !34, !35, !36}
!llvm.ident = !{!38}
!llvm.errno.tbaa = !{!39}

!0 = !DIGlobalVariableExpression(var: !1, expr: !DIExpression(DW_OP_constu, 2, DW_OP_swap, DW_OP_xderef))
!1 = distinct !DIGlobalVariable(name: "weights", scope: !2, file: !3, line: 1, type: !30, isLocal: false, isDefinition: true)
!2 = distinct !DICompileUnit(language: DW_LANG_OpenCL, file: !3, producer: "Ubuntu clang version 22.1.8 (1ubuntu1)", isOptimized: true, runtimeVersion: 0, emissionKind: FullDebug, globals: !4, splitDebugInlining: false, nameTableKind: None)
!3 = !DIFile(filename: "blur.metal", directory: "/w", checksumkind: CSK_MD5, checksum: "f5be8c352811d3b28b593af0be860af2")
!4 = !{!0, !5}
!5 = !DIGlobalVariableExpression(var: !6, expr: !DIExpression(DW_OP_constu, 3, DW_OP_swap, DW_OP_xderef))
!6 = distinct !DIGlobalVariable(name: "tile", scope: !7, file: !3, line: 7, type: !18, isLocal: true, isDefinition: true)
!7 = distinct !DISubprogram(name: "blur", linkageName: "__clang_ocl_kern_imp_blur", scope: !3, file: !3, line: 6, type: !8, scopeLine: 6, flags: DIFlagPrototyped | DIFlagAllCallsDescribed, spFlags: DISPFlagDefinition | DISPFlagOptimized, unit: !2, retainedNodes: !14)
!8 = !DISubroutineType(cc: DW_CC_LLVM_DeviceKernel, types: !9)
!9 = !{null, !10, !12}
!10 = !DIDerivedType(tag: DW_TAG_pointer_type, baseType: !11, size: 64, dwarfAddressSpace: 1)
!11 = !DIBasicType(name: "float", size: 32, encoding: DW_ATE_float)
!12 = !DIDerivedType(tag: DW_TAG_pointer_type, baseType: !13, size: 64, dwarfAddressSpace: 2)
!13 = !DIBasicType(name: "int", size: 32, encoding: DW_ATE_signed)
!14 = !{!15, !16, !17}
!15 = !DILocalVariable(name: "data", arg: 1, scope: !7, file: !3, line: 6, type: !10)
!16 = !DILocalVariable(name: "n", arg: 2, scope: !7, file: !3, line: 6, type: !12)
!17 = !DILocalVariable(name: "i", scope: !7, file: !3, line: 8, type: !13)
!18 = !DICompositeType(tag: DW_TAG_array_type, baseType: !19, size: 4096, elements: !28)
!19 = distinct !DICompositeType(tag: DW_TAG_structure_type, name: "Cell", file: !3, line: 2, size: 256, elements: !20)
!20 = !{!21, !27}
!21 = !DIDerivedType(tag: DW_TAG_member, name: "at", scope: !19, file: !3, line: 2, baseType: !22, size: 128)
!22 = !DIDerivedType(tag: DW_TAG_typedef, name: "float3", file: !23, line: 117, baseType: !24)
!23 = !DIFile(filename: "/usr/lib/llvm-22/lib/clang/22/include/opencl-c-base.h", directory: "", checksumkind: CSK_MD5, checksum: "be11a690c37450a0034f006875ffc62b")
!24 = !DICompositeType(tag: DW_TAG_array_type, baseType: !11, size: 128, flags: DIFlagVector, elements: !25)
!25 = !{!26}
!26 = !DISubrange(count: 3)
!27 = !DIDerivedType(tag: DW_TAG_member, name: "weight", scope: !19, file: !3, line: 2, baseType: !11, size: 32, offset: 128)
!28 = !{!29}
!29 = !DISubrange(count: 16)
!30 = !DICompositeType(tag: DW_TAG_array_type, baseType: !11, size: 128, elements: !31)
!31 = !{!32}
!32 = !DISubrange(count: 4)
!33 = !{i32 7, !"Dwarf Version", i32 5}
!34 = !{i32 2, !"Debug Info Version", i32 3}
!35 = !{i32 1, !"wchar_size", i32 4}
!36 = !{i32 7, !"frame-pointer", i32 2}
!37 = !{i32 1, i32 2}
!38 = !{!"Ubuntu clang version 22.1.8 (1ubuntu1)"}
!39 = !{!40, !40, i64 0}
!40 = !{!"int", !41, i64 0}
!41 = !{!"omnipotent char", !42, i64 0}
!42 = !{!"Simple C/C++ TBAA"}
!43 = distinct !DISubprogram(name: "scaled", scope: !3, file: !3, line: 4, type: !44, scopeLine: 4, flags: DIFlagPrototyped | DIFlagAllCallsDescribed, spFlags: DISPFlagDefinition | DISPFlagOptimized, unit: !2, retainedNodes: !46)
!44 = !DISubroutineType(cc: DW_CC_LLVM_SpirFunction, types: !45)
!45 = !{!11, !11}
!46 = !{!47}
!47 = !DILocalVariable(name: "x", arg: 1, scope: !43, file: !3, line: 4, type: !11)
!48 = !DILocation(line: 0, scope: !43)
!49 = !DILocation(line: 4, column: 41, scope: !43)
!50 = !DILocation(line: 4, column: 25, scope: !43)
!51 = distinct !DISubprogram(name: "blur", scope: !3, file: !3, line: 6, type: !8, scopeLine: 6, flags: DIFlagPrototyped | DIFlagAllCallsDescribed, spFlags: DISPFlagDefinition | DISPFlagOptimized, unit: !2, retainedNodes: !52)
!52 = !{!53, !54}
!53 = !DILocalVariable(name: "data", arg: 1, scope: !51, file: !3, line: 6, type: !10)
!54 = !DILocalVariable(name: "n", arg: 2, scope: !51, file: !3, line: 6, type: !12)
!55 = !{!"none", !"none"}
!56 = !{!"float*", !"int*"}
!57 = !{!"", !"const"}
!58 = !DILocation(line: 0, scope: !51)
!59 = !DILocation(line: 0, scope: !7, inlinedAt: !60)
!60 = distinct !DILocation(line: 6, column: 55, scope: !51)
!61 = !DILocation(line: 8, column: 13, scope: !7, inlinedAt: !60)
!62 = !DILocation(line: 9, column: 27, scope: !7, inlinedAt: !60)
!63 = !{!64, !64, i64 0}
!64 = !{!"float", !41, i64 0}
!65 = !DILocation(line: 9, column: 37, scope: !7, inlinedAt: !60)
!66 = !DILocation(line: 9, column: 35, scope: !7, inlinedAt: !60)
!67 = !DILocation(line: 9, column: 5, scope: !7, inlinedAt: !60)
!68 = !DILocation(line: 9, column: 18, scope: !7, inlinedAt: !60)
!69 = !DILocation(line: 9, column: 25, scope: !7, inlinedAt: !60)
!70 = !{!71, !64, i64 16}
!71 = !{!"Cell", !41, i64 0, !64, i64 16}
!72 = !DILocation(line: 10, column: 5, scope: !7, inlinedAt: !60)
!73 = !DILocation(line: 11, column: 13, scope: !74, inlinedAt: !60)
!74 = distinct !DILexicalBlock(scope: !7, file: !3, line: 11, column: 9)
!75 = !DILocation(line: 11, column: 11, scope: !74, inlinedAt: !60)
!76 = !DILocation(line: 11, column: 42, scope: !74, inlinedAt: !60)
!77 = !DILocation(line: 11, column: 47, scope: !74, inlinedAt: !60)
!78 = !DILocation(line: 11, column: 34, scope: !74, inlinedAt: !60)
!79 = !DILocation(line: 11, column: 53, scope: !74, inlinedAt: !60)
!80 = !DILocation(line: 0, scope: !43, inlinedAt: !81)
!81 = distinct !DILocation(line: 11, column: 27, scope: !74, inlinedAt: !60)
!82 = !DILocation(line: 4, column: 41, scope: !43, inlinedAt: !81)
!83 = !DILocation(line: 11, column: 25, scope: !74, inlinedAt: !60)
!84 = !DILocation(line: 11, column: 17, scope: !74, inlinedAt: !60)
!85 = !DILocation(line: 12, column: 1, scope: !51)
!86 = !DILocation(line: 0, scope: !7)
!87 = !DILocation(line: 8, column: 13, scope: !7)
!88 = !DILocation(line: 9, column: 27, scope: !7)
!89 = !DILocation(line: 9, column: 37, scope: !7)
!90 = !DILocation(line: 9, column: 35, scope: !7)
!91 = !DILocation(line: 9, column: 5, scope: !7)
!92 = !DILocation(line: 9, column: 18, scope: !7)
!93 = !DILocation(line: 9, column: 25, scope: !7)
!94 = !DILocation(line: 10, column: 5, scope: !7)
!95 = !DILocation(line: 11, column: 13, scope: !74)
!96 = !DILocation(line: 11, column: 11, scope: !74)
!97 = !DILocation(line: 11, column: 42, scope: !74)
!98 = !DILocation(line: 11, column: 47, scope: !74)
!99 = !DILocation(line: 11, column: 34, scope: !74)
!100 = !DILocation(line: 11, column: 53, scope: !74)
!101 = !DILocation(line: 0, scope: !43, inlinedAt: !102)
!102 = distinct !DILocation(line: 11, column: 27, scope: !74)
!103 = !DILocation(line: 4, column: 41, scope: !43, inlinedAt: !102)
!104 = !DILocation(line: 11, column: 25, scope: !74)
!105 = !DILocation(line: 11, column: 17, scope: !74)
!106 = !DILocation(line: 12, column: 1, scope: !7)
!107 = !DISubprogram(name: "get_global_id", linkageName: "air.get_thread_position", scope: !3, file: !3, line: 8, type: !108, flags: DIFlagArtificial | DIFlagPrototyped, spFlags: DISPFlagOptimized)
!108 = !DISubroutineType(cc: DW_CC_LLVM_SpirFunction, types: !109)
!109 = !{!110, !111}
!110 = !DIBasicType(name: "unsigned long", size: 64, encoding: DW_ATE_unsigned)
!111 = !DIBasicType(name: "unsigned int", size: 32, encoding: DW_ATE_unsigned)
!112 = !DISubprogram(name: "barrier", linkageName: "_Z7barrierj", scope: !3, file: !3, line: 10, type: !113, flags: DIFlagArtificial | DIFlagPrototyped, spFlags: DISPFlagOptimized)
!113 = !DISubroutineType(cc: DW_CC_LLVM_SpirFunction, types: !114)
!114 = !{null, !115}
!115 = !DIDerivedType(tag: DW_TAG_typedef, name: "cl_mem_fence_flags", file: !23, line: 281, baseType: !116)
!116 = !DIDerivedType(tag: DW_TAG_typedef, name: "uint", file: !23, line: 38, baseType: !111)
!200 = !{ptr @blur, !201, !202}
!201 = !{}
!202 = !{!203, !204}
!203 = !{i32 0, !"air.buffer", !"air.location_index", i32 0, i32 1, !"air.read_write", !"air.address_space", i32 1, !"air.arg_type_name", !"float", !"air.arg_name", !"data"}
!204 = !{i32 1, !"air.buffer", !"air.location_index", i32 1, i32 1, !"air.read", !"air.address_space", i32 2, !"air.arg_type_name", !"int", !"air.arg_name", !"n"}
!air.kernel = !{!200}
