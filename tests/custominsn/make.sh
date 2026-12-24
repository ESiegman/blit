#!/bin/sh
# Makes the programs and dumps beside it, which the tests read:
#   sh make.sh PICORV32.V BLIT_HEADER
# PICORV32.V is YosysHQ/picorv32's; BLIT_HEADER is custom_insn.h as blit
# writes it from instructions.json. Needs GCC for RISC-V and OpenRISC, clang,
# lld and Icarus Verilog.
set -eu
here=$(cd "$(dirname "$0")" && pwd)
core=$(realpath "$1") header=$(realpath "$2")
work=$(mktemp -d)
trap 'rm -rf "$work"' EXIT
cp "$here"/fw.c "$here"/start_riscv.S "$here"/tb.v "$work"/
cp "$header" "$work"/custom_insn.h
cd "$work"
flags="-Os -g -ffreestanding -nostdlib -Wall -Wextra -Werror -ffile-prefix-map=$work=."
riscv64-unknown-elf-gcc -march=rv32i -mabi=ilp32 $flags -Wl,-n -Wl,--no-relax -Wl,--section-start=.init=0 -Wl,-Ttext=0x100 -Wl,-Tdata=0x1000 start_riscv.S fw.c -o riscv.elf
clang --target=thumbv7m-none-eabi $flags -fuse-ld=lld -Wl,-n -Wl,-e,main -Wl,--image-base=0 -Wl,-Ttext=0x8000 fw.c -o thumb.elf
or1k-elf-gcc $flags -Wl,-n -Wl,-e,main -Wl,-Ttext=0x2000 fw.c -o or1k.elf
llvm-objcopy -O binary riscv.elf fw.bin
od -An -v -tx4 -w4 fw.bin | tr -d ' ' > fw.hex
iverilog -g2012 -DRISCV_FORMAL -o tb tb.v "$core"
mkdir -p "$here/runs"
for seed in 1 2 3 4; do vvp tb -fst +seed=$seed +cycles=8000 +dump="$here/runs/seed$seed.fst" >/dev/null; done
for p in riscv thumb or1k; do cat $p.elf > "$here/$p.elf"; done
