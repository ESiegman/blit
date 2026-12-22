; ModuleID = 'dot.cpp'
source_filename = "dot.cpp"
target datalayout = "e-m:e-p:64:64-i64:64-i128:128-n32:64-S128"
target triple = "riscv64-unknown-unknown-elf"

$_Z4clipi = comdat any

; Function Attrs: mustprogress noinline optnone
define dso_local noundef signext i32 @_Z3dotPKiPVi(ptr noundef %a, ptr noundef %out) #0 !dbg !10 {
entry:
  %a.addr = alloca ptr, align 8
  %out.addr = alloca ptr, align 8
  %s = alloca i32, align 4
  %i = alloca i32, align 4
  store ptr %a, ptr %a.addr, align 8
    #dbg_declare(ptr %a.addr, !19, !DIExpression(), !20)
  store ptr %out, ptr %out.addr, align 8
    #dbg_declare(ptr %out.addr, !21, !DIExpression(), !22)
    #dbg_declare(ptr %s, !23, !DIExpression(), !24)
  store i32 0, ptr %s, align 4, !dbg !24
    #dbg_declare(ptr %i, !25, !DIExpression(), !27)
  store i32 0, ptr %i, align 4, !dbg !27
  br label %for.cond, !dbg !28

for.cond:                                         ; preds = %for.inc, %entry
  %0 = load i32, ptr %i, align 4, !dbg !29
  %cmp = icmp slt i32 %0, 4, !dbg !31
  br i1 %cmp, label %for.body, label %for.end, !dbg !32

for.body:                                         ; preds = %for.cond
  %1 = load ptr, ptr %a.addr, align 8, !dbg !33
  %2 = load i32, ptr %i, align 4, !dbg !34
  %idxprom = sext i32 %2 to i64, !dbg !33
  %arrayidx = getelementptr inbounds i32, ptr %1, i64 %idxprom, !dbg !33
  %3 = load i32, ptr %arrayidx, align 4, !dbg !33
  %call = call noundef signext i32 @_ZL4flipi(i32 noundef signext %3), !dbg !35
  %4 = load i32, ptr %s, align 4, !dbg !36
  %add = add nsw i32 %4, %call, !dbg !36
  store i32 %add, ptr %s, align 4, !dbg !36
  %5 = load ptr, ptr %out.addr, align 8, !dbg !37
  store volatile i32 %add, ptr %5, align 4, !dbg !38
  br label %for.inc, !dbg !39

for.inc:                                          ; preds = %for.body
  %6 = load i32, ptr %i, align 4, !dbg !40
  %inc = add nsw i32 %6, 1, !dbg !40
  store i32 %inc, ptr %i, align 4, !dbg !40
  br label %for.cond, !dbg !41, !llvm.loop !42

for.end:                                          ; preds = %for.cond
  %7 = load i32, ptr %s, align 4, !dbg !46
  ret i32 %7, !dbg !47
}

; Function Attrs: mustprogress noinline nounwind optnone
define internal noundef signext i32 @_ZL4flipi(i32 noundef signext %x) #1 !dbg !48 {
entry:
  %x.addr = alloca i32, align 4
  store i32 %x, ptr %x.addr, align 4
    #dbg_declare(ptr %x.addr, !51, !DIExpression(), !52)
  %0 = load i32, ptr %x.addr, align 4, !dbg !53
  %xor = xor i32 %0, 5, !dbg !54
  ret i32 %xor, !dbg !55
}

