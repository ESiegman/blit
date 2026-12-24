; ModuleID = '/w/0.bc'
source_filename = "main0"
target datalayout = "e-p:64:64:64-i1:8:8-i8:8:8-i16:16:16-i32:32:32-i64:64:64-f32:32:32-f64:64:64-v16:16:16-v24:32:32-v32:32:32-v48:64:64-v64:64:64-v96:128:128-v128:128:128-v192:256:256-v256:256:256-v512:512:512-v1024:1024:1024-n8:16:32"
target triple = "air64_v25-apple-macosx13.0.0"

%struct.Image = type { <4 x float>, <4 x float>, <4 x float>, <4 x float> }

; Function Attrs: convergent nounwind memory(read)
define <{ <4 x float> }> @main0(ptr addrspace(2) readonly captures(none) dereferenceable(64) "air-buffer-no-alias" %0, ptr addrspace(1) %1, ptr addrspace(2) readonly captures(none) %2, <4 x float> %3) local_unnamed_addr #0 {
  %5 = getelementptr inbounds %struct.Image, ptr addrspace(2) %0, i64 0, i32 0
  %6 = load <4 x float>, ptr addrspace(2) %5, align 16, !alias.scope !23, !noalias !26
  %7 = shufflevector <4 x float> %6, <4 x float> undef, <2 x i32> <i32 2, i32 3>
  %8 = shufflevector <4 x float> %6, <4 x float> undef, <2 x i32> <i32 0, i32 1>
  %9 = fsub fast <2 x float> %7, %8
  %10 = fsub fast <4 x float> %3, %6
  %11 = shufflevector <4 x float> %10, <4 x float> undef, <2 x i32> <i32 0, i32 1>
  %12 = fdiv fast <2 x float> %11, %9
  %13 = getelementptr inbounds %struct.Image, ptr addrspace(2) %0, i64 0, i32 1
  %14 = load <4 x float>, ptr addrspace(2) %13, align 16, !alias.scope !23, !noalias !26
  %15 = extractelement <4 x float> %14, i64 2
  %16 = fcmp fast ogt float %15, 0.000000e+00
  br i1 %16, label %17, label %28

17:                                               ; preds = %4
  %18 = tail call i32 @air.get_width_texture_2d(ptr addrspace(1) readonly captures(none) %1, i32 0) #3, !alias.scope !29, !noalias !30
  %19 = insertelement <2 x i32> undef, i32 %18, i64 0
  %20 = tail call i32 @air.get_height_texture_2d(ptr addrspace(1) readonly captures(none) %1, i32 0) #3, !alias.scope !29, !noalias !30
  %21 = insertelement <2 x i32> %19, i32 %20, i64 1
  %22 = tail call fast <2 x float> @air.convert.f.v2f32.s.v2i32(<2 x i32> %21) #1
  %23 = fmul fast <2 x float> %22, %12
  %24 = tail call <2 x i32> @air.convert.s.v2i32.f.v2f32(<2 x float> %23) #1
  %25 = add <2 x i32> %21, splat (i32 -1)
  %26 = tail call <2 x i32> @air.clamp.s.v2i32(<2 x i32> %24, <2 x i32> zeroinitializer, <2 x i32> %25) #1
  %27 = tail call { <4 x float>, i8 } @air.read_texture_2d.v4f32(ptr addrspace(1) readonly captures(none) %1, <2 x i32> %26, i32 0, i32 0) #3, !alias.scope !29, !noalias !30
  br label %30

28:                                               ; preds = %4
  %29 = tail call { <4 x float>, i8 } @air.sample_texture_2d.v4f32(ptr addrspace(1) readonly captures(none) %1, ptr addrspace(2) readonly captures(none) %2, <2 x float> %12, i1 true, <2 x i32> zeroinitializer, i1 false, float 0.000000e+00, float 0.000000e+00, i32 0) #2, !alias.scope !26, !noalias !23
  br label %30

30:                                               ; preds = %28, %17
  %31 = phi { <4 x float>, i8 } [ %27, %17 ], [ %29, %28 ]
  %32 = extractvalue { <4 x float>, i8 } %31, 0
  %33 = extractelement <4 x float> %14, i64 3
  %34 = fcmp fast ogt float %33, 0.000000e+00
  br i1 %34, label %35, label %56

