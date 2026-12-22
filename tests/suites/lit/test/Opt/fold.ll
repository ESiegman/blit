; RUN: opt -S -passes=instcombine < %s | FileCheck %s

define i32 @f(i32 %a) {
; CHECK-LABEL: @f(
; CHECK-NEXT: [[X:%.*]] = shl i32 %a, 2
; CHECK-NEXT: ret i32 [[X]]
  %r = mul i32 %a, 8
  ret i32 %r
}
