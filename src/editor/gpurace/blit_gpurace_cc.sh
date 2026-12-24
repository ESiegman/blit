#!/bin/sh
# A compiler's command run for "Find races between the CPU and the GPU"
# (gpurace.hpp): cc.sh COMPILER ARGUMENTS..., as CMake's compiler launcher or
# from the commands of the same names put first on the PATH (bin/). It adds
# what the checker needs, and for blit's own has a file with kernels compiled
# once more, for the GPU alone, into text that says what each kernel reads
# and writes (code/*.ll of clang and hipcc, code/*.ptx of nvcc).
#
# From run.sh: BLIT_GPURACE_DIR, the run's folder; BLIT_GPURACE_TOOL, "blit"
# or "scabbard" (with SCABBARD_PATH); BLIT_GPURACE_LINK=1 where a program is
# linked by this too (CMake's links have their options in its cache).

real=$1
shift
case $# in 0) exec "$real" ;; esac

# One compiler may run another by its name on the PATH (nvcc the host's, an
# MPI wrapper its own): that one is told nothing twice.
case ${BLIT_GPURACE_INNER:-} in 1) exec "$real" "$@" ;; esac

name=${real##*/}
kind=cc
case $name in
    *nvcc*) kind=nvcc ;;
    *hipcc*)
        kind=hipcc
        case ${HIP_PLATFORM:-amd} in nvidia) kind=nvcc ;; esac
        ;;
    *clang*) kind=clang ;;
esac

# (Where the names of its sources are from, should they be short.)
printf '%s\n' "$PWD" >> "$BLIT_GPURACE_DIR/dirs"

# An argument as a word of the shell's, added to `line`.
line=
put() {
    case $1 in
        *\'*) line="$line '$(printf '%s' "$1" | sed "s/'/'\\\\''/g")'" ;;
        *) line="$line '$1'" ;;
    esac
}

# What the command does, and its words without what is not for a second
# compile (what it makes, the files it is made of, the GPUs it is for).
step=link
lang=
kernels=
out=
again=
skip=
arch=
gpu=no
for a in "$@"; do
    case $skip in
        drop) skip=; continue ;;
        out) out=$a; skip=; continue ;;
        lang)
            skip= lang=$a
            case $a in hip | cuda | cu) gpu=yes ;; esac
            continue
            ;;
        keep)
            skip= line=$again
            put "$a"
            again=$line
            continue
            ;;
    esac
    case $a in
        -E | -M | -MM | -S | -fsyntax-only | --version | -v | -dryrun | --dryrun | -ptx | --ptx | -cubin | --cubin | -print-* | --print-* | -dump* | -###) step=other ;;
        -c | --compile | -dc | -dw) step=compile; continue ;;
        -o) skip=out; continue ;;
        -o?*) out=${a#-o}; continue ;;
        -MF | -MT | -MQ | -L | -l | -T | -z | -u | -Xlinker | -Xoffload-linker) skip=drop; continue ;;
        -MD | -MMD | -MP | -MF* | -MT* | -MQ* | -l* | -L* | -Wl,* | -shared | -rdynamic | -pthread | -s) continue ;;
        -Winvalid-pch | -fsanitize=* | -Werror | -flto | -flto=* | -foffload-lto*) continue ;;
        -x) skip=lang; continue ;;
        -xhip | -xcuda) lang=${a#-x} gpu=yes; continue ;;
        -xnone) lang=none; continue ;;
        -x*) lang=${a#-x}; continue ;;
        -I | -isystem | -iquote | -idirafter | -D | -U | -include | -imacros | -isysroot | --sysroot | -target | -Xclang | -mllvm | -Xpreprocessor | -Xarch_device | -Xcompiler | -ccbin | --compiler-options | --compiler-bindir | --pre-include | --include-path | --options-file | -optf | --std)
            line=$again
            put "$a"
            again=$line skip=keep
            continue
            ;;
        --offload-arch=* | --cuda-gpu-arch=*)
            case $kind in nvcc) continue ;; esac
            case $arch in '') arch=${a#*=} arch=${arch%%,*} ;; esac
            continue
            ;;
        -gencode | --generate-code | -arch | --gpu-architecture | -code | --gpu-code | --device-link-jobs | -t | --threads) skip=drop; continue ;;
        -gencode=* | --generate-code=* | -arch=* | --gpu-architecture=* | -code=* | --gpu-code=* | -G | --device-debug | -rdc=* | --relocatable-device-code=* | -t=* | --threads=* | -t[0-9]* | -forward-unknown-*) case $a in -forward-unknown-*) ;; *) continue ;; esac ;;
        -fgpu-rdc | --cuda-host-only | --offload-host-only) continue ;;
        -*) ;;
        *.o | *.obj | *.a | *.so | *.so.* | *.lo) continue ;;
        *)
            case $a in
                *.hip | *.cu) k=yes ;;
                *.cpp | *.cc | *.cxx | *.c++ | *.C)
                    k=no
                    case $lang in hip | cuda | cu) k=yes ;; '') case $kind in hipcc) k=yes ;; esac ;; esac
                    ;;
                *) k=no; case $lang in hip | cuda | cu) k=yes ;; esac ;;
            esac
            line=
            case $k in
                yes) gpu=yes; put "$a"; kernels="$kernels$line" ;;
            esac
            continue
            ;;
    esac
    line=$again
    put "$a"
    again=$line
