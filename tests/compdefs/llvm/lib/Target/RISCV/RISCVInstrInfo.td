// RISC-V's instructions.
class RVInst<string name, string args> : Instruction {
  let Namespace = "RISCV";
  let AsmString = name # "\t" # args;
  let Size = 4;
}

class ALU_ri<bits<3> funct3, string name> : RVInst<name, "$rd, $rs1, $imm12"> {
  bits<3> Funct3 = funct3;
}

def ADDI : ALU_ri<0b000, "addi">;
def XORI : ALU_ri<0b100, "xori">;

// A vector instruction for each kind of second operand.
multiclass VALU_IV_V_X<bits<6> funct6, string name> {
  let isCommutable = 1 in
  def V : RVInst<name # ".vv", "$vd, $vs2, $vs1$vm"> {
    bits<6> Funct6 = funct6;
  }
  def X : RVInst<name # ".vx", "$vd, $vs2, $rs1$vm"> {
    bits<6> Funct6 = funct6;
  }
}

let Predicates = ["HasVInstructions"] in {
defm VADD_V : VALU_IV_V_X<0b000000, "vadd">;
defm VSUB_V : VALU_IV_V_X<0b000010, "vsub">;
}

foreach i = 0...3 in
  def GPR#i : Register<"x" # i>;
