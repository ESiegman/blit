; ModuleID = 'dot.cpp'
source_filename = "dot.cpp"
target datalayout = "e-m:e-p270:32:32-p271:32:32-p272:64:64-i64:64-i128:128-f80:128-n8:16:32:64-S128"
target triple = "x86_64-pc-linux-gnu"

; Function Attrs: mustprogress nofree norecurse nosync nounwind memory(argmem: readwrite, inaccessiblemem: readwrite) uwtable
define dso_local noundef i32 @_Z3dotPKiPVi(ptr nofree noundef readonly captures(none) %a, ptr nofree noundef captures(address) %out) local_unnamed_addr #0 !dbg !14 {
entry:
    #dbg_value(ptr %a, !23, !DIExpression(), !28)
    #dbg_value(ptr %out, !24, !DIExpression(), !28)
    #dbg_value(i32 0, !25, !DIExpression(), !28)
    #dbg_value(i32 0, !26, !DIExpression(), !29)
    #dbg_value(i64 0, !26, !DIExpression(), !29)
    #dbg_value(i32 0, !25, !DIExpression(), !28)
  %0 = load i32, ptr %a, align 4, !dbg !30, !tbaa !32
    #dbg_value(i32 %0, !33, !DIExpression(), !38)
  %xor.i = xor i32 %0, 5, !dbg !40
    #dbg_value(i32 %xor.i, !25, !DIExpression(), !28)
  store volatile i32 %xor.i, ptr %out, align 4, !dbg !41, !tbaa !32
    #dbg_value(i64 1, !26, !DIExpression(), !29)
  %arrayidx.1 = getelementptr inbounds nuw i8, ptr %a, i64 4, !dbg !30
  %1 = load i32, ptr %arrayidx.1, align 4, !dbg !30, !tbaa !32
    #dbg_value(i32 %1, !33, !DIExpression(), !38)
  %xor.i.1 = xor i32 %1, 5, !dbg !42
  %add.1 = add nsw i32 %xor.i.1, %xor.i, !dbg !43
    #dbg_value(i32 %add.1, !25, !DIExpression(), !28)
  store volatile i32 %add.1, ptr %out, align 4, !dbg !44, !tbaa !32
    #dbg_value(i64 2, !26, !DIExpression(), !29)
  %arrayidx.2 = getelementptr inbounds nuw i8, ptr %a, i64 8, !dbg !30
  %2 = load i32, ptr %arrayidx.2, align 4, !dbg !30, !tbaa !32
    #dbg_value(i32 %2, !33, !DIExpression(), !38)
  %xor.i.2 = xor i32 %2, 5, !dbg !45
  %add.2 = add nsw i32 %xor.i.2, %add.1, !dbg !46
    #dbg_value(i32 %add.2, !25, !DIExpression(), !28)
  store volatile i32 %add.2, ptr %out, align 4, !dbg !47, !tbaa !32
    #dbg_value(i64 3, !26, !DIExpression(), !29)
  %arrayidx.3 = getelementptr inbounds nuw i8, ptr %a, i64 12, !dbg !30
  %3 = load i32, ptr %arrayidx.3, align 4, !dbg !30, !tbaa !32
    #dbg_value(i32 %3, !33, !DIExpression(), !38)
  %xor.i.3 = xor i32 %3, 5, !dbg !48
  %add.3 = add nsw i32 %xor.i.3, %add.2, !dbg !49
    #dbg_value(i32 %add.3, !25, !DIExpression(), !28)
  store volatile i32 %add.3, ptr %out, align 4, !dbg !50, !tbaa !32
    #dbg_value(i64 4, !26, !DIExpression(), !29)
  ret i32 %add.3, !dbg !51
}

; Function Attrs: mustprogress nofree norecurse nosync nounwind willreturn memory(none) uwtable
define dso_local noundef i32 @_Z4bothii(i32 noundef %a, i32 noundef %b) local_unnamed_addr #1 !dbg !52 {
entry:
    #dbg_value(i32 %a, !56, !DIExpression(), !58)
    #dbg_value(i32 %b, !57, !DIExpression(), !58)
    #dbg_value(i32 %a, !33, !DIExpression(), !59)
  %xor.i = xor i32 %a, 5, !dbg !61
    #dbg_value(i32 %b, !62, !DIExpression(), !66)
  %cond.i = tail call noundef i32 @llvm.smin.i32(i32 %b, i32 255), !dbg !68
  %sub = sub nsw i32 %xor.i, %cond.i, !dbg !69
  ret i32 %sub, !dbg !70
}

