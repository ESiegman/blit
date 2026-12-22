/* Generated automatically by the program `genemit'
   from the machine description file `md'.  */

/* ../../gcc/config/msp430/msp430.md:5 */
rtx
gen_addqi3 (const rtx operand0, const rtx operand1, const rtx operand2)
{
  return gen_rtx_SET (operand0, gen_rtx_PLUS (QImode, operand1, operand2));
}

/* ../../gcc/config/msp430/msp430.md:5 */
rtx
gen_addhi3 (const rtx operand0, const rtx operand1, const rtx operand2)
{
  return gen_rtx_SET (operand0, gen_rtx_PLUS (HImode, operand1, operand2));
}
