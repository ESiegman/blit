#!/bin/sh
# The board's program for both boards, from what blit wrote in board/calls
# (blit_hostlogic_test board): arm.elf and riscv.elf, built with the compilers
# given or Debian's, and picolibc's headers.
set -e
cd "$(dirname "$0")"
out=${1:-.}
flags="-Os -ffreestanding -ffunction-sections -Wall -Wextra -Ihal -Iboard -Iboard/calls -nostartfiles -Wl,--gc-sections,-z,max-page-size=16 -T board/board.ld"
src="board/main.c board/hal.c board/calls/blit_board.c board/calls/blit_board_calls.c"
${ARM_CC:-arm-none-eabi-gcc --specs=picolibc.specs} -mcpu=cortex-m3 -mthumb $flags -Wl,--defsym=FLASH=0,--defsym=RAM=0x20000000,-e,reset $src board/arm.c -o "$out/arm.elf"
${RISCV_CC:-riscv64-unknown-elf-gcc --specs=picolibc.specs} -march=rv32imac_zicsr -mabi=ilp32 $flags -Wl,--defsym=FLASH=0x20400000,--defsym=RAM=0x80000000,-e,start $src board/riscv.c -o "$out/riscv.elf"