; Function Attrs: nocallback nocreateundeforpoison nofree nosync nounwind speculatable willreturn memory(none)
declare i32 @llvm.smin.i32(i32, i32) #2

attributes #0 = { mustprogress nofree norecurse nosync nounwind memory(argmem: readwrite, inaccessiblemem: readwrite) uwtable "min-legal-vector-width"="0" "no-trapping-math"="true" "stack-protector-buffer-size"="8" "target-cpu"="x86-64" "target-features"="+cmov,+cx8,+fxsr,+mmx,+sse,+sse2,+x87" "tune-cpu"="generic" }
attributes #1 = { mustprogress nofree norecurse nosync nounwind willreturn memory(none) uwtable "min-legal-vector-width"="0" "no-trapping-math"="true" "stack-protector-buffer-size"="8" "target-cpu"="x86-64" "target-features"="+cmov,+cx8,+fxsr,+mmx,+sse,+sse2,+x87" "tune-cpu"="generic" }
attributes #2 = { nocallback nocreateundeforpoison nofree nosync nounwind speculatable willreturn memory(none) }

!llvm.dbg.cu = !{!0}
!llvm.module.flags = !{!2, !3, !4, !5, !6, !7}
!llvm.ident = !{!8}
!llvm.errno.tbaa = !{!9}

