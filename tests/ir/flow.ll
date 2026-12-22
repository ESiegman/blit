; ModuleID = 'flow.cpp'
source_filename = "flow.cpp"
target datalayout = "e-m:o-p270:32:32-p271:32:32-p272:64:64-i64:64-i128:128-n32:64-S128-Fn32"
target triple = "arm64-apple-macosx27.2.0"

%struct.Lock = type { i8 }

@_ZTIi = external constant ptr

; Function Attrs: mustprogress ssp uwtable(sync)
define i32 @_Z4pickiPFiiE(i32 noundef %k, ptr noundef readonly captures(none) %f) local_unnamed_addr #0 {
entry:
  switch i32 %k, label %sw.default [
    i32 1, label %sw.bb
    i32 2, label %sw.bb1
    i32 3, label %sw.bb1
    i32 4, label %sw.bb2
    i32 7, label %sw.bb4
    i32 9, label %sw.bb6
  ]

sw.bb:                                            ; preds = %entry
  %call = tail call i32 @_Z4worki(i32 noundef 10)
  br label %return

sw.bb1:                                           ; preds = %entry, %entry
  tail call void @_Z5otherv()
  br label %return

sw.bb2:                                           ; preds = %entry
  %call3 = tail call i32 %f(i32 noundef 4)
  br label %return

sw.bb4:                                           ; preds = %entry
  %call5 = tail call i32 @_Z4worki(i32 noundef 3)
  %mul = shl nsw i32 %call5, 1
  br label %return

sw.bb6:                                           ; preds = %entry
  tail call void @_Z5otherv()
  br label %return

sw.default:                                       ; preds = %entry
  tail call void @abort() #9
  unreachable

return:                                           ; preds = %sw.bb1, %sw.bb6, %sw.bb4, %sw.bb2, %sw.bb
  %retval.0 = phi i32 [ %call, %sw.bb ], [ 0, %sw.bb1 ], [ %call3, %sw.bb2 ], [ %mul, %sw.bb4 ], [ 5, %sw.bb6 ]
  ret i32 %retval.0
}

declare i32 @_Z4worki(i32 noundef) local_unnamed_addr #1

declare void @_Z5otherv() local_unnamed_addr #1

; Function Attrs: cold nofree noreturn nounwind
declare void @abort() local_unnamed_addr #2

; Function Attrs: mustprogress ssp uwtable(sync)
define i32 @_Z5guardi(i32 noundef %n) local_unnamed_addr #0 personality ptr @__gxx_personality_v0 {
entry:
  %l = alloca %struct.Lock, align 1
  call void @llvm.lifetime.start.p0(i64 1, ptr nonnull %l) #10
  %call = invoke ptr @_ZN4LockC1Ev(ptr noundef nonnull %l)
          to label %invoke.cont unwind label %lpad

invoke.cont:                                      ; preds = %entry
  %cmp = icmp slt i32 %n, 0
  br i1 %cmp, label %if.then, label %if.end

if.then:                                          ; preds = %invoke.cont
  %exception = call ptr @__cxa_allocate_exception(i64 4) #10
  store i32 %n, ptr %exception, align 16, !tbaa !6
  invoke void @__cxa_throw(ptr nonnull %exception, ptr nonnull @_ZTIi, ptr null) #11
          to label %unreachable unwind label %lpad1

lpad:                                             ; preds = %entry
  %0 = landingpad { ptr, i32 }
          catch ptr @_ZTIi
          catch ptr null
  br label %ehcleanup

lpad1:                                            ; preds = %if.end, %if.then
  %1 = landingpad { ptr, i32 }
          catch ptr @_ZTIi
          catch ptr null
  %call5 = call ptr @_ZN4LockD1Ev(ptr noundef nonnull %l) #10
  br label %ehcleanup

if.end:                                           ; preds = %invoke.cont
  %call3 = invoke i32 @_Z4worki(i32 noundef %n)
          to label %invoke.cont2 unwind label %lpad1

invoke.cont2:                                     ; preds = %if.end
  %call4 = call ptr @_ZN4LockD1Ev(ptr noundef nonnull %l) #10
  call void @llvm.lifetime.end.p0(i64 1, ptr nonnull %l) #10
  br label %try.cont

ehcleanup:                                        ; preds = %lpad1, %lpad
  %.pn = phi { ptr, i32 } [ %1, %lpad1 ], [ %0, %lpad ]
  %ehselector.slot.0 = extractvalue { ptr, i32 } %.pn, 1
  %exn.slot.0 = extractvalue { ptr, i32 } %.pn, 0
  call void @llvm.lifetime.end.p0(i64 1, ptr nonnull %l) #10
  %2 = call i32 @llvm.eh.typeid.for.p0(ptr nonnull @_ZTIi) #10
  %matches = icmp eq i32 %ehselector.slot.0, %2
  %3 = call ptr @__cxa_begin_catch(ptr %exn.slot.0) #10
  br i1 %matches, label %catch10, label %catch

catch10:                                          ; preds = %ehcleanup
  %4 = load i32, ptr %3, align 4, !tbaa !6
  call void @__cxa_end_catch() #10
  br label %return

