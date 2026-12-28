#!/bin/sh
# Compiles checks.hip again with the real compilers, no GPU needed: clang with
# its AMDGPU target and lld for AMD's listings (gfx1250's are ROCm 10.2's),
# CUDA's nvcc and nvdisasm (pip has both: nvidia-cuda-nvcc,
# nvidia-cuda-nvdisasm) for NVIDIA's. The sources are compiled as
# /w/checks.hip, the path the listings name.
#   ./make.sh [amd] [nvidia]
#   blit_gpuflow_test write .      # and what is found in them (read it before you commit it)
set -e
here=$(cd "$(dirname "$0")" && pwd)
mkdir -p /w && cp "$here/checks.hip" "$here/threads.hpp" /w/ && cd /w
hip="clang++ -x hip -O2 -g -nogpuinc -nogpulib --cuda-device-only"
for who in ${*:-amd nvidia}; do
    if [ "$who" = amd ]; then
        for a in gfx90a gfx1201 gfx1250; do
            $hip --offload-arch=$a -S -Rpass-analysis=kernel-resource-usage checks.hip -o out.s 2> out.err
            # (Without the debug information, which nothing here reads, and the padding of comments.)
            awk '/^\t\.section\t\.debug_/ {skip = 1} /^\t\.(text|section\t[^.]|section\t\.[^d]|amdgpu_metadata|ident)/ {skip = 0} !skip && !/^(\.Ltmp|\.Lfunc_|\t\.cfi_|\t\.p2align|; %bb|\t;DEBUG_VALUE)/' out.s | sed 's/  *;/ ;/' > "$here/$a.s"
            grep -v '^ *[0-9]* |\|^ *|' out.err > "$here/$a.err"
        done
        # A program: the four functions that say the most.
        for a in gfx90a gfx1250; do
            $hip --offload-arch=$a --no-gpu-bundle-output checks.hip -o out.co
            { llvm-objdump -d -l --no-show-raw-insn out.co | awk '/^[0-9a-f]+ </ {keep = /halves|wait_if|calls|crowded/} keep || /format|section/' > isa; cat isa; echo '--- notes'; echo '--- places'
              sed -n -E '/s_barrier|_cmpx?_|saveexec|scratch|offset:.*s32/s/.*\/\/ *([0-9A-Fa-f]+):.*/0x\1/p' isa | llvm-symbolizer --obj=out.co --inlines --print-address; } > "$here/$a.program"
        done
    else
        nvcc -x cu -lineinfo -cubin -res-usage -arch=sm_90 --maxrregcount 24 checks.hip -o out.cubin 2> "$here/sm_90.err"
        nvdisasm -c -gi out.cubin > "$here/sm_90.sass"
        nvcc -x cu -lineinfo -ptx -arch=sm_90 checks.hip -o "$here/checks.ptx"
    fi
done
