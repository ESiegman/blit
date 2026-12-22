// RUN: mlir-opt %s --canonicalize --cse --convert-scf-to-cf | FileCheck %s
func.func @total(%a: memref<?xi32>, %n: index) -> i32 {
  %c0 = arith.constant 0 : index
  %c1 = arith.constant 1 : index
  %z = arith.constant 0 : i32
  %unused = arith.addi %z, %z : i32
  %s = scf.for %i = %c0 to %n step %c1 iter_args(%t = %z) -> (i32) {
    %v = memref.load %a[%i] : memref<?xi32>
    %w = memref.load %a[%i] : memref<?xi32>
    %d = arith.addi %v, %w : i32
    %u = arith.addi %t, %d : i32
    scf.yield %u : i32
  }
  return %s : i32
}