catch:                                            ; preds = %ehcleanup
  invoke void @_Z5otherv()
          to label %invoke.cont7 unwind label %lpad6

invoke.cont7:                                     ; preds = %catch
  call void @__cxa_end_catch()
  br label %try.cont

lpad6:                                            ; preds = %catch
  %5 = landingpad { ptr, i32 }
          cleanup
  invoke void @__cxa_end_catch()
          to label %eh.resume unwind label %terminate.lpad

try.cont:                                         ; preds = %invoke.cont7, %invoke.cont2
  %call12 = call i32 @_Z4worki(i32 noundef 1)
  br label %return

return:                                           ; preds = %try.cont, %catch10
  %retval.0 = phi i32 [ %4, %catch10 ], [ %call12, %try.cont ]
  ret i32 %retval.0

eh.resume:                                        ; preds = %lpad6
  resume { ptr, i32 } %5

terminate.lpad:                                   ; preds = %lpad6
  %6 = landingpad { ptr, i32 }
          catch ptr null
  %7 = extractvalue { ptr, i32 } %6, 0
  call void @__clang_call_terminate(ptr %7) #12
  unreachable

unreachable:                                      ; preds = %if.then
  unreachable
}

; Function Attrs: mustprogress nocallback nofree nosync nounwind willreturn memory(argmem: readwrite)
declare void @llvm.lifetime.start.p0(i64 immarg, ptr captures(none)) #3

declare ptr @_ZN4LockC1Ev(ptr noundef returned) unnamed_addr #1

declare i32 @__gxx_personality_v0(...)

declare ptr @__cxa_allocate_exception(i64) local_unnamed_addr

; Function Attrs: cold noreturn
declare void @__cxa_throw(ptr, ptr, ptr) local_unnamed_addr #4

; Function Attrs: nounwind
declare ptr @_ZN4LockD1Ev(ptr noundef returned) unnamed_addr #5

; Function Attrs: mustprogress nocallback nofree nosync nounwind willreturn memory(argmem: readwrite)
declare void @llvm.lifetime.end.p0(i64 immarg, ptr captures(none)) #3

; Function Attrs: nofree nosync nounwind memory(none)
declare i32 @llvm.eh.typeid.for.p0(ptr) #6

declare ptr @__cxa_begin_catch(ptr) local_unnamed_addr

declare void @__cxa_end_catch() local_unnamed_addr

; Function Attrs: noinline noreturn nounwind ssp uwtable(sync)
define linkonce_odr hidden void @__clang_call_terminate(ptr noundef %0) local_unnamed_addr #7 {
  %2 = tail call ptr @__cxa_begin_catch(ptr %0) #10
  tail call void @_ZSt9terminatev() #12
  unreachable
}

; Function Attrs: cold nofree noreturn
declare void @_ZSt9terminatev() local_unnamed_addr #8

; Function Attrs: mustprogress ssp uwtable(sync)
define range(i32 -2147483648, 5) i32 @_Z5earlyi(i32 noundef %n) local_unnamed_addr #0 {
entry:
  %cmp10 = icmp sgt i32 %n, 5
  br i1 %cmp10, label %if.then, label %while.cond.preheader

while.cond.preheader:                             ; preds = %if.then, %entry
  %n.addr.0.lcssa = phi i32 [ %n, %entry ], [ %sub, %if.then ]
  %tobool.not12 = icmp eq i32 %n.addr.0.lcssa, 0
  br i1 %tobool.not12, label %while.end, label %while.body

if.then:                                          ; preds = %entry, %if.then
  %n.addr.011 = phi i32 [ %sub, %if.then ], [ %n, %entry ]
  %call = tail call i32 @_Z4worki(i32 noundef %n.addr.011)
  %sub = sub nsw i32 %n.addr.011, %call
  %cmp = icmp sgt i32 %sub, 5
  br i1 %cmp, label %if.then, label %while.cond.preheader

while.cond:                                       ; preds = %while.body
  %tobool.not = icmp eq i32 %dec, 0
  br i1 %tobool.not, label %while.end, label %while.body, !llvm.loop !10

while.body:                                       ; preds = %while.cond.preheader, %while.cond
  %n.addr.113 = phi i32 [ %dec, %while.cond ], [ %n.addr.0.lcssa, %while.cond.preheader ]
  %dec = add nsw i32 %n.addr.113, -1
  %call1 = tail call i32 @_Z4worki(i32 noundef %dec)
  %cmp2 = icmp eq i32 %call1, 3
  br i1 %cmp2, label %while.body.while.end_crit_edge, label %while.cond, !llvm.loop !10

while.body.while.end_crit_edge:                   ; preds = %while.body
  br label %while.end, !llvm.loop !10

while.end:                                        ; preds = %while.cond, %while.body.while.end_crit_edge, %while.cond.preheader
  %dec.lcssa = phi i32 [ %dec, %while.body.while.end_crit_edge ], [ -1, %while.cond.preheader ], [ -1, %while.cond ]
  ret i32 %dec.lcssa
}

