/* Generated automatically by the program `genemit'
   from the machine description file `md'.  */

/* ../../gcc/config/riscv/riscv.md:15 */
rtx
gen_addsf3 (const rtx operand0, const rtx operand1, const rtx operand2)
{
  return gen_rtx_SET (operand0, gen_rtx_PLUS (SFmode, operand1, operand2));
}

/* ../../gcc/config/riscv/riscv.md:15 */
rtx
gen_adddf3 (const rtx operand0, const rtx operand1, const rtx operand2)
{
  return gen_rtx_SET (operand0, gen_rtx_PLUS (DFmode, operand1, operand2));
}

/* ../../gcc/config/riscv/riscv.md:35 */
rtx_insn *
gen_split_1 (rtx_insn *curr_insn ATTRIBUTE_UNUSED, rtx *operands ATTRIBUTE_UNUSED)
{
  start_sequence ();
  return end_sequence ();
}
