; RUN: llc -mtriple=riscv32 < %s | FileCheck %s --check-prefix=RV32
; RUN: llc -mtriple=riscv64 < %s | FileCheck %s --check-prefix=RV64

define i32 @add3(i32 %a) {
; RV32-LABEL: add3:
; RV32:       addi a0, a0, 3
; RV32-NEXT:  ret
;
; RV64-LABEL: add3:
; RV64:       addi a0, a0, 3
; RV64-NEXT:  ret
  %r = add i32 %a, 3
  ret i32 %r
}