; Function Attrs: mustprogress noinline optnone
define dso_local noundef signext i32 @_Z4bothii(i32 noundef signext %a, i32 noundef signext %b) #0 !dbg !56 {
entry:
  %a.addr = alloca i32, align 4
  %b.addr = alloca i32, align 4
  store i32 %a, ptr %a.addr, align 4
    #dbg_declare(ptr %a.addr, !59, !DIExpression(), !60)
  store i32 %b, ptr %b.addr, align 4
    #dbg_declare(ptr %b.addr, !61, !DIExpression(), !62)
  %0 = load i32, ptr %a.addr, align 4, !dbg !63
  %call = call noundef signext i32 @_ZL4flipi(i32 noundef signext %0), !dbg !64
  %1 = load i32, ptr %b.addr, align 4, !dbg !65
  %call1 = call noundef signext i32 @_Z4clipi(i32 noundef signext %1), !dbg !66
  %sub = sub nsw i32 %call, %call1, !dbg !67
  ret i32 %sub, !dbg !68
}

; Function Attrs: mustprogress noinline nounwind optnone
define linkonce_odr dso_local noundef signext i32 @_Z4clipi(i32 noundef signext %v) #1 comdat !dbg !69 {
entry:
  %v.addr = alloca i32, align 4
  store i32 %v, ptr %v.addr, align 4
    #dbg_declare(ptr %v.addr, !71, !DIExpression(), !72)
  %0 = load i32, ptr %v.addr, align 4, !dbg !73
  %cmp = icmp sgt i32 %0, 255, !dbg !74
  br i1 %cmp, label %cond.true, label %cond.false, !dbg !73

cond.true:                                        ; preds = %entry
  br label %cond.end, !dbg !73

cond.false:                                       ; preds = %entry
  %1 = load i32, ptr %v.addr, align 4, !dbg !75
  br label %cond.end, !dbg !73

cond.end:                                         ; preds = %cond.false, %cond.true
  %cond = phi i32 [ 255, %cond.true ], [ %1, %cond.false ], !dbg !73
  ret i32 %cond, !dbg !76
}

