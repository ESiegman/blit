/* { dg-do run } */
/* { dg-options "-O2" } */
extern int printf (const char *, ...);
int main (void)
{
  printf ("value %d\n", 41);
  return 0;
}
/* { dg-output "value 42" } */