35:                                               ; preds = %30
  %36 = shufflevector <4 x float> %14, <4 x float> undef, <2 x i32> <i32 3, i32 3>
  %37 = fdiv fast <2 x float> %11, %36
  %38 = tail call fast <2 x float> @air.fast_floor.v2f32(<2 x float> %37) #1
  %39 = tail call <2 x i32> @air.convert.s.v2i32.f.v2f32(<2 x float> %38) #1
  %40 = extractelement <2 x i32> %39, i64 0
  %41 = extractelement <2 x i32> %39, i64 1
  %42 = add nsw i32 %40, %41
  %43 = and i32 %42, 1
  %44 = icmp eq i32 %43, 0
  %45 = getelementptr inbounds %struct.Image, ptr addrspace(2) %0, i64 0, i32 2
  %46 = getelementptr inbounds %struct.Image, ptr addrspace(2) %0, i64 0, i32 3
  %47 = load <4 x float>, ptr addrspace(2) %45, align 16
  %48 = load <4 x float>, ptr addrspace(2) %46, align 16
  %49 = select i1 %44, <4 x float> %47, <4 x float> %48
  %50 = extractelement <4 x float> %32, i64 3
  %51 = fsub fast float 1.000000e+00, %50
  %52 = insertelement <4 x float> undef, float %51, i64 0
  %53 = shufflevector <4 x float> %52, <4 x float> undef, <4 x i32> zeroinitializer
  %54 = fmul fast <4 x float> %49, %53
  %55 = fadd fast <4 x float> %54, %32
  br label %56

56:                                               ; preds = %35, %30
  %57 = phi <4 x float> [ %55, %35 ], [ %32, %30 ]
  %58 = extractelement <4 x float> %14, i64 1
  %59 = extractelement <4 x float> %14, i64 0
  %60 = fcmp fast ogt float %59, 0.000000e+00
  br i1 %60, label %61, label %80

61:                                               ; preds = %56
  %62 = fmul fast <2 x float> %9, splat (float 5.000000e-01)
  %63 = fsub fast <2 x float> %11, %62
  %64 = tail call fast <2 x float> @air.fast_fabs.v2f32(<2 x float> %63) #1
  %65 = fsub fast <2 x float> %64, %62
  %66 = shufflevector <4 x float> %14, <4 x float> undef, <2 x i32> zeroinitializer
  %67 = fadd fast <2 x float> %65, %66
  %68 = tail call fast <2 x float> @air.fast_fmax.v2f32(<2 x float> %67, <2 x float> zeroinitializer) #1
  %69 = tail call fast float @air.dot.v2f32(<2 x float> %68, <2 x float> %68) #1
  %70 = tail call fast float @air.fast_sqrt.f32(float %69) #1
  %71 = extractelement <2 x float> %67, i64 0
  %72 = extractelement <2 x float> %67, i64 1
  %73 = tail call fast float @air.fast_fmax.f32(float %71, float %72) #1
  %74 = tail call fast float @air.fast_fmin.f32(float %73, float 0.000000e+00) #1
  %75 = fadd fast float %59, 5.000000e-01
  %76 = fadd fast float %70, %74
  %77 = fsub fast float %75, %76
  %78 = tail call fast float @air.fast_clamp.f32(float %77, float 0.000000e+00, float 1.000000e+00) #1
  %79 = fmul fast float %78, %58
  br label %80

80:                                               ; preds = %61, %56
  %81 = phi float [ %79, %61 ], [ %58, %56 ]
  %82 = extractelement <2 x float> %12, i64 0
  %83 = fcmp fast olt float %82, 0.000000e+00
  %84 = extractelement <2 x float> %12, i64 1
  %85 = fcmp fast olt float %84, 0.000000e+00
  %86 = select i1 %83, i1 true, i1 %85
  %87 = fcmp fast ogt float %82, 1.000000e+00
  %88 = select i1 %86, i1 true, i1 %87
  %89 = fcmp fast ogt float %84, 1.000000e+00
  %90 = select i1 %88, i1 true, i1 %89
  %91 = select i1 %90, float 0.000000e+00, float %81
  %92 = insertelement <4 x float> undef, float %91, i64 0
  %93 = shufflevector <4 x float> %92, <4 x float> undef, <4 x i32> zeroinitializer
  %94 = fmul fast <4 x float> %93, %57
  %95 = insertvalue <{ <4 x float> }> undef, <4 x float> %94, 0
  ret <{ <4 x float> }> %95
}

; Function Attrs: nounwind memory(none)
declare float @air.fast_clamp.f32(float, float, float) local_unnamed_addr #1

; Function Attrs: nounwind memory(none)
declare float @air.fast_fmin.f32(float, float) local_unnamed_addr #1

; Function Attrs: nounwind memory(none)
declare float @air.fast_fmax.f32(float, float) local_unnamed_addr #1

; Function Attrs: nounwind memory(none)
declare float @air.fast_sqrt.f32(float) local_unnamed_addr #1

; Function Attrs: nounwind memory(none)
declare float @air.dot.v2f32(<2 x float>, <2 x float>) local_unnamed_addr #1

; Function Attrs: nounwind memory(none)
declare <2 x float> @air.fast_fmax.v2f32(<2 x float>, <2 x float>) local_unnamed_addr #1

; Function Attrs: nounwind memory(none)
declare <2 x float> @air.fast_fabs.v2f32(<2 x float>) local_unnamed_addr #1

; Function Attrs: nounwind memory(none)
declare <2 x i32> @air.convert.s.v2i32.f.v2f32(<2 x float>) local_unnamed_addr #1

; Function Attrs: nounwind memory(none)
declare <2 x float> @air.fast_floor.v2f32(<2 x float>) local_unnamed_addr #1

