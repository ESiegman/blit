#!/bin/sh
# Writes tests/rvcore's NAME.trace again, from NAME.s: what blit's teaching
# core is held against is not its own. GCC for RISC-V assembles and links the
# program where that core puts it, and QEMU runs it: a line an instruction,
# its address, its word, and the registers it changed.
#   tests/rvcore/make.sh        (needs riscv64-elf-gcc and qemu-system-riscv32)
set -e
cd "$(dirname "$0")"
work=$(mktemp -d)
trap 'rm -rf "$work"' EXIT
cat > "$work/at.ld" <<'LD'
SECTIONS {
  .start 0 : { *(.start) }
  . = 0x1000; .text : { *(.text) }
  . = 0x4000; .data : { *(.data) *(.rodata) *(.bss) }
}
LD
for name in sum ops; do
    entry=$(grep -oE '^(main|_start):' $name.s | tr -d :)
    # (A machine with nothing but memory: the stack's top set, then the program; returned from, to 0, it stays there.)
    printf '.section .start, "ax"\n j .\n.globl begin\nbegin: lui sp, 0x10\n j %s\n' "$entry" > "$work/start.s"
    riscv64-elf-gcc -march=rv32i -mabi=ilp32 -nostdlib -Wl,-e,begin -T "$work/at.ld" -o "$work/$name.elf" "$work/start.s" $name.s
    riscv64-elf-objdump -d "$work/$name.elf" > "$work/$name.dis"
    rm -f "$work/log"
    qemu-system-riscv32 -M none -m 64K -cpu rv32i -accel tcg,one-insn-per-tb=on -nographic -serial none -monitor none \
        -device "loader,file=$work/$name.elf,cpu-num=0" -d nochain,cpu -D "$work/log" 2> /dev/null & pid=$!
    sleep 1
    kill $pid
    wait $pid 2> /dev/null || true
    python3 -I - "$work/log" "$work/$name.dis" > $name.trace <<'PY'
import re, sys
words = {int(m[1], 16): m[2] for m in re.finditer(r"^ *([0-9a-f]+):\t([0-9a-f]{8})", open(sys.argv[2]).read(), re.M)}
states = []
for part in open(sys.argv[1]).read().split(" pc ")[1:5000]:
    regs = dict(re.findall(r"x\d+/(\w+) +([0-9a-f]{8})", part))
    if len(regs) == 32:
        states.append((int(part.split()[0], 16), regs))
    if len(states) > 1 and states[-1][0] == states[-2][0]:
        break  # (it jumps to itself: the end)
for (pc, was), (_, now) in zip(states, states[1:]):
    if pc >= 0x1000 and pc != states[-1][0]:
        print(" ".join(["%04x" % pc, words[pc]] + ["%s=%s" % (r, now[r]) for r in now if now[r] != was[r]]))
PY
done
