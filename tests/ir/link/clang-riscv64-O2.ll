; ModuleID = 'dot.cpp'
source_filename = "dot.cpp"
target datalayout = "e-m:e-p:64:64-i64:64-i128:128-n32:64-S128"
target triple = "riscv64-unknown-unknown-elf"

; Function Attrs: mustprogress nofree norecurse nosync nounwind memory(argmem: readwrite, inaccessiblemem: readwrite)
define dso_local noundef signext i32 @_Z3dotPKiPVi(ptr nofree noundef readonly captures(none) %a, ptr nofree noundef captures(address) %out) local_unnamed_addr #0 !dbg !15 {
entry:
    #dbg_value(ptr %a, !24, !DIExpression(), !29)
    #dbg_value(ptr %out, !25, !DIExpression(), !29)
    #dbg_value(i32 0, !26, !DIExpression(), !29)
    #dbg_value(i32 0, !27, !DIExpression(), !30)
    #dbg_value(i64 0, !27, !DIExpression(), !30)
    #dbg_value(i32 0, !26, !DIExpression(), !29)
  %0 = load i32, ptr %a, align 4, !dbg !31, !tbaa !33
    #dbg_value(i32 %0, !34, !DIExpression(), !39)
  %xor.i = xor i32 %0, 5, !dbg !41
    #dbg_value(i32 %xor.i, !26, !DIExpression(), !29)
  store volatile i32 %xor.i, ptr %out, align 4, !dbg !42, !tbaa !33
    #dbg_value(i64 1, !27, !DIExpression(), !30)
  %arrayidx.1 = getelementptr inbounds nuw i8, ptr %a, i64 4, !dbg !31
  %1 = load i32, ptr %arrayidx.1, align 4, !dbg !31, !tbaa !33
    #dbg_value(i32 %1, !34, !DIExpression(), !39)
  %xor.i.1 = xor i32 %1, 5, !dbg !43
  %add.1 = add nsw i32 %xor.i.1, %xor.i, !dbg !44
    #dbg_value(i32 %add.1, !26, !DIExpression(), !29)
  store volatile i32 %add.1, ptr %out, align 4, !dbg !45, !tbaa !33
    #dbg_value(i64 2, !27, !DIExpression(), !30)
  %arrayidx.2 = getelementptr inbounds nuw i8, ptr %a, i64 8, !dbg !31
  %2 = load i32, ptr %arrayidx.2, align 4, !dbg !31, !tbaa !33
    #dbg_value(i32 %2, !34, !DIExpression(), !39)
  %xor.i.2 = xor i32 %2, 5, !dbg !46
  %add.2 = add nsw i32 %xor.i.2, %add.1, !dbg !47
    #dbg_value(i32 %add.2, !26, !DIExpression(), !29)
  store volatile i32 %add.2, ptr %out, align 4, !dbg !48, !tbaa !33
    #dbg_value(i64 3, !27, !DIExpression(), !30)
  %arrayidx.3 = getelementptr inbounds nuw i8, ptr %a, i64 12, !dbg !31
  %3 = load i32, ptr %arrayidx.3, align 4, !dbg !31, !tbaa !33
    #dbg_value(i32 %3, !34, !DIExpression(), !39)
  %xor.i.3 = xor i32 %3, 5, !dbg !49
  %add.3 = add nsw i32 %xor.i.3, %add.2, !dbg !50
    #dbg_value(i32 %add.3, !26, !DIExpression(), !29)
  store volatile i32 %add.3, ptr %out, align 4, !dbg !51, !tbaa !33
    #dbg_value(i64 4, !27, !DIExpression(), !30)
  ret i32 %add.3, !dbg !52
}