done

case $step in other) exec "$real" "$@" ;; esac

# ---- LLNL's Scabbard: its pass in the host's and the GPU's code

case ${BLIT_GPURACE_TOOL:-blit} in
    scabbard)
        s=$SCABBARD_PATH
        case $kind-$gpu-$step in
            nvcc-*) ;;
            hipcc-* | clang-*)
                set -- "$@" -g -fgpu-rdc -foffload-lto=full
                case $gpu-$step in yes-*) set -- "$@" "-fpass-plugin=$s/libinstr.so" ;; esac
                ;;
        esac
        case ${BLIT_GPURACE_LINK:-}$step in
            1link) set -- "$@" -Xoffload-linker "--load-pass-plugin=$s/libinstr.so" "-L$s" -lrtl -lrtl.device -ldefaultStream.leg -lpthread ;;
        esac
        exec "$real" "$@"
        ;;
esac

# ---- blit's own: the GPU's code as text, then the command with
# ThreadSanitizer. (The first is a help, not a need: where it fails, a
# kernel's own types say what it may write.)

code_of() {
    n=$((n + 1))
    file=$BLIT_GPURACE_DIR/code/$id-$n
    line=
    put "$1"
    case $kind in
        nvcc) eval "BLIT_GPURACE_INNER=1 \"\$real\" $again ${lang:+-x cu} -ptx -lineinfo $line -o \"\$file.ptx\"" ;;
        *)
            x=hip
            case $lang in cuda | cu) x=cuda ;; '') case $1 in *.cu) x=cuda ;; esac ;; esac
            eval "BLIT_GPURACE_INNER=1 \"\$real\" $again ${arch:+--offload-arch=$arch} -x $x $line --cuda-device-only -emit-llvm -S -O1 -gline-tables-only -o \"\$file.ll\""
            ;;
    esac > /dev/null 2>&1 || echo "blit: $1: its GPU code could not be read as text, so its kernels' own types say what they write" >&2
}
case $kernels in
    ?*)
        id=$(printf '%s %s %s' "$PWD" "$out" "$kernels" | cksum | tr -d ' ')
        n=0
        eval "for file_of in $kernels; do code_of \"\$file_of\"; done"
        ;;
esac

case $kind in
    nvcc) set -- "$@" -g -Xcompiler -fsanitize=thread,-fno-omit-frame-pointer ;;
    *) set -- "$@" -g -fsanitize=thread -fno-omit-frame-pointer ;;
esac
case $gpu-$kind in yes-hipcc | yes-clang) set -- "$@" -Wno-option-ignored ;; esac
case ${BLIT_GPURACE_LINK:-}$step-$kind in
    1link-nvcc)  # (It would read an @file as one of its own.)
        while read -r w; do
            w=${w#\"}
            set -- "$@" -Xlinker "${w%\"}"
        done < "$BLIT_GPURACE_DIR/link"
        ;;
    1link-*) set -- "$@" "-Wl,@$BLIT_GPURACE_DIR/link" ;;
esac
export BLIT_GPURACE_INNER=1
exec "$real" "$@"
