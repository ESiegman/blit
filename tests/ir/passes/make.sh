#!/bin/sh
# Makes the recordings here again: Clang's passes over scale.cpp with a
# plugin's pass among them (stamp.cpp), mlir-opt's over scale.mlir, and the
# dumps of some of GCC's (gcc/), each asked for as blit asks (irpassesllvm.cpp,
# irpassesmlir.cpp, irpassesgcc.cpp). LLVM is where Clang, its headers and
# mlir-opt are, GCC the compiler.
set -e
cd "$(dirname "$0")"
: "${LLVM:=$(brew --prefix llvm)}" "${GCC:=g++-16}"
tmp=$(mktemp -d)
trap 'rm -rf "$tmp"' EXIT
undefined=
[ "$(uname)" != Darwin ] || undefined="-undefined dynamic_lookup"
"$LLVM/bin/clang++" -std=c++20 -fno-rtti -fPIC -shared $undefined "-I$LLVM/include" -o "$tmp/stamp.so" stamp.cpp
"$LLVM/bin/clang++" --target=x86_64-pc-linux-gnu -S -emit-llvm -g -fno-discard-value-names -mllvm -print-changed -o - \
    -ffile-prefix-map="$PWD=/src" -O1 -gline-tables-only "-fpass-plugin=$tmp/stamp.so" scale.cpp \
    -mllvm -print-loop-func-scope -mllvm -print-inst-debug-locs 2>llvm.txt >"$tmp/out"
{ echo; echo "@@ end"; cat "$tmp/out"; } >>llvm.txt
"$LLVM/bin/mlir-opt" scale.mlir --canonicalize --cse --convert-scf-to-cf --mlir-disable-threading --mlir-print-ir-before-all --mlir-print-ir-after-all \
    --mlir-print-ir-module-scope --mlir-print-local-scope --mlir-print-debuginfo 2>mlir.txt >"$tmp/out"
rm -rf gcc
mkdir gcc
$GCC -S -O1 -fdump-tree-all-lineno -fdump-ipa-all-lineno -fdump-rtl-all -fdump-noaddr -fdump-unnumbered-links -o "$tmp/out.s" scale.cpp
for p in gimple cfg ssa einline early_optimizations inline ccp2 forwprop1 fre3 ivopts optimized expand vregs combine final; do
    for f in "$tmp"/out*.[0-9][0-9][0-9][tri]."$p"; do
        [ ! -f "$f" ] || cp "$f" "gcc/scale.cpp.${f##*.cpp.}"
    done
done
