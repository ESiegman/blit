// The instruction sets custom instructions are described in
// (custominsn.hpp): data, in the form a project's own "sets" have. Another
// set is another entry, here or in the project's .blit/instructions.json.
//
//   machine     the ELF's e_machine
//   unit        the bits it is read in, each in the machine's byte order
//   first       the unit first in memory: the instruction's "high" bits, or its "low"
//   lengths     a first unit like this: so many bits (the first that fits)
//   registers   each file's names, by number; "also" others ("x#": x0, x1, ...)
//   fields      operands' usual names; "out" one that is written
//   directives  by its length, what the assembler is given
//   room        what the set leaves for custom instructions
//   defined     what its compilers define
#include "custominsn.hpp"

namespace blit {

const char* const kInsnSets = R"json({
"sets": [
{ "id": "riscv", "title": "RISC-V", "machine": 243,
  "unit": 16, "first": "low",
  "lengths": [["---------0111111", 64], ["----------011111", 48], ["--------------11", 32], ["----------------", 16]],
  "registers": {
    "x": { "names": "zero ra sp gp tp t0 t1 t2 s0 s1 a0 a1 a2 a3 a4 a5 a6 a7 s2 s3 s4 s5 s6 s7 s8 s9 s10 s11 t3 t4 t5 t6", "also": { "x#": 0, "fp": 8 } },
    "f": { "names": "ft0 ft1 ft2 ft3 ft4 ft5 ft6 ft7 fs0 fs1 fa0 fa1 fa2 fa3 fa4 fa5 fa6 fa7 fs2 fs3 fs4 fs5 fs6 fs7 fs8 fs9 fs10 fs11 ft8 ft9 ft10 ft11", "also": { "f#": 0 }, "type": "float", "constraint": "f" },
    "xc": { "names": "s0 s1 a0 a1 a2 a3 a4 a5", "constraint": "cr" } },
  "fields": { "rd": "x out", "rs1": "x", "rs2": "x", "rs3": "x", "frd": "f out", "frs1": "f", "frs2": "f", "frs3": "f" },
  "directives": { "16": ".insn 2, {value}", "32": ".insn 4, {value}", "48": ".insn 6, {value}", "64": ".insn 8, {value}" },
  "room": { "custom-0": "------------------------- 0001011", "custom-1": "------------------------- 0101011", "custom-2": "------------------------- 1011011", "custom-3": "------------------------- 1111011" },
  "defined": "__riscv" },

{ "id": "thumb", "title": "Arm Thumb", "machine": 40,
  "unit": 16, "first": "high",
  "lengths": [["11101-----------", 32], ["1111------------", 32], ["----------------", 16]],
  "registers": {
    "r": { "names": "r0 r1 r2 r3 r4 r5 r6 r7 r8 r9 r10 r11 r12 sp lr pc", "also": { "r#": 0, "ip": 12, "fp": 11, "sl": 10 } },
    "s": { "names": "s0 s1 s2 s3 s4 s5 s6 s7 s8 s9 s10 s11 s12 s13 s14 s15 s16 s17 s18 s19 s20 s21 s22 s23 s24 s25 s26 s27 s28 s29 s30 s31", "type": "float", "constraint": "t" } },
  "fields": { "rd": "r out", "rn": "r", "rm": "r", "ra": "r" },
  "directives": { "16": ".inst.n {value}", "32": ".inst.w {value}" },
  "room": { "the coprocessors 0 to 7 that Armv8-M's Custom Datapath Extension uses": "111-11---------- ----0-----------" },
  "defined": "__thumb__" },

{ "id": "openrisc", "title": "OpenRISC 1000", "machine": 92,
  "registers": { "r": { "names": "r0 r1 r2 r3 r4 r5 r6 r7 r8 r9 r10 r11 r12 r13 r14 r15 r16 r17 r18 r19 r20 r21 r22 r23 r24 r25 r26 r27 r28 r29 r30 r31" } },
  "fields": { "rd": "r out", "ra": "r", "rb": "r" },
  "directives": { "32": ".long {value}" },
  "room": { "l.cust1 to l.cust4": "0111-- --------------------------", "l.cust5 to l.cust8": "1111-- --------------------------" },
  "defined": "__or1k__" },

{ "id": "mips", "title": "MIPS", "machine": 8,
  "registers": { "r": { "names": "$zero $at $v0 $v1 $a0 $a1 $a2 $a3 $t0 $t1 $t2 $t3 $t4 $t5 $t6 $t7 $s0 $s1 $s2 $s3 $s4 $s5 $s6 $s7 $t8 $t9 $k0 $k1 $gp $sp $fp $ra", "also": { "$#": 0, "$s8": 30 } } },
  "fields": { "rd": "r out", "rs": "r", "rt": "r" },
  "directives": { "32": ".long {value}" },
  "room": { "SPECIAL2's user-defined functions": "011100 -------------------- 01----" },
  "defined": "__mips__" },

{ "id": "nios2", "title": "Nios II", "machine": 113,
  "registers": { "r": { "names": "zero at r2 r3 r4 r5 r6 r7 r8 r9 r10 r11 r12 r13 r14 r15 r16 r17 r18 r19 r20 r21 r22 r23 et bt gp sp fp ea ba ra", "also": { "r#": 0 } } },
  "fields": { "rA": "r", "rB": "r", "rC": "r out" },
  "directives": { "32": ".long {value}" },
  "room": { "custom": "-------------------------- 110010" },
  "defined": "__nios2__" }
]
})json";

}  // namespace blit