attributes #0 = { mustprogress noinline optnone "frame-pointer"="all" "no-trapping-math"="true" "stack-protector-buffer-size"="8" "target-cpu"="generic-rv64" "target-features"="+64bit,+a,+c,+i,+m,+relax,+zaamo,+zalrsc,+zca,+zmmul,-b,-d,-e,-experimental-p,-experimental-smpmpmt,-experimental-svukte,-experimental-xqccmt,-experimental-xsfmclic,-experimental-xsfsclic,-experimental-y,-experimental-zibi,-experimental-zicfilp,-experimental-zicfiss,-experimental-zvabd,-experimental-zvbc32e,-experimental-zvdot4a8i,-experimental-zvfbdota32f,-experimental-zvfbfa,-experimental-zvfofp8min,-experimental-zvfqwbdota8f,-experimental-zvfqwdota8f,-experimental-zvfwbdota16bf,-experimental-zvfwdota16bf,-experimental-zvkgs,-experimental-zvqwbdota16i,-experimental-zvqwbdota8i,-experimental-zvqwdota16i,-experimental-zvqwdota8i,-experimental-zvvfmm,-experimental-zvvmm,-experimental-zvvmtls,-experimental-zvvmttls,-experimental-zvzip,-f,-h,-q,-sdext,-sdtrig,-sha,-shcounterenw,-shgatpa,-shlcofideleg,-shtvala,-shvsatpa,-shvstvala,-shvstvecd,-smaia,-smcdeleg,-smcntrpmf,-smcsrind,-smctr,-smdbltrp,-smepmp,-smmpm,-smnpm,-smrnmi,-smstateen,-ssaia,-ssccfg,-ssccptr,-sscofpmf,-sscounterenw,-sscsrind,-ssctr,-ssdbltrp,-ssnpm,-sspm,-ssqosid,-ssstateen,-ssstrict,-sstc,-sstvala,-sstvecd,-ssu64xl,-supm,-svade,-svadu,-svbare,-svinval,-svnapot,-svpbmt,-svrsw60t59b,-svvptc,-v,-xaifet,-xandesbfhcvt,-xandesperf,-xandesvbfhcvt,-xandesvdot,-xandesvpackfph,-xandesvsinth,-xandesvsintload,-xcheriot,-xcvalu,-xcvbi,-xcvbitmanip,-xcvelw,-xcvmac,-xcvmem,-xcvsimd,-xmipscbop,-xmipscmov,-xmipsexectl,-xmipslsp,-xqccmp,-xqci,-xqcia,-xqciac,-xqcibi,-xqcibm,-xqcicli,-xqcicm,-xqcics,-xqcicsr,-xqciint,-xqciio,-xqcilb,-xqcili,-xqcilia,-xqcilo,-xqcilsm,-xqcisim,-xqcisls,-xqcisync,-xsfcease,-xsfmm128t,-xsfmm16t,-xsfmm32a,-xsfmm32a16f,-xsfmm32a32f,-xsfmm32a8f,-xsfmm32a8i,-xsfmm32t,-xsfmm64a64f,-xsfmm64t,-xsfmmbase,-xsfvcp,-xsfvfbfexp16e,-xsfvfexp16e,-xsfvfexp32e,-xsfvfexpa,-xsfvfexpa64e,-xsfvfnrclipxfqf,-xsfvfwmaccqqq,-xsfvqmaccdod,-xsfvqmaccqoq,-xsifivecdiscarddlone,-xsifivecflushdlone,-xsmtvdot,-xsmtvdotii,-xtheadba,-xtheadbb,-xtheadbs,-xtheadcmo,-xtheadcondmov,-xtheadfmemidx,-xtheadmac,-xtheadmemidx,-xtheadmempair,-xtheadsync,-xtheadvdot,-xventanacondops,-xwchc,-za128rs,-za64rs,-zabha,-zacas,-zalasr,-zama16b,-zawrs,-zba,-zbb,-zbc,-zbkb,-zbkc,-zbkx,-zbs,-zcb,-zcd,-zce,-zcf,-zclsd,-zcmop,-zcmp,-zcmt,-zdinx,-zfa,-zfbfmin,-zfh,-zfhmin,-zfinx,-zhinx,-zhinxmin,-zic64b,-zicbom,-zicbop,-zicboz,-ziccamoa,-ziccamoc,-ziccid,-ziccif,-zicclsm,-ziccrse,-zicntr,-zicond,-zicsr,-zifencei,-zihintntl,-zihintpause,-zihpm,-zilsd,-zimop,-zk,-zkn,-zknd,-zkne,-zknh,-zkr,-zks,-zksed,-zksh,-zkt,-ztso,-zvbb,-zvbc,-zve32f,-zve32x,-zve64d,-zve64f,-zve64x,-zvfbfmin,-zvfbfwma,-zvfh,-zvfhmin,-zvkb,-zvkg,-zvkn,-zvknc,-zvkned,-zvkng,-zvknha,-zvknhb,-zvks,-zvksc,-zvksed,-zvksg,-zvksh,-zvkt,-zvl1024b,-zvl128b,-zvl16384b,-zvl2048b,-zvl256b,-zvl32768b,-zvl32b,-zvl4096b,-zvl512b,-zvl64b,-zvl65536b,-zvl8192b" }
attributes #1 = { mustprogress noinline nounwind optnone "frame-pointer"="all" "no-trapping-math"="true" "stack-protector-buffer-size"="8" "target-cpu"="generic-rv64" "target-features"="+64bit,+a,+c,+i,+m,+relax,+zaamo,+zalrsc,+zca,+zmmul,-b,-d,-e,-experimental-p,-experimental-smpmpmt,-experimental-svukte,-experimental-xqccmt,-experimental-xsfmclic,-experimental-xsfsclic,-experimental-y,-experimental-zibi,-experimental-zicfilp,-experimental-zicfiss,-experimental-zvabd,-experimental-zvbc32e,-experimental-zvdot4a8i,-experimental-zvfbdota32f,-experimental-zvfbfa,-experimental-zvfofp8min,-experimental-zvfqwbdota8f,-experimental-zvfqwdota8f,-experimental-zvfwbdota16bf,-experimental-zvfwdota16bf,-experimental-zvkgs,-experimental-zvqwbdota16i,-experimental-zvqwbdota8i,-experimental-zvqwdota16i,-experimental-zvqwdota8i,-experimental-zvvfmm,-experimental-zvvmm,-experimental-zvvmtls,-experimental-zvvmttls,-experimental-zvzip,-f,-h,-q,-sdext,-sdtrig,-sha,-shcounterenw,-shgatpa,-shlcofideleg,-shtvala,-shvsatpa,-shvstvala,-shvstvecd,-smaia,-smcdeleg,-smcntrpmf,-smcsrind,-smctr,-smdbltrp,-smepmp,-smmpm,-smnpm,-smrnmi,-smstateen,-ssaia,-ssccfg,-ssccptr,-sscofpmf,-sscounterenw,-sscsrind,-ssctr,-ssdbltrp,-ssnpm,-sspm,-ssqosid,-ssstateen,-ssstrict,-sstc,-sstvala,-sstvecd,-ssu64xl,-supm,-svade,-svadu,-svbare,-svinval,-svnapot,-svpbmt,-svrsw60t59b,-svvptc,-v,-xaifet,-xandesbfhcvt,-xandesperf,-xandesvbfhcvt,-xandesvdot,-xandesvpackfph,-xandesvsinth,-xandesvsintload,-xcheriot,-xcvalu,-xcvbi,-xcvbitmanip,-xcvelw,-xcvmac,-xcvmem,-xcvsimd,-xmipscbop,-xmipscmov,-xmipsexectl,-xmipslsp,-xqccmp,-xqci,-xqcia,-xqciac,-xqcibi,-xqcibm,-xqcicli,-xqcicm,-xqcics,-xqcicsr,-xqciint,-xqciio,-xqcilb,-xqcili,-xqcilia,-xqcilo,-xqcilsm,-xqcisim,-xqcisls,-xqcisync,-xsfcease,-xsfmm128t,-xsfmm16t,-xsfmm32a,-xsfmm32a16f,-xsfmm32a32f,-xsfmm32a8f,-xsfmm32a8i,-xsfmm32t,-xsfmm64a64f,-xsfmm64t,-xsfmmbase,-xsfvcp,-xsfvfbfexp16e,-xsfvfexp16e,-xsfvfexp32e,-xsfvfexpa,-xsfvfexpa64e,-xsfvfnrclipxfqf,-xsfvfwmaccqqq,-xsfvqmaccdod,-xsfvqmaccqoq,-xsifivecdiscarddlone,-xsifivecflushdlone,-xsmtvdot,-xsmtvdotii,-xtheadba,-xtheadbb,-xtheadbs,-xtheadcmo,-xtheadcondmov,-xtheadfmemidx,-xtheadmac,-xtheadmemidx,-xtheadmempair,-xtheadsync,-xtheadvdot,-xventanacondops,-xwchc,-za128rs,-za64rs,-zabha,-zacas,-zalasr,-zama16b,-zawrs,-zba,-zbb,-zbc,-zbkb,-zbkc,-zbkx,-zbs,-zcb,-zcd,-zce,-zcf,-zclsd,-zcmop,-zcmp,-zcmt,-zdinx,-zfa,-zfbfmin,-zfh,-zfhmin,-zfinx,-zhinx,-zhinxmin,-zic64b,-zicbom,-zicbop,-zicboz,-ziccamoa,-ziccamoc,-ziccid,-ziccif,-zicclsm,-ziccrse,-zicntr,-zicond,-zicsr,-zifencei,-zihintntl,-zihintpause,-zihpm,-zilsd,-zimop,-zk,-zkn,-zknd,-zkne,-zknh,-zkr,-zks,-zksed,-zksh,-zkt,-ztso,-zvbb,-zvbc,-zve32f,-zve32x,-zve64d,-zve64f,-zve64x,-zvfbfmin,-zvfbfwma,-zvfh,-zvfhmin,-zvkb,-zvkg,-zvkn,-zvknc,-zvkned,-zvkng,-zvknha,-zvknhb,-zvks,-zvksc,-zvksed,-zvksg,-zvksh,-zvkt,-zvl1024b,-zvl128b,-zvl16384b,-zvl2048b,-zvl256b,-zvl32768b,-zvl32b,-zvl4096b,-zvl512b,-zvl64b,-zvl65536b,-zvl8192b" }

