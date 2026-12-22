; ModuleID = 'sum.cpp'
source_filename = "sum.cpp"
target datalayout = "e-m:e-p270:32:32-p271:32:32-p272:64:64-i64:64-i128:128-f80:128-n8:16:32:64-S128"
target triple = "x86_64-pc-linux-gnu"

%struct.Point = type { i32, i32 }

@_ZL5calls = internal unnamed_addr global i32 0, align 4, !dbg !0
@.str = private unnamed_addr constant [11 x i8] c"sum; %d {\0A\00", align 1, !dbg !5

; Function Attrs: mustprogress nofree noinline norecurse nosync nounwind willreturn memory(readwrite, argmem: read, inaccessiblemem: none, target_mem0: none, target_mem1: none) uwtable
define dso_local noundef i32 @_Z4normRK5Point(ptr noundef nonnull readonly align 4 captures(none) dereferenceable(8) %p) local_unnamed_addr #0 !dbg !25 {
entry:
    #dbg_value(ptr %p, !35, !DIExpression(), !36)
  %0 = load i32, ptr @_ZL5calls, align 4, !dbg !37, !tbaa !21
  %inc = add nsw i32 %0, 1, !dbg !38
  store i32 %inc, ptr @_ZL5calls, align 4, !dbg !39, !tbaa !21
  %1 = load i32, ptr %p, align 4, !dbg !40, !tbaa !41
  %mul = mul nsw i32 %1, %1, !dbg !43
  %y = getelementptr inbounds nuw i8, ptr %p, i64 4, !dbg !44
  %2 = load i32, ptr %y, align 4, !dbg !44, !tbaa !45
  %mul3 = mul nsw i32 %2, %2, !dbg !46
  %add = add nuw nsw i32 %mul3, %mul, !dbg !47
  ret i32 %add, !dbg !48
}

; Function Attrs: mustprogress nofree nounwind uwtable
define dso_local noundef i32 @_Z5totalPK5Pointi(ptr noundef readonly captures(none) %p, i32 noundef %n) local_unnamed_addr #1 !dbg !49 {
entry:
    #dbg_value(ptr %p, !54, !DIExpression(), !59)
    #dbg_value(i32 %n, !55, !DIExpression(), !59)
    #dbg_value(i32 0, !56, !DIExpression(), !59)
    #dbg_value(i32 0, !57, !DIExpression(), !60)
  %cmp12 = icmp sgt i32 %n, 0, !dbg !61
  br i1 %cmp12, label %for.body.preheader, label %for.cond.cleanup, !dbg !63

for.body.preheader:                               ; preds = %entry
  %wide.trip.count = zext nneg i32 %n to i64, !dbg !64
  br label %for.body, !dbg !65

for.cond.cleanup:                                 ; preds = %for.inc, %entry
  %s.0.lcssa = phi i32 [ 0, %entry ], [ %s.1, %for.inc ], !dbg !59
  %call5 = tail call i32 (ptr, ...) @printf(ptr noundef nonnull dereferenceable(1) @.str, i32 noundef %s.0.lcssa), !dbg !66
  ret i32 %s.0.lcssa, !dbg !67

for.body:                                         ; preds = %for.body.preheader, %for.inc
  %indvars.iv = phi i64 [ 0, %for.body.preheader ], [ %indvars.iv.next, %for.inc ]
  %s.013 = phi i32 [ 0, %for.body.preheader ], [ %s.1, %for.inc ]
    #dbg_value(i64 %indvars.iv, !57, !DIExpression(), !60)
    #dbg_value(i32 %s.013, !56, !DIExpression(), !59)
  %arrayidx = getelementptr inbounds nuw %struct.Point, ptr %p, i64 %indvars.iv, !dbg !68
  %0 = load i32, ptr %arrayidx, align 4, !dbg !71, !tbaa !41
  %cmp1 = icmp sgt i32 %0, 0, !dbg !72
  br i1 %cmp1, label %if.then, label %for.inc, !dbg !73

