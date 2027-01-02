// A program built twice (make.sh): the second time (-DNOW) with the functions
// other_ edited so that they keep their sizes, and with a function, a string, a table and a
// variable put in the middle of it, so that all after them moves. What is
// named moved_ is the same in both, however it refers to what moved.
#define KEEP __attribute__((noinline, used))

#ifdef __APPLE__  // (another library's, through the loader)
int puts(const char *), getpid(void), putchar(int);
#endif

int counter = 3;
static volatile int calls;
int total;

typedef int step(int);
KEEP static int twice(int x) { return calls++, x * 2; }
KEEP static int thrice(int x) { return calls--, x * 3; }
KEEP void say(const char *s) {
    while (*s) calls += *s++;
}

#ifdef NOW
int fresh_table[7] = {1, 2, 3, 4, 5, 6, 7};
int fresh_count;
KEEP int fresh(int x) {
    say("a string that is new");
    for (int i = 0; i < 7; ++i) fresh_count += fresh_table[i] * x;
    return fresh_count;
}
#ifdef __APPLE__
KEEP int fresh_import(void) { return getpid(); }
int (*const fresh_imports[])(void) = {getpid};
#endif
#endif

int samples[40] = {5, 4, 3, 2, 1};
int buffer[16];
step *const steps[] = {twice, thrice, twice};
const char *const names[] = {"zero", "one", "two"};
struct trio { int a, b, c; };

#ifdef NOW
KEEP int other_number(int x) { return x * 5 + 0x31; }
KEEP int other_call(int x) { return thrice(x) + 1; }
KEEP int other_field(const struct trio *t) { return counter + t->c; }
KEEP void other_string(void) { say("that one"); }
step *const other_steps[] = {thrice, thrice};
#else
KEEP int other_number(int x) { return x * 5 + 0x23; }
KEEP int other_call(int x) { return twice(x) + 1; }
KEEP int other_field(const struct trio *t) { return counter + t->b; }
KEEP void other_string(void) { say("this one"); }
step *const other_steps[] = {twice, thrice};
#endif

KEEP int moved_calls(int x) { return twice(x) + thrice(counter); }
KEEP void moved_string(void) { say("only moved"), say("and again"); }
KEEP int moved_pointer(int i) { return steps[i % 3](i); }
KEEP const char *moved_name(int i) { return names[i % 3]; }
KEEP double moved_double(double x) { return x * 1.2345678901 + 2.5; }
KEEP void moved_end(void) {
    for (int *p = samples; p != samples + 40; ++p) total += *p;
    for (int i = 0; i < 16; ++i) buffer[i] = total;
}
KEEP int moved_switch(int x) {
    switch (x) {
        case 0: return twice(x) + 7;
        case 1: say("first"); return 3;
        case 2: return counter;
        case 3: say("third"); break;
        case 4: return thrice(total);
        case 5: counter = 9; break;
        case 6: return samples[x] * 11;
        case 7: say("last"); return 1;
        default: break;
    }
    return total;
}

#ifdef __APPLE__
KEEP int moved_import(void) { return puts("through the loader") + putchar('.'); }
int (*const moved_imports[])(const char *) = {puts, puts};
#endif

int start(void) {
    int n = moved_calls(1) + moved_pointer(counter) + moved_switch(total) + other_number(2) + other_call(counter) + other_field((const struct trio *)samples) + other_steps[counter & 1](1);
    moved_string(), other_string(), moved_end(), say(moved_name(n));
#ifdef __APPLE__
    n += moved_import() + moved_imports[counter & 1]("");
#endif
#ifdef NOW
    n += fresh(n);
#endif
    return n + (int)moved_double(n);
}
