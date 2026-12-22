#di_basic_type = #llvm.di_basic_type<tag = DW_TAG_base_type, name = "int", sizeInBits = 32, encoding = DW_ATE_signed>
#di_basic_type1 = #llvm.di_basic_type<tag = DW_TAG_base_type, name = "char", sizeInBits = 8, encoding = DW_ATE_signed_char>
#di_file = #llvm.di_file<"sum.cpp" in "/work">
#di_subprogram = #llvm.di_subprogram<recId = distinct[0]<>, isRecSelf = true>
#di_subprogram1 = #llvm.di_subprogram<recId = distinct[1]<>, isRecSelf = true>
#loc = loc("sum.cpp":0:0)
#loc1 = loc("sum.cpp":8:0)
#loc2 = loc(unknown)
#loc10 = loc("sum.cpp":12:0)
#loc12 = loc("sum.cpp":14:5)
#loc24 = loc("sum.cpp":16:5)
#loop_unroll = #llvm.loop_unroll<disable = true>
#tbaa_root = #llvm.tbaa_root<id = "Simple C++ TBAA">
#di_compile_unit = #llvm.di_compile_unit<id = distinct[2]<>, sourceLanguage = DW_LANG_C_plus_plus_14, file = #di_file, producer = "Ubuntu clang version 22.1.8 (1ubuntu1)", isOptimized = true, emissionKind = Full, nameTableKind = None>
#di_derived_type = #llvm.di_derived_type<tag = DW_TAG_const_type, baseType = #di_basic_type1>
#di_derived_type1 = #llvm.di_derived_type<tag = DW_TAG_member, name = "x", baseType = #di_basic_type, sizeInBits = 32>
#di_derived_type2 = #llvm.di_derived_type<tag = DW_TAG_member, name = "y", baseType = #di_basic_type, sizeInBits = 32, offsetInBits = 32>
#di_lexical_block = #llvm.di_lexical_block<scope = #di_subprogram1, file = #di_file, line = 14, column = 5>
#di_local_variable = #llvm.di_local_variable<scope = #di_subprogram1, name = "n", file = #di_file, line = 12, arg = 2, type = #di_basic_type>
#di_local_variable1 = #llvm.di_local_variable<scope = #di_subprogram1, name = "s", file = #di_file, line = 13, type = #di_basic_type>
#di_composite_type = #llvm.di_composite_type<tag = DW_TAG_array_type, baseType = #di_derived_type, sizeInBits = 88, elements = #llvm.di_subrange<count = 11 : i64>>
#di_composite_type1 = #llvm.di_composite_type<tag = DW_TAG_structure_type, name = "Point", file = #di_file, line = 4, flags = TypePassByValue, sizeInBits = 64, elements = #di_derived_type1, #di_derived_type2>
#di_global_variable = #llvm.di_global_variable<scope = #di_compile_unit, name = "calls", linkageName = "calls", file = #di_file, line = 7, type = #di_basic_type, isLocalToUnit = true, isDefined = true>
#di_local_variable3 = #llvm.di_local_variable<scope = #di_lexical_block, name = "i", file = #di_file, line = 14, type = #di_basic_type>
#tbaa_type_desc = #llvm.tbaa_type_desc<id = "omnipotent char", members = {<#tbaa_root, 0>}>
#di_derived_type4 = #llvm.di_derived_type<tag = DW_TAG_const_type, baseType = #di_composite_type1>
#di_global_variable1 = #llvm.di_global_variable<file = #di_file, line = 17, type = #di_composite_type, isLocalToUnit = true, isDefined = true>
#di_global_variable_expression = #llvm.di_global_variable_expression<var = #di_global_variable, expr = <>>
#di_derived_type5 = #llvm.di_derived_type<tag = DW_TAG_reference_type, baseType = #di_derived_type4, sizeInBits = 64>
#di_derived_type6 = #llvm.di_derived_type<tag = DW_TAG_pointer_type, baseType = #di_derived_type4, sizeInBits = 64>
#di_global_variable_expression1 = #llvm.di_global_variable_expression<var = #di_global_variable1, expr = <>>
#tbaa_type_desc1 = #llvm.tbaa_type_desc<id = "int", members = {<#tbaa_type_desc, 0>}>
#di_local_variable4 = #llvm.di_local_variable<scope = #di_subprogram, name = "p", file = #di_file, line = 8, arg = 1, type = #di_derived_type5>
#di_local_variable5 = #llvm.di_local_variable<scope = #di_subprogram1, name = "p", file = #di_file, line = 12, arg = 1, type = #di_derived_type6>
#di_subroutine_type2 = #llvm.di_subroutine_type<types = #di_basic_type, #di_derived_type5>
#di_subroutine_type3 = #llvm.di_subroutine_type<types = #di_basic_type, #di_derived_type6, #di_basic_type>
#tbaa_tag = #llvm.tbaa_tag<base_type = #tbaa_type_desc1, access_type = #tbaa_type_desc1, offset = 0>
#di_subprogram5 = #llvm.di_subprogram<recId = distinct[0]<>, id = distinct[3]<>, compileUnit = #di_compile_unit, scope = #di_file, name = "norm", linkageName = "_Z4normRK5Point", file = #di_file, line = 8, scopeLine = 8, subprogramFlags = "Definition|Optimized", type = #di_subroutine_type2, retainedNodes = #di_local_variable4>
#di_subprogram6 = #llvm.di_subprogram<recId = distinct[1]<>, id = distinct[4]<>, compileUnit = #di_compile_unit, scope = #di_file, name = "total", linkageName = "_Z5totalPK5Pointi", file = #di_file, line = 12, scopeLine = 12, subprogramFlags = "Definition|Optimized", type = #di_subroutine_type3, retainedNodes = #di_local_variable5, #di_local_variable, #di_local_variable1, #di_local_variable3>
#tbaa_type_desc2 = #llvm.tbaa_type_desc<id = "_ZTS5Point", members = {<#tbaa_type_desc1, 0>, <#tbaa_type_desc1, 4>}>
#di_lexical_block1 = #llvm.di_lexical_block<scope = #di_subprogram6, file = #di_file, line = 14, column = 5>
#di_local_variable6 = #llvm.di_local_variable<scope = #di_subprogram5, name = "p", file = #di_file, line = 8, arg = 1, type = #di_derived_type5>
#di_local_variable7 = #llvm.di_local_variable<scope = #di_subprogram6, name = "n", file = #di_file, line = 12, arg = 2, type = #di_basic_type>
#di_local_variable8 = #llvm.di_local_variable<scope = #di_subprogram6, name = "p", file = #di_file, line = 12, arg = 1, type = #di_derived_type6>
#di_local_variable9 = #llvm.di_local_variable<scope = #di_subprogram6, name = "s", file = #di_file, line = 13, type = #di_basic_type>
#loc28 = loc(fused<#di_subprogram5>[#loc1])
#loc37 = loc(fused<#di_subprogram6>[#loc10])
#loc38 = loc(fused<#di_subprogram6>[#loc])
#tbaa_tag1 = #llvm.tbaa_tag<base_type = #tbaa_type_desc2, access_type = #tbaa_type_desc1, offset = 0>
#tbaa_tag2 = #llvm.tbaa_tag<base_type = #tbaa_type_desc2, access_type = #tbaa_type_desc1, offset = 4>
#di_local_variable10 = #llvm.di_local_variable<scope = #di_lexical_block1, name = "i", file = #di_file, line = 14, type = #di_basic_type>
#loc42 = loc(fused<#di_lexical_block1>[#loc12])
#loc43 = loc(fused<#di_lexical_block1>[#loc24])
#loop_annotation = #llvm.loop_annotation<unroll = #loop_unroll, mustProgress = true, startLoc = #loc42, endLoc = #loc43>
module attributes {dlti.dl_spec = #dlti.dl_spec<!llvm.ptr<270> = dense<32> : vector<4xi64>, !llvm.ptr<271> = dense<32> : vector<4xi64>, !llvm.ptr<272> = dense<64> : vector<4xi64>, i64 = dense<64> : vector<2xi64>, i128 = dense<128> : vector<2xi64>, f80 = dense<128> : vector<2xi64>, !llvm.ptr = dense<64> : vector<4xi64>, i1 = dense<8> : vector<2xi64>, i8 = dense<8> : vector<2xi64>, i16 = dense<16> : vector<2xi64>, i32 = dense<32> : vector<2xi64>, f16 = dense<16> : vector<2xi64>, f64 = dense<64> : vector<2xi64>, f128 = dense<128> : vector<2xi64>, "dlti.endianness" = "little", "dlti.mangling_mode" = "e", "dlti.legal_int_widths" = array<i32: 8, 16, 32, 64>, "dlti.stack_alignment" = 128 : i64>, llvm.ident = "Ubuntu clang version 22.1.8 (1ubuntu1)", llvm.module_asm = [], llvm.target_triple = "x86_64-pc-linux-gnu"} {
  llvm.mlir.global internal unnamed_addr @_ZL5calls(0 : i32) {addr_space = 0 : i32, alignment = 4 : i64, dbg_exprs = [#di_global_variable_expression], dso_local} : i32 loc(#loc)
  llvm.mlir.global private unnamed_addr constant @".str"("sum; %d {\0A\00") {addr_space = 0 : i32, alignment = 1 : i64, dbg_exprs = [#di_global_variable_expression1], dso_local} loc(#loc)
  llvm.module_flags [#llvm.mlir.module_flag<max, "Dwarf Version", 5 : i32>, #llvm.mlir.module_flag<warning, "Debug Info Version", 3 : i32>, #llvm.mlir.module_flag<error, "wchar_size", 4 : i32>, #llvm.mlir.module_flag<min, "PIC Level", 2 : i32>, #llvm.mlir.module_flag<max, "PIE Level", 2 : i32>, #llvm.mlir.module_flag<max, "uwtable", 2 : i32>, #llvm.mlir.module_flag<max, "debug-info-assignment-tracking", 1 : i32>] loc(#loc)
  llvm.func local_unnamed_addr @_Z4normRK5Point(%arg0: !llvm.ptr {llvm.align = 4 : i64, llvm.dereferenceable = 8 : i64, llvm.nocapture, llvm.nonnull, llvm.noundef, llvm.readonly} loc(fused<#di_subprogram5>[#loc1])) -> (i32 {llvm.noundef}) attributes {dso_local, memory_effects = #llvm.memory_effects<other = readwrite, argMem = read, inaccessibleMem = none, errnoMem = readwrite, targetMem0 = none, targetMem1 = none>, no_inline, no_unwind, passthrough = ["mustprogress", "nofree", "norecurse", "nosync", ["min-legal-vector-width", "0"], ["no-trapping-math", "true"], ["stack-protector-buffer-size", "8"], ["target-cpu", "x86-64"]], target_cpu = "x86-64", target_features = #llvm.target_features<["+cmov", "+cx8", "+fxsr", "+mmx", "+sse", "+sse2", "+x87"]>, tune_cpu = "generic", uwtable_kind = #llvm.uwtableKind<async>, will_return} {
    llvm.intr.dbg.value #di_local_variable6 = %arg0 : !llvm.ptr loc(#loc29)
    %0 = llvm.mlir.addressof @_ZL5calls : !llvm.ptr loc(#loc2)
    %1 = llvm.mlir.constant(1 : i32) : i32 loc(#loc2)
    %2 = llvm.mlir.constant(4 : i64) : i64 loc(#loc2)
    %3 = llvm.load %0 {alignment = 4 : i64, tbaa = [#tbaa_tag]} : !llvm.ptr -> i32 loc(#loc30)
    %4 = llvm.add %3, %1 overflow<nsw> : i32 loc(#loc30)
    llvm.store %4, %0 {alignment = 4 : i64, tbaa = [#tbaa_tag]} : i32, !llvm.ptr loc(#loc30)
    %5 = llvm.load %arg0 {alignment = 4 : i64, tbaa = [#tbaa_tag1]} : !llvm.ptr -> i32 loc(#loc31)
    %6 = llvm.mul %5, %5 overflow<nsw> : i32 loc(#loc32)
    %7 = llvm.getelementptr inbounds|nuw %arg0[%2] : (!llvm.ptr, i64) -> !llvm.ptr, i8 loc(#loc33)
    %8 = llvm.load %7 {alignment = 4 : i64, tbaa = [#tbaa_tag2]} : !llvm.ptr -> i32 loc(#loc33)
    %9 = llvm.mul %8, %8 overflow<nsw> : i32 loc(#loc34)
    %10 = llvm.add %9, %6 overflow<nsw, nuw> : i32 loc(#loc35)
    llvm.return %10 : i32 loc(#loc36)
  } loc(#loc28)
  llvm.func local_unnamed_addr @_Z5totalPK5Pointi(%arg0: !llvm.ptr {llvm.nocapture, llvm.noundef, llvm.readonly} loc(fused<#di_subprogram6>[#loc10]), %arg1: i32 {llvm.noundef} loc(fused<#di_subprogram6>[#loc10])) -> (i32 {llvm.noundef}) attributes {dso_local, no_unwind, passthrough = ["mustprogress", "nofree", ["min-legal-vector-width", "0"], ["no-trapping-math", "true"], ["stack-protector-buffer-size", "8"], ["target-cpu", "x86-64"]], target_cpu = "x86-64", target_features = #llvm.target_features<["+cmov", "+cx8", "+fxsr", "+mmx", "+sse", "+sse2", "+x87"]>, tune_cpu = "generic", uwtable_kind = #llvm.uwtableKind<async>} {
    llvm.intr.dbg.value #di_local_variable7 = %arg1 : i32 loc(#loc38)
    llvm.intr.dbg.value #di_local_variable8 = %arg0 : !llvm.ptr loc(#loc38)
    %0 = llvm.mlir.constant(0 : i32) : i32 loc(#loc2)
    llvm.intr.dbg.value #di_local_variable10 = %0 : i32 loc(#loc41)
    llvm.intr.dbg.value #di_local_variable9 = %0 : i32 loc(#loc38)
    %1 = llvm.mlir.constant(0 : i64) : i64 loc(#loc2)
    %2 = llvm.mlir.constant(255 : i32) : i32 loc(#loc2)
    %3 = llvm.mlir.constant(1 : i64) : i64 loc(#loc2)
    %4 = llvm.mlir.addressof @".str" : !llvm.ptr loc(#loc2)
    %5 = llvm.icmp "sgt" %arg1, %0 : i32 loc(#loc44)
    llvm.cond_br %5, ^bb1, ^bb2(%0 : i32) loc(#loc42)
  ^bb1:  // pred: ^bb0
    %6 = llvm.zext nneg %arg1 : i32 to i64 loc(#loc44)
    llvm.br ^bb3(%1, %0 : i64, i32) loc(#loc42)
  ^bb2(%7: i32 loc(fused<#di_subprogram6>[#loc])):  // 2 preds: ^bb0, ^bb5
    %8 = llvm.call tail @printf(%4, %7) vararg(!llvm.func<i32 (ptr, ...)>) : (!llvm.ptr {llvm.dereferenceable = 1 : i64, llvm.nonnull, llvm.noundef}, i32 {llvm.noundef}) -> i32 loc(#loc39)
    llvm.return %7 : i32 loc(#loc40)
  ^bb3(%9: i64 loc(unknown), %10: i32 loc(unknown)):  // 2 preds: ^bb1, ^bb5
    llvm.intr.dbg.value #di_local_variable9 = %10 : i32 loc(#loc38)
    llvm.intr.dbg.value #di_local_variable10 = %9 : i64 loc(#loc41)
    %11 = llvm.getelementptr inbounds|nuw %arg0[%9] : (!llvm.ptr, i64) -> !llvm.ptr, !llvm.struct<"struct.Point", (i32, i32)> loc(#loc46)
    %12 = llvm.load %11 {alignment = 4 : i64, tbaa = [#tbaa_tag1]} : !llvm.ptr -> i32 loc(#loc47)
    %13 = llvm.icmp "sgt" %12, %0 : i32 loc(#loc48)
    llvm.cond_br %13, ^bb4, ^bb5(%10 : i32) loc(#loc48)
  ^bb4:  // pred: ^bb3
    %14 = llvm.call tail @_Z4normRK5Point(%11) {memory_effects = #llvm.memory_effects<other = readwrite, argMem = read, inaccessibleMem = none, errnoMem = readwrite, targetMem0 = none, targetMem1 = none>} : (!llvm.ptr {llvm.align = 4 : i64, llvm.dereferenceable = 8 : i64, llvm.nonnull, llvm.noundef}) -> (i32 {llvm.noundef}) loc(#loc49)
    %15 = llvm.intr.smin(%14, %2) : (i32, i32) -> i32 loc(#loc53)
    %16 = llvm.add %15, %10 overflow<nsw> : i32 loc(#loc51)
    llvm.intr.dbg.value #di_local_variable9 = %16 : i32 loc(#loc38)
    llvm.br ^bb5(%16 : i32) loc(#loc52)
  ^bb5(%17: i32 loc(fused<#di_subprogram6>[#loc])):  // 2 preds: ^bb3, ^bb4
    llvm.intr.dbg.value #di_local_variable9 = %17 : i32 loc(#loc38)
    %18 = llvm.add %9, %3 overflow<nsw, nuw> : i64 loc(#loc45)
    llvm.intr.dbg.value #di_local_variable10 = %18 : i64 loc(#loc41)
    %19 = llvm.icmp "eq" %18, %6 : i64 loc(#loc44)
    llvm.cond_br %19, ^bb2(%17 : i32), ^bb3(%18, %17 : i64, i32) {loop_annotation = #loop_annotation} loc(#loc42)
  } loc(#loc37)
  llvm.func local_unnamed_addr @printf(!llvm.ptr {llvm.nocapture, llvm.noundef, llvm.readonly}, ...) -> (i32 {llvm.noundef}) attributes {no_unwind, passthrough = ["nofree", ["no-trapping-math", "true"], ["stack-protector-buffer-size", "8"], ["target-cpu", "x86-64"]], target_cpu = "x86-64", target_features = #llvm.target_features<["+cmov", "+cx8", "+fxsr", "+mmx", "+sse", "+sse2", "+x87"]>, tune_cpu = "generic"} loc(#loc27)
} loc(#loc)
#di_file1 = #llvm.di_file<"./clip.hpp" in "/work">
#di_null_type = #llvm.di_null_type
#di_subprogram2 = #llvm.di_subprogram<recId = distinct[5]<>, isRecSelf = true>
#loc3 = loc("sum.cpp":9:5)
#loc4 = loc("sum.cpp":10:14)
#loc5 = loc("sum.cpp":10:16)
#loc6 = loc("sum.cpp":10:26)
#loc7 = loc("sum.cpp":10:28)
#loc8 = loc("sum.cpp":10:22)
#loc9 = loc("sum.cpp":10:5)
#loc11 = loc("sum.cpp":14:23)
#loc13 = loc("sum.cpp":17:5)
#loc14 = loc("sum.cpp":18:5)
#loc15 = loc("sum.cpp":15:13)
#loc16 = loc("sum.cpp":15:18)
#loc17 = loc("sum.cpp":15:20)
#loc18 = loc("sum.cpp":15:35)
#loc19 = loc("./clip.hpp":1:33)
#loc20 = loc("sum.cpp":15:30)
#loc21 = loc("sum.cpp":15:27)
#loc22 = loc("sum.cpp":15:25)
#loc23 = loc("sum.cpp":14:28)
#loc25 = loc("sum.cpp":3:0)
#di_local_variable2 = #llvm.di_local_variable<scope = #di_subprogram2, name = "v", file = #di_file1, line = 1, arg = 1, type = #di_basic_type>
#di_subroutine_type = #llvm.di_subroutine_type<types = #di_basic_type, #di_basic_type>
#di_derived_type3 = #llvm.di_derived_type<tag = DW_TAG_pointer_type, baseType = #di_derived_type, sizeInBits = 64>
#di_subprogram3 = #llvm.di_subprogram<recId = distinct[5]<>, id = distinct[6]<>, compileUnit = #di_compile_unit, scope = #di_file1, name = "clip", linkageName = "_Z4clipi", file = #di_file1, line = 1, scopeLine = 1, subprogramFlags = "Definition|Optimized", type = #di_subroutine_type, retainedNodes = #di_local_variable2>
#di_subroutine_type1 = #llvm.di_subroutine_type<types = #di_basic_type, #di_derived_type3, #di_null_type>
#loc26 = loc(fused<#di_subprogram3>[#loc19])
#di_subprogram4 = #llvm.di_subprogram<scope = #di_file, name = "printf", file = #di_file, line = 3, subprogramFlags = Optimized, type = #di_subroutine_type1>
#loc27 = loc(fused<#di_subprogram4>[#loc25])
#loc29 = loc(fused<#di_subprogram5>[#loc])
#loc30 = loc(fused<#di_subprogram5>[#loc3])
#loc31 = loc(fused<#di_subprogram5>[#loc4])
#loc32 = loc(fused<#di_subprogram5>[#loc5])
#loc33 = loc(fused<#di_subprogram5>[#loc6])
#loc34 = loc(fused<#di_subprogram5>[#loc7])
#loc35 = loc(fused<#di_subprogram5>[#loc8])
#loc36 = loc(fused<#di_subprogram5>[#loc9])
#loc39 = loc(fused<#di_subprogram6>[#loc13])
#loc40 = loc(fused<#di_subprogram6>[#loc14])
#di_lexical_block2 = #llvm.di_lexical_block<scope = #di_lexical_block1, file = #di_file, line = 14, column = 5>
#loc41 = loc(fused<#di_lexical_block1>[#loc])
#di_lexical_block3 = #llvm.di_lexical_block<scope = #di_lexical_block2, file = #di_file, line = 14, column = 33>
#loc44 = loc(fused<#di_lexical_block2>[#loc11])
#loc45 = loc(fused<#di_lexical_block2>[#loc23])
#di_lexical_block4 = #llvm.di_lexical_block<scope = #di_lexical_block3, file = #di_file, line = 15, column = 13>
#loc46 = loc(fused<#di_lexical_block4>[#loc15])
#loc47 = loc(fused<#di_lexical_block4>[#loc16])
#loc48 = loc(fused<#di_lexical_block4>[#loc17])
#loc49 = loc(fused<#di_lexical_block4>[#loc18])
#loc50 = loc(fused<#di_lexical_block4>[#loc20])
#loc51 = loc(fused<#di_lexical_block4>[#loc21])
#loc52 = loc(fused<#di_lexical_block4>[#loc22])
#loc53 = loc(callsite(#loc26 at #loc50))
