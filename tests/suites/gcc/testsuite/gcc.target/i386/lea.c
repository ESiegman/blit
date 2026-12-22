/* { dg-do compile { target { ! ia32 } } } */
/* { dg-options "-O2" } */

int
add3 (int a)
{
  return a + 3;
}

/* { dg-final { scan-assembler "addl\[ \\t\]+\\$3, %edi" } } */