!llvm.dbg.cu = !{!0}
!llvm.module.flags = !{!2, !3, !4, !5, !7, !8}
!llvm.ident = !{!9}

!0 = distinct !DICompileUnit(language: DW_LANG_C_plus_plus_14, file: !1, producer: "Homebrew clang version 23.1.8", isOptimized: false, runtimeVersion: 0, emissionKind: FullDebug, splitDebugInlining: false, nameTableKind: None)
!1 = !DIFile(filename: "dot.cpp", directory: "/src", checksumkind: CSK_MD5, checksum: "281d6668ad3d26cc8fd4648ce1487d63")
!2 = !{i32 7, !"Dwarf Version", i32 5}
!3 = !{i32 2, !"Debug Info Version", i32 3}
!4 = !{i32 1, !"target-abi", !"lp64"}
!5 = !{i32 6, !"riscv-isa", !6}
!6 = !{!"rv64i2p1_m2p0_a2p1_c2p0_zmmul1p0_zaamo1p0_zalrsc1p0_zca1p0"}
!7 = !{i32 7, !"frame-pointer", i32 2}
!8 = !{i32 8, !"SmallDataLimit", i32 0}
!9 = !{!"Homebrew clang version 23.1.8"}
!10 = distinct !DISubprogram(name: "dot", linkageName: "_Z3dotPKiPVi", scope: !1, file: !1, line: 7, type: !11, scopeLine: 7, flags: DIFlagPrototyped, spFlags: DISPFlagDefinition, unit: !0, retainedNodes: !18)
!11 = !DISubroutineType(types: !12)
!12 = !{!13, !14, !16}
!13 = !DIBasicType(name: "int", size: 32, encoding: DW_ATE_signed)
!14 = !DIDerivedType(tag: DW_TAG_pointer_type, baseType: !15, size: 64)
!15 = !DIDerivedType(tag: DW_TAG_const_type, baseType: !13)
!16 = !DIDerivedType(tag: DW_TAG_pointer_type, baseType: !17, size: 64)
!17 = !DIDerivedType(tag: DW_TAG_volatile_type, baseType: !13)
!18 = !{}
!19 = !DILocalVariable(name: "a", arg: 1, scope: !10, file: !1, line: 7, type: !14)
!20 = !DILocation(line: 7, column: 20, scope: !10)
!21 = !DILocalVariable(name: "out", arg: 2, scope: !10, file: !1, line: 7, type: !16)
!22 = !DILocation(line: 7, column: 37, scope: !10)
!23 = !DILocalVariable(name: "s", scope: !10, file: !1, line: 8, type: !13)
!24 = !DILocation(line: 8, column: 9, scope: !10)
!25 = !DILocalVariable(name: "i", scope: !26, file: !1, line: 10, type: !13)
!26 = distinct !DILexicalBlock(scope: !10, file: !1, line: 10, column: 5)
!27 = !DILocation(line: 10, column: 14, scope: !26)
!28 = !DILocation(line: 10, column: 10, scope: !26)
!29 = !DILocation(line: 10, column: 21, scope: !30)
!30 = distinct !DILexicalBlock(scope: !26, file: !1, line: 10, column: 5)
!31 = !DILocation(line: 10, column: 23, scope: !30)
!32 = !DILocation(line: 10, column: 5, scope: !26)
!33 = !DILocation(line: 11, column: 26, scope: !30)
!34 = !DILocation(line: 11, column: 28, scope: !30)
!35 = !DILocation(line: 11, column: 21, scope: !30)
!36 = !DILocation(line: 11, column: 18, scope: !30)
!37 = !DILocation(line: 11, column: 10, scope: !30)
!38 = !DILocation(line: 11, column: 14, scope: !30)
!39 = !DILocation(line: 11, column: 9, scope: !30)
!40 = !DILocation(line: 10, column: 28, scope: !30)
!41 = !DILocation(line: 10, column: 5, scope: !30)
!42 = distinct !{!42, !32, !43, !44, !45}
!43 = !DILocation(line: 11, column: 30, scope: !26)
!44 = !{!"llvm.loop.mustprogress"}
!45 = !{!"llvm.loop.unroll.count", i32 4}
!46 = !DILocation(line: 12, column: 12, scope: !10)
!47 = !DILocation(line: 12, column: 5, scope: !10)
!48 = distinct !DISubprogram(name: "flip", linkageName: "_ZL4flipi", scope: !1, file: !1, line: 3, type: !49, scopeLine: 3, flags: DIFlagPrototyped, spFlags: DISPFlagLocalToUnit | DISPFlagDefinition, unit: !0, retainedNodes: !18)
!49 = !DISubroutineType(types: !50)
!50 = !{!13, !13}
!51 = !DILocalVariable(name: "x", arg: 1, scope: !48, file: !1, line: 3, type: !13)
!52 = !DILocation(line: 3, column: 21, scope: !48)
!53 = !DILocation(line: 4, column: 12, scope: !48)
!54 = !DILocation(line: 4, column: 14, scope: !48)
!55 = !DILocation(line: 4, column: 5, scope: !48)
!56 = distinct !DISubprogram(name: "both", linkageName: "_Z4bothii", scope: !1, file: !1, line: 15, type: !57, scopeLine: 15, flags: DIFlagPrototyped, spFlags: DISPFlagDefinition, unit: !0, retainedNodes: !18)
!57 = !DISubroutineType(types: !58)
!58 = !{!13, !13, !13}
!59 = !DILocalVariable(name: "a", arg: 1, scope: !56, file: !1, line: 15, type: !13)
!60 = !DILocation(line: 15, column: 14, scope: !56)
!61 = !DILocalVariable(name: "b", arg: 2, scope: !56, file: !1, line: 15, type: !13)
!62 = !DILocation(line: 15, column: 21, scope: !56)
!63 = !DILocation(line: 16, column: 17, scope: !56)
!64 = !DILocation(line: 16, column: 12, scope: !56)
!65 = !DILocation(line: 16, column: 27, scope: !56)
!66 = !DILocation(line: 16, column: 22, scope: !56)
!67 = !DILocation(line: 16, column: 20, scope: !56)
!68 = !DILocation(line: 16, column: 5, scope: !56)
!69 = distinct !DISubprogram(name: "clip", linkageName: "_Z4clipi", scope: !70, file: !70, line: 1, type: !49, scopeLine: 1, flags: DIFlagPrototyped, spFlags: DISPFlagDefinition, unit: !0, retainedNodes: !18)
!70 = !DIFile(filename: "../clip.hpp", directory: "/src", checksumkind: CSK_MD5, checksum: "79d3938eb5077923ed88fc31321018a9")
!71 = !DILocalVariable(name: "v", arg: 1, scope: !69, file: !70, line: 1, type: !13)
!72 = !DILocation(line: 1, column: 21, scope: !69)
!73 = !DILocation(line: 1, column: 33, scope: !69)
!74 = !DILocation(line: 1, column: 35, scope: !69)
!75 = !DILocation(line: 1, column: 49, scope: !69)
!76 = !DILocation(line: 1, column: 26, scope: !69)