; Function Attrs: convergent nounwind memory(argmem: read)
declare { <4 x float>, i8 } @air.sample_texture_2d.v4f32(ptr addrspace(1) readonly captures(none), ptr addrspace(2) readonly captures(none), <2 x float>, i1, <2 x i32>, i1, float, float, i32) local_unnamed_addr #2

; Function Attrs: nounwind memory(argmem: read)
declare { <4 x float>, i8 } @air.read_texture_2d.v4f32(ptr addrspace(1) readonly captures(none), <2 x i32>, i32, i32) local_unnamed_addr #3

; Function Attrs: nounwind memory(none)
declare <2 x i32> @air.clamp.s.v2i32(<2 x i32>, <2 x i32>, <2 x i32>) local_unnamed_addr #1

; Function Attrs: nounwind memory(none)
declare <2 x float> @air.convert.f.v2f32.s.v2i32(<2 x i32>) local_unnamed_addr #1

; Function Attrs: nounwind memory(argmem: read)
declare i32 @air.get_height_texture_2d(ptr addrspace(1) readonly captures(none), i32) local_unnamed_addr #3

; Function Attrs: nounwind memory(argmem: read)
declare i32 @air.get_width_texture_2d(ptr addrspace(1) readonly captures(none), i32) local_unnamed_addr #3

attributes #0 = { convergent nounwind memory(read) "approx-func-fp-math"="true" "frame-pointer"="all" "min-legal-vector-width"="128" "no-builtins" "no-infs-fp-math"="true" "no-nans-fp-math"="true" "no-signed-zeros-fp-math"="true" "no-trapping-math"="true" "stack-protector-buffer-size"="8" "unsafe-fp-math"="true" }
attributes #1 = { nounwind memory(none) }
attributes #2 = { convergent nounwind memory(argmem: read) }
attributes #3 = { nounwind memory(argmem: read) }

!llvm.module.flags = !{!0, !1, !2, !3, !4, !5, !6, !7}
!llvm.ident = !{!8}
!air.version = !{!9}
!air.language_version = !{!10}
!air.compile_options = !{!11, !12, !13}
!air.fragment = !{!14}

!0 = !{i32 2, !"SDK Version", [2 x i32] [i32 27, i32 3]}
!1 = !{i32 1, !"wchar_size", i32 4}
!2 = !{i32 7, !"air.max_device_buffers", i32 31}
!3 = !{i32 7, !"air.max_constant_buffers", i32 31}
!4 = !{i32 7, !"air.max_threadgroup_buffers", i32 31}
!5 = !{i32 7, !"air.max_textures", i32 128}
!6 = !{i32 7, !"air.max_read_write_textures", i32 8}
!7 = !{i32 7, !"air.max_samplers", i32 16}
!8 = !{!"Apple metal version 32023.928 (metalfe-32023.928.1)"}
!9 = !{i32 2, i32 5, i32 0}
!10 = !{!"Metal", i32 3, i32 0, i32 0}
!11 = !{!"air.compile.denorms_disable"}
!12 = !{!"air.compile.fast_math_enable"}
!13 = !{!"air.compile.framebuffer_fetch_enable"}
!14 = !{ptr @main0, !15, !17}
!15 = !{!16}
!16 = !{!"air.render_target", i32 0, i32 0, !"air.arg_type_name", !"float4", !"air.arg_name", !"out_color"}
!17 = !{!18, !20, !21, !22}
!18 = !{i32 0, !"air.buffer", !"air.buffer_size", i32 64, !"air.location_index", i32 0, i32 1, !"air.read", !"air.address_space", i32 2, !"air.struct_type_info", !19, !"air.arg_type_size", i32 64, !"air.arg_type_align_size", i32 16, !"air.arg_type_name", !"Image", !"air.arg_name", !"_47"}
!19 = !{i32 0, i32 16, i32 0, !"float4", !"rect", i32 16, i32 16, i32 0, !"float4", !"fx", i32 32, i32 16, i32 0, !"float4", !"check_a", i32 48, i32 16, i32 0, !"float4", !"check_b"}
!20 = !{i32 1, !"air.texture", !"air.location_index", i32 0, i32 1, !"air.sample", !"air.arg_type_name", !"texture2d<float, sample>", !"air.arg_name", !"picture"}
!21 = !{i32 2, !"air.sampler", !"air.location_index", i32 0, i32 1, !"air.arg_type_name", !"sampler", !"air.arg_name", !"pictureSmplr"}
!22 = !{i32 3, !"air.position", !"air.center", !"air.no_perspective", !"air.arg_type_name", !"float4", !"air.arg_name", !"gl_FragCoord"}
!23 = !{!24}
!24 = distinct !{!24, !25, !"air-alias-scope-arg(0)"}
!25 = distinct !{!25, !"air-alias-scopes(main0)"}
!26 = !{!27, !28}
!27 = distinct !{!27, !25, !"air-alias-scope-textures"}
!28 = distinct !{!28, !25, !"air-alias-scope-samplers"}
!29 = !{!27}
!30 = !{!24, !28}
