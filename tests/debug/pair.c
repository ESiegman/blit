// A program for the debugging tests: a struct to watch and open.
#include <stdio.h>

struct pair {
    int a;
    int b;
};

int main(void)
{
    struct pair p = {3, 4};
    printf("%d\n", p.a + p.b);
    return 0;
}
