/* { dg-do compile } */
/* { dg-options "-Wall -Wextra" } */

int f (int a, int unused) /* { dg-warning "unused variable" } */
{
  return a + b; /* { dg-error "'b' undeclared" "undeclared b" } */
}

int g (void)
{
  int x;
  return x;
} /* { dg-warning "is used uninitialized" "" { target *-*-* } .-1 } */

int h (int a)
{
  /* { dg-warning "suggest parentheses" "" { target *-*-* } .+1 } */
  return a & 1 == 0;
}
