// The program tests/binaries' files are made from (make.sh).
extern int help(int);           // help.c, or a library
extern int puts(const char *);  // the system's

const unsigned char kTable[600] = {7, 1, 2, 3};  // read-only
int counter = 42;                                // data
char zeroed[4096];                               // zeroed

__attribute__((noinline)) int add_up(const unsigned char *p, int n) {
    int sum = 0;
    for (int i = 0; i < n; ++i) sum += p[i];
    return sum;
}

__attribute__((weak)) int maybe(void) { return 1; }

static __attribute__((noinline)) int hidden(int v) { return v * 3 + zeroed[v & 15]; }

int start(void) {
    counter += add_up(kTable, 600) + hidden(maybe());
    puts("hello");
    return help(counter);
}
