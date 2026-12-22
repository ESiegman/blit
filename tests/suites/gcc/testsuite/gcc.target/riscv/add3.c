/* { dg-do compile } */
/* { dg-options "-march=rv64gc -mabi=lp64d -O2" } */

int
add3 (int a)
{
  return a + 3;
}

/* { dg-final { scan-assembler-times {\taddi\ta0,a0,3} 1 } } */
/* { dg-final { scan-assembler-not "\taddiw\t" } } */
/* { dg-final { scan-assembler "\\mret\\M" } } */
