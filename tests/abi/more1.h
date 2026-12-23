struct Pad { char a; int b; };
struct Tail { int n; };
struct Gone { int a; int b; };
struct Ty { int a; float b; };
struct Inner { int q; };
struct Outer { struct Inner in; int z; };
struct Bits { unsigned a:3; unsigned b:5; };
union U { int i; char c; };
struct Opaque;
enum E { A, B };
typedef int handle_t2;
typedef int (*cb)(int);
int pad(struct Pad*); int tail(struct Tail*); int gone(struct Gone*); int ty(struct Ty*); int outer(struct Outer*); int bits(struct Bits*);
int un(union U*); enum E en(void); void ret(void); int same(handle_t2); int cbf(cb); int drop(int a, int b); int add(int a); const char* cst(char*);
int opq(struct Opaque*); int va(const char*, int); unsigned sgn(int);
extern int arr[4]; extern int gonevar;
static inline int foo(void){return 0;}
