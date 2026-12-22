; ModuleID = 'dot.cpp'
source_filename = "dot.cpp"
target datalayout = "e-m:e-p270:32:32-p271:32:32-p272:64:64-i64:64-i128:128-f80:128-n8:16:32:64-S128"
target triple = "x86_64-pc-linux-gnu"

$_Z4clipi = comdat any

; Function Attrs: mustprogress noinline optnone uwtable
define dso_local noundef i32 @_Z3dotPKiPVi(ptr noundef %a, ptr noundef %out) #0 !dbg !9 {
entry:
  %a.addr = alloca ptr, align 8
  %out.addr = alloca ptr, align 8
  %s = alloca i32, align 4
  %i = alloca i32, align 4
  store ptr %a, ptr %a.addr, align 8
    #dbg_declare(ptr %a.addr, !18, !DIExpression(), !19)
  store ptr %out, ptr %out.addr, align 8
    #dbg_declare(ptr %out.addr, !20, !DIExpression(), !21)
    #dbg_declare(ptr %s, !22, !DIExpression(), !23)
  store i32 0, ptr %s, align 4, !dbg !23
    #dbg_declare(ptr %i, !24, !DIExpression(), !26)
  store i32 0, ptr %i, align 4, !dbg !26
  br label %for.cond, !dbg !27

for.cond:                                         ; preds = %for.inc, %entry
  %0 = load i32, ptr %i, align 4, !dbg !28
  %cmp = icmp slt i32 %0, 4, !dbg !30
  br i1 %cmp, label %for.body, label %for.end, !dbg !31

for.body:                                         ; preds = %for.cond
  %1 = load ptr, ptr %a.addr, align 8, !dbg !32
  %2 = load i32, ptr %i, align 4, !dbg !33
  %idxprom = sext i32 %2 to i64, !dbg !32
  %arrayidx = getelementptr inbounds i32, ptr %1, i64 %idxprom, !dbg !32
  %3 = load i32, ptr %arrayidx, align 4, !dbg !32
  %call = call noundef i32 @_ZL4flipi(i32 noundef %3), !dbg !34
  %4 = load i32, ptr %s, align 4, !dbg !35
  %add = add nsw i32 %4, %call, !dbg !35
  store i32 %add, ptr %s, align 4, !dbg !35
  %5 = load ptr, ptr %out.addr, align 8, !dbg !36
  store volatile i32 %add, ptr %5, align 4, !dbg !37
  br label %for.inc, !dbg !38

for.inc:                                          ; preds = %for.body
  %6 = load i32, ptr %i, align 4, !dbg !39
  %inc = add nsw i32 %6, 1, !dbg !39
  store i32 %inc, ptr %i, align 4, !dbg !39
  br label %for.cond, !dbg !40, !llvm.loop !41

for.end:                                          ; preds = %for.cond
  %7 = load i32, ptr %s, align 4, !dbg !45
  ret i32 %7, !dbg !46
}

; Function Attrs: mustprogress noinline nounwind optnone uwtable
define internal noundef i32 @_ZL4flipi(i32 noundef %x) #1 !dbg !47 {
entry:
  %x.addr = alloca i32, align 4
  store i32 %x, ptr %x.addr, align 4
    #dbg_declare(ptr %x.addr, !50, !DIExpression(), !51)
  %0 = load i32, ptr %x.addr, align 4, !dbg !52
  %xor = xor i32 %0, 5, !dbg !53
  ret i32 %xor, !dbg !54
}

; Function Attrs: mustprogress noinline optnone uwtable
define dso_local noundef i32 @_Z4bothii(i32 noundef %a, i32 noundef %b) #0 !dbg !55 {
entry:
  %a.addr = alloca i32, align 4
  %b.addr = alloca i32, align 4
  store i32 %a, ptr %a.addr, align 4
    #dbg_declare(ptr %a.addr, !58, !DIExpression(), !59)
  store i32 %b, ptr %b.addr, align 4
    #dbg_declare(ptr %b.addr, !60, !DIExpression(), !61)
  %0 = load i32, ptr %a.addr, align 4, !dbg !62
  %call = call noundef i32 @_ZL4flipi(i32 noundef %0), !dbg !63
  %1 = load i32, ptr %b.addr, align 4, !dbg !64
  %call1 = call noundef i32 @_Z4clipi(i32 noundef %1), !dbg !65
  %sub = sub nsw i32 %call, %call1, !dbg !66
  ret i32 %sub, !dbg !67
}

