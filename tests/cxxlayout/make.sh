#!/bin/sh
# Makes the files tests/cxxlayout_test.cpp reads: sample.cpp compiled by GCC
# and by clang for four processors, clang for a Mac too, each object with an objdump's
# text of its code; the object blit asks for one class's virtual tables with
# (NAME-tables.o); and sizes.txt, what the linked programs say: the memory
# their coroutines ask for as they run (under qemu, for another processor),
# and the sizes of their virtual tables and functions. They are kept in the
# repository, so that the tests need no compiler.
#   sh make.sh [OUT]   (OUT: a folder; here if none is given)
set -e
cd "$(dirname "$0")"
out=$(cd "${1:-.}" && pwd)
tmp=$(mktemp -d)
trap 'rm -rf "$tmp"' EXIT
flags="-std=c++20 -g -gno-column-info -ffile-prefix-map=$PWD=. -fno-ident -fno-stack-protector"
: >"$out/sizes.txt"

one() {  # NAME OBJDUMP RUN COMPILER...: (RUN: what runs the program, "none" where nothing does)
    name=$1 dump=$2 run=$3
    shift 3
    [ "${1#clang}" = "$1" ] || set -- "$@" -Qunused-arguments
    "$@" $flags -c sample.cpp -o "$out/$name.o"
    "$dump" -d --no-show-raw-insn "$out/$name.o" | sed "s|^.*file format|$name.o: file format|" >"$out/$name.list"
    printf '#include "sample.cpp"\nstruct blit_probe_ : ui::Circle { virtual void blit_key_(); };\n__attribute__((used)) void blit_probe_::blit_key_() {}\n' |
        "$@" $flags -O0 -frtti -fno-access-control -Dfinal= -w $CLASSES -x c++ -c -o "$out/$name-tables.o" -
    [ "$run" != none ] || return 0
    "$@" $flags sample.cpp rest.cpp -o "$tmp/$name"
    $run "$tmp/$name" | sed "s/^frame /$name frame /" >>"$out/sizes.txt"
    nm -SC "$tmp/$name" | sed -n "s/^[0-9a-f]* 0*\([0-9a-f]*\) [A-Za-z] \(vtable for ui::[A-Z][a-z]*\|[a-z]*(int)\)\( .clone .cold.\)\{0,1\}$/\1 \2/p" | while read -r size what; do echo "$name $((0x$size)) $what"; done | sort >>"$out/sizes.txt"
}
CLASSES=-femit-class-debug-always
one gcc-x86-64 objdump "" ${GXX:-g++-16} -O2
one gcc-riscv riscv64-linux-gnu-objdump "qemu-riscv64 -L /usr/riscv64-linux-gnu" riscv64-linux-gnu-g++ -O2
one gcc-arm arm-none-eabi-objdump none arm-none-eabi-g++ -mcpu=cortex-m4 -mthumb -O2
CLASSES=-fstandalone-debug
one clang-x86-64 llvm-objdump "" clang++ -O0
one clang-aarch64 llvm-objdump "qemu-aarch64 -L /usr/aarch64-linux-gnu" clang++ --target=aarch64-linux-gnu -O2
one clang-mac llvm-objdump none clang++ --target=arm64-apple-macos14 -O2
