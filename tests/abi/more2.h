struct Pad { char a; char extra; int b; };
struct Tail { int n; int more; };
struct Gone { int b; };
struct Ty { int a; int b; };
struct Inner { long q; };
struct Outer { struct Inner in; int z; };
struct Bits { unsigned a:4; unsigned b:4; };
union U { int i; char c; double d; };
struct Opaque;
enum E { A, B, C };
typedef unsigned handle_t2;
typedef int (*cb)(int,int);
int pad(struct Pad*); int tail(struct Tail*); int gone(struct Gone*); int ty(struct Ty*); int outer(struct Outer*); int bits(struct Bits*);
int un(union U*); enum E en(void); int ret(void); int same(handle_t2); int cbf(cb); int drop(int a); int add(int a, int b); const char* cst(const char*);
int opq(struct Opaque*); int va(const char*, ...); int sgn(unsigned);
extern int arr[8];
static inline int foo(void){return 0;}