; Function Attrs: mustprogress noinline nounwind optnone uwtable
define linkonce_odr dso_local noundef i32 @_Z4clipi(i32 noundef %v) #1 comdat !dbg !68 {
entry:
  %v.addr = alloca i32, align 4
  store i32 %v, ptr %v.addr, align 4
    #dbg_declare(ptr %v.addr, !70, !DIExpression(), !71)
  %0 = load i32, ptr %v.addr, align 4, !dbg !72
  %cmp = icmp sgt i32 %0, 255, !dbg !73
  br i1 %cmp, label %cond.true, label %cond.false, !dbg !72

cond.true:                                        ; preds = %entry
  br label %cond.end, !dbg !72

cond.false:                                       ; preds = %entry
  %1 = load i32, ptr %v.addr, align 4, !dbg !74
  br label %cond.end, !dbg !72

cond.end:                                         ; preds = %cond.false, %cond.true
  %cond = phi i32 [ 255, %cond.true ], [ %1, %cond.false ], !dbg !72
  ret i32 %cond, !dbg !75
}

attributes #0 = { mustprogress noinline optnone uwtable "frame-pointer"="all" "min-legal-vector-width"="0" "no-trapping-math"="true" "stack-protector-buffer-size"="8" "target-cpu"="x86-64" "target-features"="+cmov,+cx8,+fxsr,+mmx,+sse,+sse2,+x87" "tune-cpu"="generic" }
attributes #1 = { mustprogress noinline nounwind optnone uwtable "frame-pointer"="all" "min-legal-vector-width"="0" "no-trapping-math"="true" "stack-protector-buffer-size"="8" "target-cpu"="x86-64" "target-features"="+cmov,+cx8,+fxsr,+mmx,+sse,+sse2,+x87" "tune-cpu"="generic" }

!llvm.dbg.cu = !{!0}
!llvm.module.flags = !{!2, !3, !4, !5, !6, !7}
!llvm.ident = !{!8}