if.then:                                          ; preds = %for.body
  %call = tail call noundef i32 @_Z4normRK5Point(ptr noundef nonnull align 4 dereferenceable(8) %arrayidx), !dbg !74
    #dbg_value(i32 %call, !75, !DIExpression(), !81)
  %cond.i = tail call noundef i32 @llvm.smin.i32(i32 %call, i32 255), !dbg !83
  %add = add nsw i32 %cond.i, %s.013, !dbg !84
    #dbg_value(i32 %add, !56, !DIExpression(), !59)
  br label %for.inc, !dbg !85

for.inc:                                          ; preds = %for.body, %if.then
  %s.1 = phi i32 [ %add, %if.then ], [ %s.013, %for.body ], !dbg !59
    #dbg_value(i32 %s.1, !56, !DIExpression(), !59)
  %indvars.iv.next = add nuw nsw i64 %indvars.iv, 1, !dbg !86
    #dbg_value(i64 %indvars.iv.next, !57, !DIExpression(), !60)
  %exitcond.not = icmp eq i64 %indvars.iv.next, %wide.trip.count, !dbg !64
  br i1 %exitcond.not, label %for.cond.cleanup, label %for.body, !dbg !87, !llvm.loop !88
}

; Function Attrs: nofree nounwind
declare !dbg !92 noundef i32 @printf(ptr noundef readonly captures(none), ...) local_unnamed_addr #2

; Function Attrs: nocallback nocreateundeforpoison nofree nosync nounwind speculatable willreturn memory(none)
declare i32 @llvm.smin.i32(i32, i32) #3

attributes #0 = { mustprogress nofree noinline norecurse nosync nounwind willreturn memory(readwrite, argmem: read, inaccessiblemem: none, target_mem0: none, target_mem1: none) uwtable "min-legal-vector-width"="0" "no-trapping-math"="true" "stack-protector-buffer-size"="8" "target-cpu"="x86-64" "target-features"="+cmov,+cx8,+fxsr,+mmx,+sse,+sse2,+x87" "tune-cpu"="generic" }
attributes #1 = { mustprogress nofree nounwind uwtable "min-legal-vector-width"="0" "no-trapping-math"="true" "stack-protector-buffer-size"="8" "target-cpu"="x86-64" "target-features"="+cmov,+cx8,+fxsr,+mmx,+sse,+sse2,+x87" "tune-cpu"="generic" }
attributes #2 = { nofree nounwind "no-trapping-math"="true" "stack-protector-buffer-size"="8" "target-cpu"="x86-64" "target-features"="+cmov,+cx8,+fxsr,+mmx,+sse,+sse2,+x87" "tune-cpu"="generic" }
attributes #3 = { nocallback nocreateundeforpoison nofree nosync nounwind speculatable willreturn memory(none) }

!llvm.dbg.cu = !{!2}
!llvm.module.flags = !{!13, !14, !15, !16, !17, !18, !19}
!llvm.ident = !{!20}
!llvm.errno.tbaa = !{!21}