; Function Attrs: mustprogress nofree norecurse nosync nounwind willreturn memory(none)
define dso_local noundef signext i32 @_Z4bothii(i32 noundef signext %a, i32 noundef signext %b) local_unnamed_addr #1 !dbg !53 {
entry:
    #dbg_value(i32 %a, !57, !DIExpression(), !59)
    #dbg_value(i32 %b, !58, !DIExpression(), !59)
    #dbg_value(i32 %a, !34, !DIExpression(), !60)
  %xor.i = xor i32 %a, 5, !dbg !62
    #dbg_value(i32 %b, !63, !DIExpression(), !67)
  %cond.i = tail call noundef i32 @llvm.smin.i32(i32 %b, i32 255), !dbg !69
  %sub = sub nsw i32 %xor.i, %cond.i, !dbg !70
  ret i32 %sub, !dbg !71
}

; Function Attrs: nocallback nocreateundeforpoison nofree nosync nounwind speculatable willreturn memory(none)
declare i32 @llvm.smin.i32(i32, i32) #2

attributes #0 = { mustprogress nofree norecurse nosync nounwind memory(argmem: readwrite, inaccessiblemem: readwrite) "no-trapping-math"="true" "stack-protector-buffer-size"="8" "target-cpu"="generic-rv64" "target-features"="+64bit,+a,+c,+i,+m,+relax,+zaamo,+zalrsc,+zca,+zmmul,-b,-d,-e,-experimental-p,-experimental-smpmpmt,-experimental-svukte,-experimental-xqccmt,-experimental-xsfmclic,-experimental-xsfsclic,-experimental-y,-experimental-zibi,-experimental-zicfilp,-experimental-zicfiss,-experimental-zvabd,-experimental-zvbc32e,-experimental-zvdot4a8i,-experimental-zvfbdota32f,-experimental-zvfbfa,-experimental-zvfofp8min,-experimental-zvfqwbdota8f,-experimental-zvfqwdota8f,-experimental-zvfwbdota16bf,-experimental-zvfwdota16bf,-experimental-zvkgs,-experimental-zvqwbdota16i,-experimental-zvqwbdota8i,-experimental-zvqwdota16i,-experimental-zvqwdota8i,-experimental-zvvfmm,-experimental-zvvmm,-experimental-zvvmtls,-experimental-zvvmttls,-experimental-zvzip,-f,-h,-q,-sdext,-sdtrig,-sha,-shcounterenw,-shgatpa,-shlcofideleg,-shtvala,-shvsatpa,-shvstvala,-shvstvecd,-smaia,-smcdeleg,-smcntrpmf,-smcsrind,-smctr,-smdbltrp,-smepmp,-smmpm,-smnpm,-smrnmi,-smstateen,-ssaia,-ssccfg,-ssccptr,-sscofpmf,-sscounterenw,-sscsrind,-ssctr,-ssdbltrp,-ssnpm,-sspm,-ssqosid,-ssstateen,-ssstrict,-sstc,-sstvala,-sstvecd,-ssu64xl,-supm,-svade,-svadu,-svbare,-svinval,-svnapot,-svpbmt,-svrsw60t59b,-svvptc,-v,-xaifet,-xandesbfhcvt,-xandesperf,-xandesvbfhcvt,-xandesvdot,-xandesvpackfph,-xandesvsinth,-xandesvsintload,-xcheriot,-xcvalu,-xcvbi,-xcvbitmanip,-xcvelw,-xcvmac,-xcvmem,-xcvsimd,-xmipscbop,-xmipscmov,-xmipsexectl,-xmipslsp,-xqccmp,-xqci,-xqcia,-xqciac,-xqcibi,-xqcibm,-xqcicli,-xqcicm,-xqcics,-xqcicsr,-xqciint,-xqciio,-xqcilb,-xqcili,-xqcilia,-xqcilo,-xqcilsm,-xqcisim,-xqcisls,-xqcisync,-xsfcease,-xsfmm128t,-xsfmm16t,-xsfmm32a,-xsfmm32a16f,-xsfmm32a32f,-xsfmm32a8f,-xsfmm32a8i,-xsfmm32t,-xsfmm64a64f,-xsfmm64t,-xsfmmbase,-xsfvcp,-xsfvfbfexp16e,-xsfvfexp16e,-xsfvfexp32e,-xsfvfexpa,-xsfvfexpa64e,-xsfvfnrclipxfqf,-xsfvfwmaccqqq,-xsfvqmaccdod,-xsfvqmaccqoq,-xsifivecdiscarddlone,-xsifivecflushdlone,-xsmtvdot,-xsmtvdotii,-xtheadba,-xtheadbb,-xtheadbs,-xtheadcmo,-xtheadcondmov,-xtheadfmemidx,-xtheadmac,-xtheadmemidx,-xtheadmempair,-xtheadsync,-xtheadvdot,-xventanacondops,-xwchc,-za128rs,-za64rs,-zabha,-zacas,-zalasr,-zama16b,-zawrs,-zba,-zbb,-zbc,-zbkb,-zbkc,-zbkx,-zbs,-zcb,-zcd,-zce,-zcf,-zclsd,-zcmop,-zcmp,-zcmt,-zdinx,-zfa,-zfbfmin,-zfh,-zfhmin,-zfinx,-zhinx,-zhinxmin,-zic64b,-zicbom,-zicbop,-zicboz,-ziccamoa,-ziccamoc,-ziccid,-ziccif,-zicclsm,-ziccrse,-zicntr,-zicond,-zicsr,-zifencei,-zihintntl,-zihintpause,-zihpm,-zilsd,-zimop,-zk,-zkn,-zknd,-zkne,-zknh,-zkr,-zks,-zksed,-zksh,-zkt,-ztso,-zvbb,-zvbc,-zve32f,-zve32x,-zve64d,-zve64f,-zve64x,-zvfbfmin,-zvfbfwma,-zvfh,-zvfhmin,-zvkb,-zvkg,-zvkn,-zvknc,-zvkned,-zvkng,-zvknha,-zvknhb,-zvks,-zvksc,-zvksed,-zvksg,-zvksh,-zvkt,-zvl1024b,-zvl128b,-zvl16384b,-zvl2048b,-zvl256b,-zvl32768b,-zvl32b,-zvl4096b,-zvl512b,-zvl64b,-zvl65536b,-zvl8192b" }
attributes #1 = { mustprogress nofree norecurse nosync nounwind willreturn memory(none) "no-trapping-math"="true" "stack-protector-buffer-size"="8" "target-cpu"="generic-rv64" "target-features"="+64bit,+a,+c,+i,+m,+relax,+zaamo,+zalrsc,+zca,+zmmul,-b,-d,-e,-experimental-p,-experimental-smpmpmt,-experimental-svukte,-experimental-xqccmt,-experimental-xsfmclic,-experimental-xsfsclic,-experimental-y,-experimental-zibi,-experimental-zicfilp,-experimental-zicfiss,-experimental-zvabd,-experimental-zvbc32e,-experimental-zvdot4a8i,-experimental-zvfbdota32f,-experimental-zvfbfa,-experimental-zvfofp8min,-experimental-zvfqwbdota8f,-experimental-zvfqwdota8f,-experimental-zvfwbdota16bf,-experimental-zvfwdota16bf,-experimental-zvkgs,-experimental-zvqwbdota16i,-experimental-zvqwbdota8i,-experimental-zvqwdota16i,-experimental-zvqwdota8i,-experimental-zvvfmm,-experimental-zvvmm,-experimental-zvvmtls,-experimental-zvvmttls,-experimental-zvzip,-f,-h,-q,-sdext,-sdtrig,-sha,-shcounterenw,-shgatpa,-shlcofideleg,-shtvala,-shvsatpa,-shvstvala,-shvstvecd,-smaia,-smcdeleg,-smcntrpmf,-smcsrind,-smctr,-smdbltrp,-smepmp,-smmpm,-smnpm,-smrnmi,-smstateen,-ssaia,-ssccfg,-ssccptr,-sscofpmf,-sscounterenw,-sscsrind,-ssctr,-ssdbltrp,-ssnpm,-sspm,-ssqosid,-ssstateen,-ssstrict,-sstc,-sstvala,-sstvecd,-ssu64xl,-supm,-svade,-svadu,-svbare,-svinval,-svnapot,-svpbmt,-svrsw60t59b,-svvptc,-v,-xaifet,-xandesbfhcvt,-xandesperf,-xandesvbfhcvt,-xandesvdot,-xandesvpackfph,-xandesvsinth,-xandesvsintload,-xcheriot,-xcvalu,-xcvbi,-xcvbitmanip,-xcvelw,-xcvmac,-xcvmem,-xcvsimd,-xmipscbop,-xmipscmov,-xmipsexectl,-xmipslsp,-xqccmp,-xqci,-xqcia,-xqciac,-xqcibi,-xqcibm,-xqcicli,-xqcicm,-xqcics,-xqcicsr,-xqciint,-xqciio,-xqcilb,-xqcili,-xqcilia,-xqcilo,-xqcilsm,-xqcisim,-xqcisls,-xqcisync,-xsfcease,-xsfmm128t,-xsfmm16t,-xsfmm32a,-xsfmm32a16f,-xsfmm32a32f,-xsfmm32a8f,-xsfmm32a8i,-xsfmm32t,-xsfmm64a64f,-xsfmm64t,-xsfmmbase,-xsfvcp,-xsfvfbfexp16e,-xsfvfexp16e,-xsfvfexp32e,-xsfvfexpa,-xsfvfexpa64e,-xsfvfnrclipxfqf,-xsfvfwmaccqqq,-xsfvqmaccdod,-xsfvqmaccqoq,-xsifivecdiscarddlone,-xsifivecflushdlone,-xsmtvdot,-xsmtvdotii,-xtheadba,-xtheadbb,-xtheadbs,-xtheadcmo,-xtheadcondmov,-xtheadfmemidx,-xtheadmac,-xtheadmemidx,-xtheadmempair,-xtheadsync,-xtheadvdot,-xventanacondops,-xwchc,-za128rs,-za64rs,-zabha,-zacas,-zalasr,-zama16b,-zawrs,-zba,-zbb,-zbc,-zbkb,-zbkc,-zbkx,-zbs,-zcb,-zcd,-zce,-zcf,-zclsd,-zcmop,-zcmp,-zcmt,-zdinx,-zfa,-zfbfmin,-zfh,-zfhmin,-zfinx,-zhinx,-zhinxmin,-zic64b,-zicbom,-zicbop,-zicboz,-ziccamoa,-ziccamoc,-ziccid,-ziccif,-zicclsm,-ziccrse,-zicntr,-zicond,-zicsr,-zifencei,-zihintntl,-zihintpause,-zihpm,-zilsd,-zimop,-zk,-zkn,-zknd,-zkne,-zknh,-zkr,-zks,-zksed,-zksh,-zkt,-ztso,-zvbb,-zvbc,-zve32f,-zve32x,-zve64d,-zve64f,-zve64x,-zvfbfmin,-zvfbfwma,-zvfh,-zvfhmin,-zvkb,-zvkg,-zvkn,-zvknc,-zvkned,-zvkng,-zvknha,-zvknhb,-zvks,-zvksc,-zvksed,-zvksg,-zvksh,-zvkt,-zvl1024b,-zvl128b,-zvl16384b,-zvl2048b,-zvl256b,-zvl32768b,-zvl32b,-zvl4096b,-zvl512b,-zvl64b,-zvl65536b,-zvl8192b" }
attributes #2 = { nocallback nocreateundeforpoison nofree nosync nounwind speculatable willreturn memory(none) }

