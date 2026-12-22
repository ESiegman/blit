/* { dg-do compile } */
/* { dg-options "-O2 -fdump-tree-optimized" } */

int
f (int a)
{
  return (a * 4) / 4;
}

/* { dg-final { scan-tree-dump "return a_1\\(D\\) \\+ 1;" "optimized" } } */
/* { dg-final { scan-tree-dump-times "return" 2 "optimized" } } */
/* { dg-final { scan-tree-dump-not "a_\[0-9\]+\\(D\\)" "optimized" } } */