!0 = distinct !DICompileUnit(language: DW_LANG_C_plus_plus_14, file: !1, producer: "Homebrew clang version 23.1.8", isOptimized: false, runtimeVersion: 0, emissionKind: FullDebug, splitDebugInlining: false, nameTableKind: None)
!1 = !DIFile(filename: "dot.cpp", directory: "/src", checksumkind: CSK_MD5, checksum: "281d6668ad3d26cc8fd4648ce1487d63")
!2 = !{i32 7, !"Dwarf Version", i32 5}
!3 = !{i32 2, !"Debug Info Version", i32 3}
!4 = !{i32 8, !"PIC Level", i32 2}
!5 = !{i32 7, !"PIE Level", i32 2}
!6 = !{i32 7, !"uwtable", i32 2}
!7 = !{i32 7, !"frame-pointer", i32 2}
!8 = !{!"Homebrew clang version 23.1.8"}
!9 = distinct !DISubprogram(name: "dot", linkageName: "_Z3dotPKiPVi", scope: !1, file: !1, line: 7, type: !10, scopeLine: 7, flags: DIFlagPrototyped, spFlags: DISPFlagDefinition, unit: !0, retainedNodes: !17)
!10 = !DISubroutineType(types: !11)
!11 = !{!12, !13, !15}
!12 = !DIBasicType(name: "int", size: 32, encoding: DW_ATE_signed)
!13 = !DIDerivedType(tag: DW_TAG_pointer_type, baseType: !14, size: 64)
!14 = !DIDerivedType(tag: DW_TAG_const_type, baseType: !12)
!15 = !DIDerivedType(tag: DW_TAG_pointer_type, baseType: !16, size: 64)
!16 = !DIDerivedType(tag: DW_TAG_volatile_type, baseType: !12)
!17 = !{}
!18 = !DILocalVariable(name: "a", arg: 1, scope: !9, file: !1, line: 7, type: !13)
!19 = !DILocation(line: 7, column: 20, scope: !9)
!20 = !DILocalVariable(name: "out", arg: 2, scope: !9, file: !1, line: 7, type: !15)
!21 = !DILocation(line: 7, column: 37, scope: !9)
!22 = !DILocalVariable(name: "s", scope: !9, file: !1, line: 8, type: !12)
!23 = !DILocation(line: 8, column: 9, scope: !9)
!24 = !DILocalVariable(name: "i", scope: !25, file: !1, line: 10, type: !12)
!25 = distinct !DILexicalBlock(scope: !9, file: !1, line: 10, column: 5)
!26 = !DILocation(line: 10, column: 14, scope: !25)
!27 = !DILocation(line: 10, column: 10, scope: !25)
!28 = !DILocation(line: 10, column: 21, scope: !29)
!29 = distinct !DILexicalBlock(scope: !25, file: !1, line: 10, column: 5)
!30 = !DILocation(line: 10, column: 23, scope: !29)
!31 = !DILocation(line: 10, column: 5, scope: !25)
!32 = !DILocation(line: 11, column: 26, scope: !29)
!33 = !DILocation(line: 11, column: 28, scope: !29)
!34 = !DILocation(line: 11, column: 21, scope: !29)
!35 = !DILocation(line: 11, column: 18, scope: !29)
!36 = !DILocation(line: 11, column: 10, scope: !29)
!37 = !DILocation(line: 11, column: 14, scope: !29)
!38 = !DILocation(line: 11, column: 9, scope: !29)
!39 = !DILocation(line: 10, column: 28, scope: !29)
!40 = !DILocation(line: 10, column: 5, scope: !29)
!41 = distinct !{!41, !31, !42, !43, !44}
!42 = !DILocation(line: 11, column: 30, scope: !25)
!43 = !{!"llvm.loop.mustprogress"}
!44 = !{!"llvm.loop.unroll.count", i32 4}
!45 = !DILocation(line: 12, column: 12, scope: !9)
!46 = !DILocation(line: 12, column: 5, scope: !9)
!47 = distinct !DISubprogram(name: "flip", linkageName: "_ZL4flipi", scope: !1, file: !1, line: 3, type: !48, scopeLine: 3, flags: DIFlagPrototyped, spFlags: DISPFlagLocalToUnit | DISPFlagDefinition, unit: !0, retainedNodes: !17)
!48 = !DISubroutineType(types: !49)
!49 = !{!12, !12}
!50 = !DILocalVariable(name: "x", arg: 1, scope: !47, file: !1, line: 3, type: !12)
!51 = !DILocation(line: 3, column: 21, scope: !47)
!52 = !DILocation(line: 4, column: 12, scope: !47)
!53 = !DILocation(line: 4, column: 14, scope: !47)
!54 = !DILocation(line: 4, column: 5, scope: !47)
!55 = distinct !DISubprogram(name: "both", linkageName: "_Z4bothii", scope: !1, file: !1, line: 15, type: !56, scopeLine: 15, flags: DIFlagPrototyped, spFlags: DISPFlagDefinition, unit: !0, retainedNodes: !17)
!56 = !DISubroutineType(types: !57)
!57 = !{!12, !12, !12}
!58 = !DILocalVariable(name: "a", arg: 1, scope: !55, file: !1, line: 15, type: !12)
!59 = !DILocation(line: 15, column: 14, scope: !55)
!60 = !DILocalVariable(name: "b", arg: 2, scope: !55, file: !1, line: 15, type: !12)
!61 = !DILocation(line: 15, column: 21, scope: !55)
!62 = !DILocation(line: 16, column: 17, scope: !55)
!63 = !DILocation(line: 16, column: 12, scope: !55)
!64 = !DILocation(line: 16, column: 27, scope: !55)
!65 = !DILocation(line: 16, column: 22, scope: !55)
!66 = !DILocation(line: 16, column: 20, scope: !55)
!67 = !DILocation(line: 16, column: 5, scope: !55)
!68 = distinct !DISubprogram(name: "clip", linkageName: "_Z4clipi", scope: !69, file: !69, line: 1, type: !48, scopeLine: 1, flags: DIFlagPrototyped, spFlags: DISPFlagDefinition, unit: !0, retainedNodes: !17)
!69 = !DIFile(filename: "../clip.hpp", directory: "/src", checksumkind: CSK_MD5, checksum: "79d3938eb5077923ed88fc31321018a9")
!70 = !DILocalVariable(name: "v", arg: 1, scope: !68, file: !69, line: 1, type: !12)
!71 = !DILocation(line: 1, column: 21, scope: !68)
!72 = !DILocation(line: 1, column: 33, scope: !68)
!73 = !DILocation(line: 1, column: 35, scope: !68)
!74 = !DILocation(line: 1, column: 49, scope: !68)
!75 = !DILocation(line: 1, column: 26, scope: !68)
