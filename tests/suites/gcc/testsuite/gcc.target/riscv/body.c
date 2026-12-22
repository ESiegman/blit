/* { dg-do compile } */
/* { dg-options "-march=rv64gc -mabi=lp64d -O2" } */
/* { dg-final { check-function-bodies "**" "" } } */

/*
** twice:
**	slli	a0,a0,1
**	ret
*/
long
twice (long a)
{
  return a * 2;
}

/*
** four:
**	slli	a0,a0,3
**	ret
*/
long
four (long a)
{
  return a * 4;
}
