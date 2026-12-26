// A program for the debugging tests: a list longer than a graph of its
// links draws.
#include <stdio.h>

struct node {
    int value;
    struct node* next;
};

int main(void)
{
    static struct node all[70];
    for (int i = 0; i < 70; ++i) all[i].value = i, all[i].next = i < 69 ? &all[i + 1] : 0;
    struct node* list = all;
    printf("%d\n", list->next->value);
    return 0;
}
