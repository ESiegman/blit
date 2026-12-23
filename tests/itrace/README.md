# What the instruction trace tests run and decode

`tests/itrace_test.cpp` decodes the recordings in `recorded.txt` (and
Arm's, in the test itself); `tests/drive/itrace.py` has an emulated board
"record" them and blit read them from it.

| File | What it is |
|---|---|
| `work.c` | the program: calls through a table, a recursion, a loop, a switch, a call into a handler and back |
| `arm.s`, `rv.s` | `work.c` compiled, so that its addresses are the recordings' whatever compiler a machine has; `@DIR@` stands for the folder of `work.c` |
| `unit.c`, `recorded.S` | a stand-in for a chip's trace unit: registers in RAM that blit sets up, and a buffer that is filled with `recorded.bin` when they say so |
| `make.py`, `recorded.txt` | the recordings, and what QEMU says ran, which they must decode to |

The recordings are not made by blit: `make.py` writes the Micro Trace
Buffer's packets from QEMU's log of the instructions run, as Arm's
description of them says (DDI 0486B), and RISC-V's with the encoder model
of the specification (github.com/riscv-non-isa/riscv-trace-spec,
`referenceFlow`), then laid out as Espressif's chips do too.

Only when `work.c` changes, all of it is made again, in this folder (with GCC,
QEMU, and a copy of the specification, whose encoder is built with
`make` in `referenceFlow`):

```bash
flags="-g1 -O1 -fno-inline -ffreestanding -fno-asynchronous-unwind-tables -fdebug-prefix-map=$PWD=@DIR@ -S work.c"
arm-none-eabi-gcc -mcpu=cortex-m3 -mthumb $flags -o arm.s
riscv64-unknown-elf-gcc -march=rv32imac_zicsr -mabi=ilp32 -mcmodel=medany $flags -o rv.s
: > recorded.bin
none="-g -O0 -nostdlib -DAT=0 -DWRAPPED=0"
arm-none-eabi-gcc -mcpu=cortex-m3 -mthumb $none -T ../boards/cm.ld -o arm.elf arm.s unit.c recorded.S
riscv64-unknown-elf-gcc -march=rv32imac_zicsr -mabi=ilp32 -mcmodel=medany $none -T ../faults/sifive_e.ld -o rv.elf rv.s unit.c recorded.S
python3 make.py arm.elf rv.elf ~/riscv-trace-spec > recorded.txt
rm recorded.bin arm.elf rv.elf
```

The ETMv4 recordings in `tests/itrace_test.cpp` are cut from Arm's OpenCSD
(github.com/Linaro/OpenCSD, BSD 3-clause; each says from which of its test
snapshots), and what they must decode to is what its own decoder says.
