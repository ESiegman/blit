#!/bin/sh
# Makes the dumps here again, of dot.cpp: Clang's and GCC's IR and assembly,
# each for RISC-V and one other target, at -O0 and -O2. The assembly without
# its debug information (its sections are long, and only the code's lines are
# read). CLANG, GCC_RISCV and GCC_OTHER name the compilers.
set -e
cd "$(dirname "$0")"
: "${CLANG:=clang++}" "${GCC_RISCV:=riscv64-elf-g++}" "${GCC_OTHER:=g++-16}"
map="-ffile-prefix-map=$PWD=/src -I.."
code() { awk '/^[ \t]*\.section[ \t].*debug/ { on = 0 } /^[ \t]*(\.text|\.section[ \t]+(\.text|__TEXT))/ { on = 1 } NR == 1 { on = 1 } on || /\.ident/'; }
for o in O0 O2; do
    for t in riscv64-unknown-elf x86_64-pc-linux-gnu; do
        n=clang-${t%%-*}-$o
        $CLANG --target=$t -$o $map -S -g -fno-asynchronous-unwind-tables -o - dot.cpp | code >$n.s
        $CLANG --target=$t -$o $map -S -emit-llvm -g -fno-discard-value-names -o $n.ll dot.cpp
    done
    for t in riscv64 other; do
        cc=$GCC_RISCV
        [ $t = riscv64 ] || cc=$GCC_OTHER
        n=gcc-$t-$o
        $cc -$o $map -S -g -gno-variable-location-views -fno-asynchronous-unwind-tables -o - dot.cpp | code >$n.s
        $cc -$o $map -S -fdump-tree-optimized-lineno=stdout -o /dev/null dot.cpp >$n.optimized
        $cc -$o $map -S -fdump-rtl-final=stdout -fdump-noaddr -o /dev/null dot.cpp >$n.final
    done
done
