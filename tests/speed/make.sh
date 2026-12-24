#!/bin/sh
# Makes the files tests/speed has: what each compiler reports of loops.c's
# loops, as blit asks it to (blit_loopreport_test --command prints how), and
# the debug information of share.cpp and pipe.c, by GCC and by clang. They are
# kept in the repository, so that the tests need no compiler.
#   sh tests/speed/make.sh COMMAND...   (what runs blit_loopreport_test here: docs/development.md)
set -e
run=$* tmp=$(mktemp -d)
trap 'rm -rf "$tmp"' EXIT
cd "$(dirname "$0")"
report() {  # NAME REPORTER COMPILER...: NAME.txt.gz
    name=$1 kind=$2
    shift 2
    (cd ../.. && $run --command "$kind" "$@" -O3 -c loops.c) >"$tmp/run"
    sh "$tmp/run" | gzip -9n >"$name.txt.gz"
}
report gcc-x86 GCC gcc-16 -march=x86-64-v3
report gcc-riscv GCC riscv64-linux-gnu-gcc -march=rv64gcv
report clang-x86 Clang clang -march=x86-64-v3
report clang-arm Clang clang --target=aarch64-linux-gnu -march=armv8-a+sve
gcc-16 -O3 -march=x86-64-v3 -fsave-optimization-record -c loops.c -o loops.o
rm loops.o  # (its record: loops.c.opt-record.json.gz)
f="-g -O0 -ffreestanding -ffile-prefix-map=$PWD=."
for n in share.cpp pipe.c; do
    cc=gcc-16 cl=clang
    [ $n = pipe.c ] || cc="g++-16 -fno-exceptions -fno-rtti" cl="clang++ -fno-exceptions -fno-rtti"
    $cc $f -fno-eliminate-unused-debug-types -c $n -o "${n%.*}-gcc.o"
    $cl $f -fstandalone-debug --target=aarch64-linux-gnu -c $n -o "${n%.*}-clang.o"
done
