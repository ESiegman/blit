#!/bin/sh
# Makes the files tests/debuginfo has: one program (shapes.cpp, scale.cpp)
# by GCC and by clang, with DWARF 4 and 5, for x86-64, AArch64 and RISC-V,
# linked by GNU ld and by lld; its objects before linking; a program and its
# debug information apart (ELF, Mach-O's .dSYM, .dwo files). They are kept in the
# repository, so that the tests need none of these.
#   sh make.sh [OUT]   (OUT: a folder; here if none is given)
set -e
cd "$(dirname "$0")"
out=$(cd "${1:-.}" && pwd)
tmp=$(mktemp -d)
trap 'rm -rf "$tmp"' EXIT
gxx=${GXX:-g++-16}
f="-O1 -ffreestanding -fno-exceptions -fno-rtti -fno-stack-protector -fno-asynchronous-unwind-tables -fno-pic -ffile-prefix-map=$PWD=."
printf '.globl __cxa_pure_virtual\n__cxa_pure_virtual:\n' >"$tmp/none.s"

both() {  # NAME COMPILER...: its two objects
    name=$1
    shift
    for s in shapes scale; do "$@" $f -c $s.cpp -o "$tmp/$name-$s.o"; done
}
both gcc5 $gxx -g -gdwarf-5
both gcc4 $gxx -g -gdwarf-4 -fdebug-types-section -gz=zlib
both clang5 clang++ --target=aarch64-linux-gnu -g -gdwarf-5
both clang4 clang++ --target=aarch64-linux-gnu -g -gdwarf-4
both riscv clang++ --target=riscv32-unknown-elf -march=rv32imac -mabi=ilp32 -mrelax -g -gdwarf-5
both arm64 clang++ --target=arm64-apple-macos13 -g -gdwarf-5
for n in gcc5 gcc4; do
    ld -static -e run --build-id=0xaa55${n#gcc}0 -z max-page-size=4096 -z noseparate-code $([ $n = gcc4 ] && echo --compress-debug-sections=zlib) "$tmp/$n-shapes.o" "$tmp/$n-scale.o" -o "$out/$n.elf"
done
for n in clang5 clang4; do
    ld.lld -static -e run -z max-page-size=4096 "$tmp/$n-shapes.o" "$tmp/$n-scale.o" -o "$out/$n.elf"
done
cp "$tmp/gcc5-shapes.o" "$out/gcc5.o"
cp "$tmp/riscv-shapes.o" "$out/riscv.o"
# Most of it kept in .dwo files (one's, before DWARF 5, in GNU's way).
here=$PWD
(cd "$tmp" && for s in shapes scale; do
    $gxx $f "-ffile-prefix-map=$here=." "-ffile-prefix-map=$tmp=." -g -gdwarf-5 -gsplit-dwarf -c "$here/$s.cpp" -o split5-$s.o
    clang++ --target=x86_64-linux-gnu $f "-ffile-prefix-map=$here=." "-ffile-prefix-map=$tmp=." -g -gdwarf-4 -gsplit-dwarf -c "$here/$s.cpp" -o split4-$s.o
done
for n in split5 split4; do
    ld -static -e run --build-id=none -z max-page-size=4096 -z noseparate-code $n-shapes.o $n-scale.o -o "$out/$n.elf"
    cp $n-shapes.dwo $n-scale.dwo "$out"
done)
# Its debug information taken out, into a file of its own.
objcopy --only-keep-debug "$out/gcc5.elf" "$out/apart.elf.debug"
objcopy --strip-all "$out/gcc5.elf" "$out/apart.elf"
printf -- '--- !tapi-tbd\ntbd-version: 4\ntargets: [ arm64-macos ]\ninstall-name: /usr/lib/libSystem.B.dylib\nexports:\n  - targets: [ arm64-macos ]\n    symbols: [ dyld_stub_binder ]\n...\n' >"$tmp/libSystem.tbd"
(cd "$tmp" && ld64.lld -arch arm64 -platform_version macos 13 13 -e _run arm64-shapes.o arm64-scale.o libSystem.tbd -o mac.macho && dsymutil mac.macho -o mac.dSYM && llvm-strip -S mac.macho -o "$out/mac.macho" && cp mac.dSYM/Contents/Resources/DWARF/mac.macho "$out/mac.macho.dwarf")