!0 = !DIGlobalVariableExpression(var: !1, expr: !DIExpression())
!1 = distinct !DIGlobalVariable(name: "calls", linkageName: "_ZL5calls", scope: !2, file: !3, line: 7, type: !12, isLocal: true, isDefinition: true)
!2 = distinct !DICompileUnit(language: DW_LANG_C_plus_plus_14, file: !3, producer: "Ubuntu clang version 22.1.8 (1ubuntu1)", isOptimized: true, runtimeVersion: 0, emissionKind: FullDebug, globals: !4, splitDebugInlining: false, nameTableKind: None)
!3 = !DIFile(filename: "sum.cpp", directory: "/work", checksumkind: CSK_MD5, checksum: "609bea4a9c8fbded42896be06c4abf0a")
!4 = !{!5, !0}
!5 = !DIGlobalVariableExpression(var: !6, expr: !DIExpression())
!6 = distinct !DIGlobalVariable(scope: null, file: !3, line: 17, type: !7, isLocal: true, isDefinition: true)
!7 = !DICompositeType(tag: DW_TAG_array_type, baseType: !8, size: 88, elements: !10)
!8 = !DIDerivedType(tag: DW_TAG_const_type, baseType: !9)
!9 = !DIBasicType(name: "char", size: 8, encoding: DW_ATE_signed_char)
!10 = !{!11}
!11 = !DISubrange(count: 11)
!12 = !DIBasicType(name: "int", size: 32, encoding: DW_ATE_signed)
!13 = !{i32 7, !"Dwarf Version", i32 5}
!14 = !{i32 2, !"Debug Info Version", i32 3}
!15 = !{i32 1, !"wchar_size", i32 4}
!16 = !{i32 8, !"PIC Level", i32 2}
!17 = !{i32 7, !"PIE Level", i32 2}
!18 = !{i32 7, !"uwtable", i32 2}
!19 = !{i32 7, !"debug-info-assignment-tracking", i1 true}
!20 = !{!"Ubuntu clang version 22.1.8 (1ubuntu1)"}
!21 = !{!22, !22, i64 0}
!22 = !{!"int", !23, i64 0}
!23 = !{!"omnipotent char", !24, i64 0}
!24 = !{!"Simple C++ TBAA"}
!25 = distinct !DISubprogram(name: "norm", linkageName: "_Z4normRK5Point", scope: !3, file: !3, line: 8, type: !26, scopeLine: 8, flags: DIFlagPrototyped | DIFlagAllCallsDescribed, spFlags: DISPFlagDefinition | DISPFlagOptimized, unit: !2, retainedNodes: !34, keyInstructions: true)
!26 = !DISubroutineType(types: !27)
!27 = !{!12, !28}
!28 = !DIDerivedType(tag: DW_TAG_reference_type, baseType: !29, size: 64)
!29 = !DIDerivedType(tag: DW_TAG_const_type, baseType: !30)
!30 = distinct !DICompositeType(tag: DW_TAG_structure_type, name: "Point", file: !3, line: 4, size: 64, flags: DIFlagTypePassByValue, elements: !31, identifier: "_ZTS5Point")
!31 = !{!32, !33}
!32 = !DIDerivedType(tag: DW_TAG_member, name: "x", scope: !30, file: !3, line: 5, baseType: !12, size: 32)
!33 = !DIDerivedType(tag: DW_TAG_member, name: "y", scope: !30, file: !3, line: 5, baseType: !12, size: 32, offset: 32)
!34 = !{!35}
!35 = !DILocalVariable(name: "p", arg: 1, scope: !25, file: !3, line: 8, type: !28)
!36 = !DILocation(line: 0, scope: !25)
!37 = !DILocation(line: 9, column: 5, scope: !25)
!38 = !DILocation(line: 9, column: 5, scope: !25, atomGroup: 1, atomRank: 2)
!39 = !DILocation(line: 9, column: 5, scope: !25, atomGroup: 1, atomRank: 1)
!40 = !DILocation(line: 10, column: 14, scope: !25)
!41 = !{!42, !22, i64 0}
!42 = !{!"_ZTS5Point", !22, i64 0, !22, i64 4}
!43 = !DILocation(line: 10, column: 16, scope: !25)
!44 = !DILocation(line: 10, column: 26, scope: !25)
!45 = !{!42, !22, i64 4}
!46 = !DILocation(line: 10, column: 28, scope: !25)
!47 = !DILocation(line: 10, column: 22, scope: !25, atomGroup: 2, atomRank: 2)
!48 = !DILocation(line: 10, column: 5, scope: !25, atomGroup: 2, atomRank: 1)
!49 = distinct !DISubprogram(name: "total", linkageName: "_Z5totalPK5Pointi", scope: !3, file: !3, line: 12, type: !50, scopeLine: 12, flags: DIFlagPrototyped | DIFlagAllCallsDescribed, spFlags: DISPFlagDefinition | DISPFlagOptimized, unit: !2, retainedNodes: !53, keyInstructions: true)
!50 = !DISubroutineType(types: !51)
!51 = !{!12, !52, !12}
!52 = !DIDerivedType(tag: DW_TAG_pointer_type, baseType: !29, size: 64)
!53 = !{!54, !55, !56, !57}
!54 = !DILocalVariable(name: "p", arg: 1, scope: !49, file: !3, line: 12, type: !52)
!55 = !DILocalVariable(name: "n", arg: 2, scope: !49, file: !3, line: 12, type: !12)
!56 = !DILocalVariable(name: "s", scope: !49, file: !3, line: 13, type: !12)
!57 = !DILocalVariable(name: "i", scope: !58, file: !3, line: 14, type: !12)
!58 = distinct !DILexicalBlock(scope: !49, file: !3, line: 14, column: 5)
!59 = !DILocation(line: 0, scope: !49)
!60 = !DILocation(line: 0, scope: !58)
!61 = !DILocation(line: 14, column: 23, scope: !62, atomGroup: 11, atomRank: 1)
!62 = distinct !DILexicalBlock(scope: !58, file: !3, line: 14, column: 5)
!63 = !DILocation(line: 14, column: 5, scope: !58, atomGroup: 12, atomRank: 1)
!64 = !DILocation(line: 14, column: 23, scope: !62, atomGroup: 3, atomRank: 1)
!65 = !DILocation(line: 14, column: 5, scope: !58)
!66 = !DILocation(line: 17, column: 5, scope: !49)
!67 = !DILocation(line: 18, column: 5, scope: !49, atomGroup: 10, atomRank: 1)
!68 = !DILocation(line: 15, column: 13, scope: !69)
!69 = distinct !DILexicalBlock(scope: !70, file: !3, line: 15, column: 13)
!70 = distinct !DILexicalBlock(scope: !62, file: !3, line: 14, column: 33)
!71 = !DILocation(line: 15, column: 18, scope: !69)
!72 = !DILocation(line: 15, column: 20, scope: !69, atomGroup: 5, atomRank: 2)
!73 = !DILocation(line: 15, column: 20, scope: !69, atomGroup: 5, atomRank: 1)
!74 = !DILocation(line: 15, column: 35, scope: !69)
!75 = !DILocalVariable(name: "v", arg: 1, scope: !76, file: !77, line: 1, type: !12)
!76 = distinct !DISubprogram(name: "clip", linkageName: "_Z4clipi", scope: !77, file: !77, line: 1, type: !78, scopeLine: 1, flags: DIFlagPrototyped | DIFlagAllCallsDescribed, spFlags: DISPFlagDefinition | DISPFlagOptimized, unit: !2, retainedNodes: !80, keyInstructions: true)
!77 = !DIFile(filename: "./clip.hpp", directory: "/work", checksumkind: CSK_MD5, checksum: "79d3938eb5077923ed88fc31321018a9")
!78 = !DISubroutineType(types: !79)
!79 = !{!12, !12}
!80 = !{!75}
!81 = !DILocation(line: 0, scope: !76, inlinedAt: !82)
!82 = distinct !DILocation(line: 15, column: 30, scope: !69)
!83 = !DILocation(line: 1, column: 33, scope: !76, inlinedAt: !82, atomGroup: 2, atomRank: 1)
!84 = !DILocation(line: 15, column: 27, scope: !69, atomGroup: 6, atomRank: 2)
!85 = !DILocation(line: 15, column: 25, scope: !69)
!86 = !DILocation(line: 14, column: 28, scope: !62, atomGroup: 7, atomRank: 2)
!87 = !DILocation(line: 14, column: 5, scope: !58, atomGroup: 4, atomRank: 1)
!88 = distinct !{!88, !65, !89, !90, !91}
!89 = !DILocation(line: 16, column: 5, scope: !58)
!90 = !{!"llvm.loop.mustprogress"}
!91 = !{!"llvm.loop.unroll.disable"}
!92 = !DISubprogram(name: "printf", scope: !3, file: !3, line: 3, type: !93, flags: DIFlagPrototyped, spFlags: DISPFlagOptimized)
!93 = !DISubroutineType(types: !94)
!94 = !{!12, !95, null}
!95 = !DIDerivedType(tag: DW_TAG_pointer_type, baseType: !8, size: 64)