!0 = distinct !DICompileUnit(language: DW_LANG_C_plus_plus_14, file: !1, producer: "Homebrew clang version 23.1.8", isOptimized: true, runtimeVersion: 0, emissionKind: FullDebug, splitDebugInlining: false, nameTableKind: None)
!1 = !DIFile(filename: "dot.cpp", directory: "/src", checksumkind: CSK_MD5, checksum: "281d6668ad3d26cc8fd4648ce1487d63")
!2 = !{i32 7, !"Dwarf Version", i32 5}
!3 = !{i32 2, !"Debug Info Version", i32 3}
!4 = !{i32 8, !"PIC Level", i32 2}
!5 = !{i32 7, !"PIE Level", i32 2}
!6 = !{i32 7, !"uwtable", i32 2}
!7 = !{i32 7, !"debug-info-assignment-tracking", i1 true}
!8 = !{!"Homebrew clang version 23.1.8"}
!9 = !{!10, !11, i64 0}
!10 = !{!"__libc_errno", !11, i64 0}
!11 = !{!"int", !12, i64 0}
!12 = !{!"omnipotent char", !13, i64 0}
!13 = !{!"Simple C++ TBAA"}
!14 = distinct !DISubprogram(name: "dot", linkageName: "_Z3dotPKiPVi", scope: !1, file: !1, line: 7, type: !15, scopeLine: 7, flags: DIFlagPrototyped | DIFlagAllCallsDescribed, spFlags: DISPFlagDefinition | DISPFlagOptimized, unit: !0, retainedNodes: !22, keyInstructions: true)
!15 = !DISubroutineType(types: !16)
!16 = !{!17, !18, !20}
!17 = !DIBasicType(name: "int", size: 32, encoding: DW_ATE_signed)
!18 = !DIDerivedType(tag: DW_TAG_pointer_type, baseType: !19, size: 64)
!19 = !DIDerivedType(tag: DW_TAG_const_type, baseType: !17)
!20 = !DIDerivedType(tag: DW_TAG_pointer_type, baseType: !21, size: 64)
!21 = !DIDerivedType(tag: DW_TAG_volatile_type, baseType: !17)
!22 = !{!23, !24, !25, !26}
!23 = !DILocalVariable(name: "a", arg: 1, scope: !14, file: !1, line: 7, type: !18)
!24 = !DILocalVariable(name: "out", arg: 2, scope: !14, file: !1, line: 7, type: !20)
!25 = !DILocalVariable(name: "s", scope: !14, file: !1, line: 8, type: !17)
!26 = !DILocalVariable(name: "i", scope: !27, file: !1, line: 10, type: !17)
!27 = distinct !DILexicalBlock(scope: !14, file: !1, line: 10, column: 5)
!28 = !DILocation(line: 0, scope: !14)
!29 = !DILocation(line: 0, scope: !27)
!30 = !DILocation(line: 11, column: 26, scope: !31)
!31 = distinct !DILexicalBlock(scope: !27, file: !1, line: 10, column: 5)
!32 = !{!11, !11, i64 0}
!33 = !DILocalVariable(name: "x", arg: 1, scope: !34, file: !1, line: 3, type: !17)
!34 = distinct !DISubprogram(name: "flip", linkageName: "_ZL4flipi", scope: !1, file: !1, line: 3, type: !35, scopeLine: 3, flags: DIFlagPrototyped | DIFlagAllCallsDescribed, spFlags: DISPFlagLocalToUnit | DISPFlagDefinition | DISPFlagOptimized, unit: !0, retainedNodes: !37, keyInstructions: true)
!35 = !DISubroutineType(types: !36)
!36 = !{!17, !17}
!37 = !{!33}
!38 = !DILocation(line: 0, scope: !34, inlinedAt: !39)
!39 = distinct !DILocation(line: 11, column: 21, scope: !31)
!40 = !DILocation(line: 4, column: 14, scope: !34, inlinedAt: !39, atomGroup: 1, atomRank: 2)
!41 = !DILocation(line: 11, column: 14, scope: !31, atomGroup: 5, atomRank: 1)
!42 = !DILocation(line: 4, column: 14, scope: !34, inlinedAt: !39, atomGroup: 13, atomRank: 2)
!43 = !DILocation(line: 11, column: 18, scope: !31, atomGroup: 14, atomRank: 2)
!44 = !DILocation(line: 11, column: 14, scope: !31, atomGroup: 14, atomRank: 1)
!45 = !DILocation(line: 4, column: 14, scope: !34, inlinedAt: !39, atomGroup: 18, atomRank: 2)
!46 = !DILocation(line: 11, column: 18, scope: !31, atomGroup: 19, atomRank: 2)
!47 = !DILocation(line: 11, column: 14, scope: !31, atomGroup: 19, atomRank: 1)
!48 = !DILocation(line: 4, column: 14, scope: !34, inlinedAt: !39, atomGroup: 23, atomRank: 2)
!49 = !DILocation(line: 11, column: 18, scope: !31, atomGroup: 24, atomRank: 2)
!50 = !DILocation(line: 11, column: 14, scope: !31, atomGroup: 24, atomRank: 1)
!51 = !DILocation(line: 12, column: 5, scope: !14, atomGroup: 10, atomRank: 1)
!52 = distinct !DISubprogram(name: "both", linkageName: "_Z4bothii", scope: !1, file: !1, line: 15, type: !53, scopeLine: 15, flags: DIFlagPrototyped | DIFlagAllCallsDescribed, spFlags: DISPFlagDefinition | DISPFlagOptimized, unit: !0, retainedNodes: !55, keyInstructions: true)
!53 = !DISubroutineType(types: !54)
!54 = !{!17, !17, !17}
!55 = !{!56, !57}
!56 = !DILocalVariable(name: "a", arg: 1, scope: !52, file: !1, line: 15, type: !17)
!57 = !DILocalVariable(name: "b", arg: 2, scope: !52, file: !1, line: 15, type: !17)
!58 = !DILocation(line: 0, scope: !52)
!59 = !DILocation(line: 0, scope: !34, inlinedAt: !60)
!60 = distinct !DILocation(line: 16, column: 12, scope: !52)
!61 = !DILocation(line: 4, column: 14, scope: !34, inlinedAt: !60, atomGroup: 1, atomRank: 2)
!62 = !DILocalVariable(name: "v", arg: 1, scope: !63, file: !64, line: 1, type: !17)
!63 = distinct !DISubprogram(name: "clip", linkageName: "_Z4clipi", scope: !64, file: !64, line: 1, type: !35, scopeLine: 1, flags: DIFlagPrototyped | DIFlagAllCallsDescribed, spFlags: DISPFlagDefinition | DISPFlagOptimized, unit: !0, retainedNodes: !65, keyInstructions: true)
!64 = !DIFile(filename: "../clip.hpp", directory: "/src", checksumkind: CSK_MD5, checksum: "79d3938eb5077923ed88fc31321018a9")
!65 = !{!62}
!66 = !DILocation(line: 0, scope: !63, inlinedAt: !67)
!67 = distinct !DILocation(line: 16, column: 22, scope: !52)
!68 = !DILocation(line: 1, column: 33, scope: !63, inlinedAt: !67, atomGroup: 2, atomRank: 1)
!69 = !DILocation(line: 16, column: 20, scope: !52, atomGroup: 1, atomRank: 2)
!70 = !DILocation(line: 16, column: 5, scope: !52, atomGroup: 1, atomRank: 1)
