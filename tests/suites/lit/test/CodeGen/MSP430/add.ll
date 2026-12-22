; RUN: llc -mtriple=msp430 < %s | FileCheck %s

define i16 @inc(i16 %a) {
; CHECK-LABEL: inc:
; CHECK: add #1, r12
; CHECK-NOT: ret
  %r = add i16 %a, 1
  ret i16 %r
}
