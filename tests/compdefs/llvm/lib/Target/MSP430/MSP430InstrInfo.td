// MSP430's instructions.
class IForm<string asm, int size> : Instruction {
  let Namespace = "MSP430";
  let AsmString = asm;
  let Size = size;
}

multiclass Arith<string asmstring> {
  def 8rr  : IForm<asmstring # ".b\t$rs, $rd", 2>;
  def 16rr : IForm<asmstring # "\t$rs, $rd", 2>;
}

defm ADD : Arith<"add">;
defm XOR : Arith<"xor">;

def RET : IForm<"ret", 2>;