attributes #0 = { mustprogress ssp uwtable(sync) "frame-pointer"="non-leaf" "no-trapping-math"="true" "probe-stack"="__chkstk_darwin" "stack-protector-buffer-size"="8" "target-cpu"="apple-m1" "target-features"="+aes,+altnzcv,+bti,+ccdp,+ccidx,+ccpp,+complxnum,+crc,+dit,+dotprod,+flagm,+fp-armv8,+fp16fml,+fptoint,+fullfp16,+jsconv,+lse,+neon,+pauth,+perfmon,+predres,+ras,+rcpc,+rdm,+sb,+sha2,+sha3,+specrestrict,+ssbs,+v8.1a,+v8.2a,+v8.3a,+v8.4a,+v8.5a,+v8a" }
attributes #1 = { "frame-pointer"="non-leaf" "no-trapping-math"="true" "probe-stack"="__chkstk_darwin" "stack-protector-buffer-size"="8" "target-cpu"="apple-m1" "target-features"="+aes,+altnzcv,+bti,+ccdp,+ccidx,+ccpp,+complxnum,+crc,+dit,+dotprod,+flagm,+fp-armv8,+fp16fml,+fptoint,+fullfp16,+jsconv,+lse,+neon,+pauth,+perfmon,+predres,+ras,+rcpc,+rdm,+sb,+sha2,+sha3,+specrestrict,+ssbs,+v8.1a,+v8.2a,+v8.3a,+v8.4a,+v8.5a,+v8a" }
attributes #2 = { cold nofree noreturn nounwind "frame-pointer"="non-leaf" "no-trapping-math"="true" "probe-stack"="__chkstk_darwin" "stack-protector-buffer-size"="8" "target-cpu"="apple-m1" "target-features"="+aes,+altnzcv,+bti,+ccdp,+ccidx,+ccpp,+complxnum,+crc,+dit,+dotprod,+flagm,+fp-armv8,+fp16fml,+fptoint,+fullfp16,+jsconv,+lse,+neon,+pauth,+perfmon,+predres,+ras,+rcpc,+rdm,+sb,+sha2,+sha3,+specrestrict,+ssbs,+v8.1a,+v8.2a,+v8.3a,+v8.4a,+v8.5a,+v8a" }
attributes #3 = { mustprogress nocallback nofree nosync nounwind willreturn memory(argmem: readwrite) }
attributes #4 = { cold noreturn }
attributes #5 = { nounwind "frame-pointer"="non-leaf" "no-trapping-math"="true" "probe-stack"="__chkstk_darwin" "stack-protector-buffer-size"="8" "target-cpu"="apple-m1" "target-features"="+aes,+altnzcv,+bti,+ccdp,+ccidx,+ccpp,+complxnum,+crc,+dit,+dotprod,+flagm,+fp-armv8,+fp16fml,+fptoint,+fullfp16,+jsconv,+lse,+neon,+pauth,+perfmon,+predres,+ras,+rcpc,+rdm,+sb,+sha2,+sha3,+specrestrict,+ssbs,+v8.1a,+v8.2a,+v8.3a,+v8.4a,+v8.5a,+v8a" }
attributes #6 = { nofree nosync nounwind memory(none) }
attributes #7 = { noinline noreturn nounwind ssp uwtable(sync) "frame-pointer"="non-leaf" "no-trapping-math"="true" "stack-protector-buffer-size"="8" "target-cpu"="apple-m1" "target-features"="+aes,+altnzcv,+bti,+ccdp,+ccidx,+ccpp,+complxnum,+crc,+dit,+dotprod,+flagm,+fp-armv8,+fp16fml,+fptoint,+fullfp16,+jsconv,+lse,+neon,+pauth,+perfmon,+predres,+ras,+rcpc,+rdm,+sb,+sha2,+sha3,+specrestrict,+ssbs,+v8.1a,+v8.2a,+v8.3a,+v8.4a,+v8.5a,+v8a" }
attributes #8 = { cold nofree noreturn }
attributes #9 = { cold noreturn nounwind }
attributes #10 = { nounwind }
attributes #11 = { noreturn }
attributes #12 = { noreturn nounwind }

!llvm.module.flags = !{!0, !1, !2, !3, !4}
!llvm.ident = !{!5}

!0 = !{i32 2, !"SDK Version", [2 x i32] [i32 27, i32 2]}
!1 = !{i32 1, !"wchar_size", i32 4}
!2 = !{i32 8, !"PIC Level", i32 2}
!3 = !{i32 7, !"uwtable", i32 1}
!4 = !{i32 7, !"frame-pointer", i32 1}
!5 = !{!"Apple clang version 21.0.0 (clang-2100.4.1.1)"}
!6 = !{!7, !7, i64 0}
!7 = !{!"int", !8, i64 0}
!8 = !{!"omnipotent char", !9, i64 0}
!9 = !{!"Simple C++ TBAA"}
!10 = distinct !{!10, !11, !12}
!11 = !{!"llvm.loop.mustprogress"}
!12 = !{!"llvm.loop.unroll.disable"}