!llvm.dbg.cu = !{!0}
!llvm.module.flags = !{!2, !3, !4, !5, !7, !8}
!llvm.ident = !{!9}
!llvm.errno.tbaa = !{!10}

!0 = distinct !DICompileUnit(language: DW_LANG_C_plus_plus_14, file: !1, producer: "Homebrew clang version 23.1.8", isOptimized: true, runtimeVersion: 0, emissionKind: FullDebug, splitDebugInlining: false, nameTableKind: None)
!1 = !DIFile(filename: "dot.cpp", directory: "/src", checksumkind: CSK_MD5, checksum: "281d6668ad3d26cc8fd4648ce1487d63")
!2 = !{i32 7, !"Dwarf Version", i32 5}
!3 = !{i32 2, !"Debug Info Version", i32 3}
!4 = !{i32 1, !"target-abi", !"lp64"}
!5 = !{i32 6, !"riscv-isa", !6}
!6 = !{!"rv64i2p1_m2p0_a2p1_c2p0_zmmul1p0_zaamo1p0_zalrsc1p0_zca1p0"}
!7 = !{i32 8, !"SmallDataLimit", i32 0}
!8 = !{i32 7, !"debug-info-assignment-tracking", i1 true}
!9 = !{!"Homebrew clang version 23.1.8"}
!10 = !{!11, !12, i64 0}
!11 = !{!"__libc_errno", !12, i64 0}
!12 = !{!"int", !13, i64 0}
!13 = !{!"omnipotent char", !14, i64 0}
!14 = !{!"Simple C++ TBAA"}
!15 = distinct !DISubprogram(name: "dot", linkageName: "_Z3dotPKiPVi", scope: !1, file: !1, line: 7, type: !16, scopeLine: 7, flags: DIFlagPrototyped | DIFlagAllCallsDescribed, spFlags: DISPFlagDefinition | DISPFlagOptimized, unit: !0, retainedNodes: !23, keyInstructions: true)
!16 = !DISubroutineType(types: !17)
!17 = !{!18, !19, !21}
!18 = !DIBasicType(name: "int", size: 32, encoding: DW_ATE_signed)
!19 = !DIDerivedType(tag: DW_TAG_pointer_type, baseType: !20, size: 64)
!20 = !DIDerivedType(tag: DW_TAG_const_type, baseType: !18)
!21 = !DIDerivedType(tag: DW_TAG_pointer_type, baseType: !22, size: 64)
!22 = !DIDerivedType(tag: DW_TAG_volatile_type, baseType: !18)
!23 = !{!24, !25, !26, !27}
!24 = !DILocalVariable(name: "a", arg: 1, scope: !15, file: !1, line: 7, type: !19)
!25 = !DILocalVariable(name: "out", arg: 2, scope: !15, file: !1, line: 7, type: !21)
!26 = !DILocalVariable(name: "s", scope: !15, file: !1, line: 8, type: !18)
!27 = !DILocalVariable(name: "i", scope: !28, file: !1, line: 10, type: !18)
!28 = distinct !DILexicalBlock(scope: !15, file: !1, line: 10, column: 5)
!29 = !DILocation(line: 0, scope: !15)
!30 = !DILocation(line: 0, scope: !28)
!31 = !DILocation(line: 11, column: 26, scope: !32)
!32 = distinct !DILexicalBlock(scope: !28, file: !1, line: 10, column: 5)
!33 = !{!12, !12, i64 0}
!34 = !DILocalVariable(name: "x", arg: 1, scope: !35, file: !1, line: 3, type: !18)
!35 = distinct !DISubprogram(name: "flip", linkageName: "_ZL4flipi", scope: !1, file: !1, line: 3, type: !36, scopeLine: 3, flags: DIFlagPrototyped | DIFlagAllCallsDescribed, spFlags: DISPFlagLocalToUnit | DISPFlagDefinition | DISPFlagOptimized, unit: !0, retainedNodes: !38, keyInstructions: true)
!36 = !DISubroutineType(types: !37)
!37 = !{!18, !18}
!38 = !{!34}
!39 = !DILocation(line: 0, scope: !35, inlinedAt: !40)
!40 = distinct !DILocation(line: 11, column: 21, scope: !32)
!41 = !DILocation(line: 4, column: 14, scope: !35, inlinedAt: !40, atomGroup: 1, atomRank: 2)
!42 = !DILocation(line: 11, column: 14, scope: !32, atomGroup: 5, atomRank: 1)
!43 = !DILocation(line: 4, column: 14, scope: !35, inlinedAt: !40, atomGroup: 13, atomRank: 2)
!44 = !DILocation(line: 11, column: 18, scope: !32, atomGroup: 14, atomRank: 2)
!45 = !DILocation(line: 11, column: 14, scope: !32, atomGroup: 14, atomRank: 1)
!46 = !DILocation(line: 4, column: 14, scope: !35, inlinedAt: !40, atomGroup: 18, atomRank: 2)
!47 = !DILocation(line: 11, column: 18, scope: !32, atomGroup: 19, atomRank: 2)
!48 = !DILocation(line: 11, column: 14, scope: !32, atomGroup: 19, atomRank: 1)
!49 = !DILocation(line: 4, column: 14, scope: !35, inlinedAt: !40, atomGroup: 23, atomRank: 2)
!50 = !DILocation(line: 11, column: 18, scope: !32, atomGroup: 24, atomRank: 2)
!51 = !DILocation(line: 11, column: 14, scope: !32, atomGroup: 24, atomRank: 1)
!52 = !DILocation(line: 12, column: 5, scope: !15, atomGroup: 10, atomRank: 1)
!53 = distinct !DISubprogram(name: "both", linkageName: "_Z4bothii", scope: !1, file: !1, line: 15, type: !54, scopeLine: 15, flags: DIFlagPrototyped | DIFlagAllCallsDescribed, spFlags: DISPFlagDefinition | DISPFlagOptimized, unit: !0, retainedNodes: !56, keyInstructions: true)
!54 = !DISubroutineType(types: !55)
!55 = !{!18, !18, !18}
!56 = !{!57, !58}
!57 = !DILocalVariable(name: "a", arg: 1, scope: !53, file: !1, line: 15, type: !18)
!58 = !DILocalVariable(name: "b", arg: 2, scope: !53, file: !1, line: 15, type: !18)
!59 = !DILocation(line: 0, scope: !53)
!60 = !DILocation(line: 0, scope: !35, inlinedAt: !61)
!61 = distinct !DILocation(line: 16, column: 12, scope: !53)
!62 = !DILocation(line: 4, column: 14, scope: !35, inlinedAt: !61, atomGroup: 1, atomRank: 2)
!63 = !DILocalVariable(name: "v", arg: 1, scope: !64, file: !65, line: 1, type: !18)
!64 = distinct !DISubprogram(name: "clip", linkageName: "_Z4clipi", scope: !65, file: !65, line: 1, type: !36, scopeLine: 1, flags: DIFlagPrototyped | DIFlagAllCallsDescribed, spFlags: DISPFlagDefinition | DISPFlagOptimized, unit: !0, retainedNodes: !66, keyInstructions: true)
!65 = !DIFile(filename: "../clip.hpp", directory: "/src", checksumkind: CSK_MD5, checksum: "79d3938eb5077923ed88fc31321018a9")
!66 = !{!63}
!67 = !DILocation(line: 0, scope: !64, inlinedAt: !68)
!68 = distinct !DILocation(line: 16, column: 22, scope: !53)
!69 = !DILocation(line: 1, column: 33, scope: !64, inlinedAt: !68, atomGroup: 2, atomRank: 1)
!70 = !DILocation(line: 16, column: 20, scope: !53, atomGroup: 1, atomRank: 2)
!71 = !DILocation(line: 16, column: 5, scope: !53, atomGroup: 1, atomRank: 1)
