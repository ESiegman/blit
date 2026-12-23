#include "more.h"
int pad(struct Pad*p){return p->b;} int tail(struct Tail*p){return p->n;} int gone(struct Gone*p){return p->b;} int ty(struct Ty*p){return p->a;} int outer(struct Outer*p){return p->z;} int bits(struct Bits*p){return p->a;}
int un(union U*p){return p->i;} enum E en(void){return A;} int same(handle_t2 h){return h;} int cbf(cb c){return c!=0;}
struct Opaque{int a;}; int opq(struct Opaque*p){return p->a;}
void ret(void){} int drop(int a,int b){return a+b;} int add(int a){return a;} const char*cst(char*p){return p;} int va(const char*c,int d){return d;} unsigned sgn(int a){return a;} int arr[4]={1}; int gonevar=2;
