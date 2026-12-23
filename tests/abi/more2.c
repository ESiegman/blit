#include "more.h"
int pad(struct Pad*p){return p->b;} int tail(struct Tail*p){return p->n;} int gone(struct Gone*p){return p->b;} int ty(struct Ty*p){return p->a;} int outer(struct Outer*p){return p->z;} int bits(struct Bits*p){return p->a;}
int un(union U*p){return p->i;} enum E en(void){return A;} int same(handle_t2 h){return h;} int cbf(cb c){return c!=0;}
struct Opaque{int a,more;}; int opq(struct Opaque*p){return p->a;}
int ret(void){return 0;} int drop(int a){return a;} int add(int a,int b){return a+b;} const char*cst(const char*p){return p;} int va(const char*c,...){return 0;} int sgn(unsigned a){return a;} int arr[8]={1}; int newvar=1;
