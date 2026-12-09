// A program for the debugging tests: a linked list to show as a graph, and
// a ring buffer for a view a script gives its type.
#include <stdio.h>

struct node {
    int value;
    struct node* next;
    struct node* prev;
};

struct ring {
    int data[4];
    int head;
    int count;
};

int main(void)
{
    struct node c = {3, 0, 0}, b = {2, &c, 0}, a = {1, &b, 0};
    b.prev = &a, c.prev = &b;
    struct node* list = &a;
    struct ring r = {{10, 20, 30, 40}, 2, 3};
    printf("%d %d\n", list->next->value, r.data[r.head]);
    return 0;
}
