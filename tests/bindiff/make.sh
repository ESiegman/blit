#!/bin/sh
# Makes the programs tests/bindiff_test.cpp compares: moved.c built twice
# (NAME-was, NAME-now), linked for Arm, RISC-V, Xtensa and AVR by GNU's ld and
# for a Mac's two processors by Apple's, and as objects for the rest. They are
# kept in the repository, so that the test needs no compiler. Made on a Mac
# with the toolchains of Arm, Homebrew (RISC-V, LLVM) and the Arduino IDE
# (Xtensa, AVR) on the PATH.
#   sh make.sh [OUT]   (OUT: a folder; here if none is given)
set -e
cd "$(dirname "$0")"
out=${1:-.}
# (Without what makes one address of several variables, -fsection-anchors and
# LLVM's merged globals: with those a new variable changes the instructions.)
flags="-Os -ffreestanding -fno-ident -fno-asynchronous-unwind-tables"
link="-nostdlib -nostartfiles -Wl,-e,start -Wl,-n -Wl,-S"
tmp=$(mktemp -d)
trap 'rm -rf "$tmp"' EXIT
for build in was now; do
    libraries=
    d=-DBUILD
    [ $build = was ] || d=-DNOW
    gnu() {  # NAME PREFIX OPTIONS...
        name=$1 tool=$2
        shift 2
        "${tool}gcc" $flags -fno-section-anchors $link "$@" $d moved.c $libraries -lgcc -o "$out/$name-$build.elf"
        "${tool}objcopy" -R .comment -R .ARM.attributes -R .xtensa.info -R .xt.prop -R .xt.lit "$out/$name-$build.elf"
    }
    gnu thumb arm-none-eabi- -mcpu=cortex-m4 -mthumb
    gnu thumb-wide arm-none-eabi- -mcpu=cortex-m4 -mthumb -mslow-flash-data
    gnu arm arm-none-eabi- -mcpu=cortex-a9 -marm
    gnu rv32 riscv64-elf- -march=rv32imac_zicsr -mabi=ilp32
    gnu rv64 riscv64-elf- -march=rv64gc -mabi=lp64d -mcmodel=medany
    gnu xtensa xtensa-esp32s3-elf-
    libraries=-lm
    gnu avr avr- -mmcu=atmega328p
    for cpu in x86_64-linux-gnu aarch64-linux-gnu riscv64-linux-gnu armv7-linux-gnueabihf i386-linux-gnu; do
        clang --target=$cpu $flags -mllvm -enable-global-merge=false $d -c moved.c -o "$out/${cpu%%-*}-$build.o"
    done
    for cpu in arm64 x86_64; do
        # (-O2: its functions start at round addresses, so a switch's table needs the same room before it.)
        xcrun clang -target $cpu-apple-macos13 $flags -O2 -fno-vectorize -fno-unroll-loops $d -c moved.c -o "$out/mac-$cpu-$build.o"
        # (Named alike in both, as a build's are: the linker signs it by its name.)
        xcrun ld -arch $cpu -platform_version macos 13 13 -e _start -syslibroot "$(xcrun --show-sdk-path)" "$out/mac-$cpu-$build.o" -lSystem -o "$tmp/moved"
        cp "$tmp/moved" "$out/mac-$cpu-$build.macho"
    done
done
