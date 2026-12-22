#map = affine_map<(d0, d1) -> (d0, d1)>
#map1 = affine_map<(d0, d1) -> (d1, d0)>
module @tile attributes {gpu.container_module} {
  memref.global "private" constant @scale : memref<f32> = dense<2.000000e+00>
  func.func private @report(f32)
  gpu.module @kernels {
    gpu.func @fill(%arg0: memref<4x8xf32>, %arg1: f32) kernel {
      %thread_id_x = gpu.thread_id  x
      %thread_id_y = gpu.thread_id  y
      memref.store %arg1, %arg0[%thread_id_y, %thread_id_x] : memref<4x8xf32>
      gpu.return
    }
  }
  func.func @sum(%arg0: memref<4x8xf32>, %arg1: index) -> f32 {
    %cst = arith.constant 0.000000e+00 : f32
    %c0 = arith.constant 0 : index
    %c1 = arith.constant 1 : index
    %0:2 = "test.shape"(%arg0) : (memref<4x8xf32>) -> (index, index)
    %1:2 = scf.for %arg2 = %c0 to %arg1 step %c1 iter_args(%arg3 = %cst, %arg4 = %cst) -> (f32, f32) {
      %2 = affine.for %arg5 = 0 to 8 iter_args(%arg6 = %arg3) -> (f32) {
        %5 = memref.load %arg0[%arg2, %arg5] : memref<4x8xf32>
        %6 = arith.addf %arg6, %5 : f32
        affine.yield %6 : f32
      }
      %3 = arith.cmpf ogt, %2, %arg4 : f32
      %4 = scf.if %3 -> (f32) {
        scf.yield %2 : f32
      } else {
        scf.yield %arg4 : f32
      }
      scf.yield %2, %4 : f32, f32
    }
    call @report(%1#1) : (f32) -> ()
    return %1#0 : f32
  }
  func.func @twice(%arg0: tensor<4x8xf32>, %arg1: tensor<8x4xf32>) -> tensor<8x4xf32> {
    %0 = memref.get_global @scale : memref<f32>
    %1 = memref.load %0[] : memref<f32>
    %2 = linalg.generic {indexing_maps = [#map, #map1], iterator_types = ["parallel", "parallel"]} ins(%arg0 : tensor<4x8xf32>) outs(%arg1 : tensor<8x4xf32>) {
    ^bb0(%in: f32, %out: f32):
      %3 = arith.mulf %in, %1 : f32
      linalg.yield %3 : f32
    } -> tensor<8x4xf32>
    return %2 : tensor<8x4xf32>
  }
  func.func @run(%arg0: memref<4x8xf32>, %arg1: f32, %arg2: i1) {
    %c4 = arith.constant 4 : index
    %c8 = arith.constant 8 : index
    %c1 = arith.constant 1 : index
    cf.cond_br %arg2, ^bb1(%c8 : index), ^bb2
  ^bb1(%0: index):  // pred: ^bb0
    gpu.launch_func  @kernels::@fill blocks in (%c1, %c1, %c1) threads in (%0, %c4, %c1)  args(%arg0 : memref<4x8xf32>, %arg1 : f32)
    cf.br ^bb2
  ^bb2:  // 2 preds: ^bb0, ^bb1
    gpu.launch blocks(%arg3, %arg4, %arg5) in (%arg9 = %c1, %arg10 = %c1, %arg11 = %c1) threads(%arg6, %arg7, %arg8) in (%arg12 = %c8, %arg13 = %c4, %arg14 = %c1) {
      memref.store %arg1, %arg0[%arg7, %arg6] : memref<4x8xf32>
      gpu.terminator
    }
    return
  }
}
