/* Generated automatically by the program `genoutput'
   from the machine description file `md'.  */

/* ../../gcc/config/riscv/riscv.md:23 */
static const char *
output_2 (rtx *operands ATTRIBUTE_UNUSED, rtx_insn *insn ATTRIBUTE_UNUSED)
{
  /* The immediate has an instruction of its own.  */
  return which_alternative == 0 ? "addw\t%0,%1,%2" : "addiw\t%0,%1,%2";
}

const struct insn_data_d insn_data[] =
{
  /* ../../gcc/config/riscv/riscv.md:15 */
  {
    "addsf3",
    { .single = "fadd.s\t%0,%1,%2" },
  },
  /* ../../gcc/config/riscv/riscv.md:15 */
  {
    "adddf3",
    { .single = "fadd.d\t%0,%1,%2" },
  },
  /* ../../gcc/config/riscv/riscv.md:23 */
  {
    "*addsi3_extended",
    { .function = output_2 },
  },
};
