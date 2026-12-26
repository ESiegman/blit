#!/bin/sh
# Makes the files tests/binaries has, with LLVM's compiler and linkers
# (clang, ld.lld, ld64.lld, llvm-ar, llvm-lipo): ELF and Mach-O, for
# x86-64, Arm and RISC-V. They are kept in the repository, so that the tests
# need none of these.
#   sh make.sh [OUT]   (OUT: a folder; here if none is given)
set -e
cd "$(dirname "$0")"
out=${1:-.}
tmp=$(mktemp -d)
trap 'rm -rf "$tmp"' EXIT
c="clang -Os -ffreestanding -fno-stack-protector -fno-unwind-tables -fno-asynchronous-unwind-tables -fno-ident -fdebug-compilation-dir=. -ffile-prefix-map=$PWD=."

# ELF for x86-64: a program that needs a library, the library, an archive of the two.
$c --target=x86_64-linux-gnu -fPIC -g -c prog.c -o "$tmp/prog.o"
$c --target=x86_64-linux-gnu -fPIC -c help.c -o "$tmp/help.o"
$c --target=x86_64-linux-gnu -fPIC -c cxx.cpp -o "$out/cxx-x64.o"
ld.lld -shared -soname libhelp.so -z separate-code -z max-page-size=4096 "$tmp/help.o" -o "$out/libhelp.so"
echo 'int puts(const char *s) { return !s; }' | $c --target=x86_64-linux-gnu -fPIC -x c -c - -o "$tmp/puts.o"
ld.lld -shared -soname libc.so.6 "$tmp/puts.o" -o "$tmp/libc.so"
ld.lld -pie -e start -rpath '$ORIGIN' -z max-page-size=4096 --build-id=0x0123456789abcdef -dynamic-linker /lib64/ld-linux-x86-64.so.2 "$tmp/prog.o" "$out/libhelp.so" "$tmp/libc.so" -o "$out/prog-x64.elf"
rm -f "$out/libprog.a"
(cd "$tmp" && llvm-ar rcsD libprog.a prog.o help.o)
cp "$tmp/libprog.a" "$out/libprog.a"
# For RISC-V: a firmware's, linked at fixed addresses with its map beside it.
$c --target=riscv32-unknown-elf -march=rv32imac -mabi=ilp32 -g -c prog.c -o "$tmp/rv-prog.o"
$c --target=riscv32-unknown-elf -march=rv32imac -mabi=ilp32 -c help.c -o "$tmp/rv-help.o"
echo 'int puts(const char *s) { return !s; }' | $c --target=riscv32-unknown-elf -march=rv32imac -mabi=ilp32 -x c -c - -o "$tmp/rv-puts.o"
(cd "$tmp" && ld.lld -m elf32lriscv -e start -Ttext=0x20000000 -Tdata=0x80000000 -Map=prog-rv32.map rv-prog.o rv-help.o rv-puts.o -o prog-rv32.elf)
cp "$tmp/prog-rv32.elf" "$tmp/prog-rv32.map" "$out"
# Mach-O: linked for x86-64 and Arm, an object for each, for an Arm
# microcontroller and for RISC-V, and one file for two processors.
printf -- '--- !tapi-tbd\ntbd-version: 4\ntargets: [ x86_64-macos, arm64-macos ]\ninstall-name: /usr/lib/libSystem.B.dylib\nexports:\n  - targets: [ x86_64-macos, arm64-macos ]\n    symbols: [ _puts, dyld_stub_binder ]\n...\n' >"$tmp/libSystem.tbd"
for a in x86_64 arm64; do
    $c --target=$a-apple-macos13 -g -c prog.c -o "$tmp/$a-prog.o"
    $c --target=$a-apple-macos13 -c help.c -o "$tmp/$a-help.o"
    (cd "$tmp" && ld64.lld -arch $a -platform_version macos 13 13 -dylib -install_name @rpath/libhelp.dylib $a-help.o libSystem.tbd -o libhelp-$a.dylib &&
        ld64.lld -arch $a -platform_version macos 13 13 -e _start -rpath @loader_path $a-prog.o libhelp-$a.dylib libSystem.tbd -o prog-$a.macho)
done
cp "$tmp/prog-x86_64.macho" "$out/prog-x64.macho"
cp "$tmp/prog-arm64.macho" "$out/prog-arm64.macho"
llvm-lipo -create "$tmp/x86_64-help.o" "$tmp/arm64-help.o" -output "$out/help-universal.o"
$c --target=armv7m-apple-none-macho -mthumb -c help.c -o "$out/help-armv7m.macho.o"
printf '.globl _help\n_help:\n  addi a0, a0, 1\n  ret\n' | llvm-mc -triple=riscv32-apple-macho -filetype=obj -o "$out/help-rv32.macho.o"
# A Mach-O program with the map Apple's own ld writes, where there is one (a
# Mac): what no one calls left out.
if command -v xcrun >/dev/null; then
    for f in prog.c help.c cxx.cpp; do
        xcrun clang -target arm64-apple-macos13 -Os -g -fdebug-compilation-dir=. "-ffile-prefix-map=$PWD=." -c $f -o "$tmp/mac-${f%.*}.o"
    done
    (cd "$tmp" && xcrun ar -rc libmac.a mac-help.o &&
        xcrun ld -arch arm64 -platform_version macos 13 13 -e _start -dead_strip -u __Z3sumPKN5shape6SquareEj -syslibroot "$(xcrun --show-sdk-path)" mac-prog.o mac-cxx.o libmac.a -lSystem -map prog-mac.map -o prog-mac.macho)
    cp "$tmp/prog-mac.macho" "$tmp/prog-mac.map" "$out"
fi
