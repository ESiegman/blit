; RUN: opt -S -passes=instcombine < %s | FileCheck %s
; CHECK: ret i32 5
define i32 @f() {
  %r = add i32 2, 3
  ret i32 %r
}
