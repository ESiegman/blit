/* The orders of a shop: what tests/trace/uftrace records (see its README). */
#include <pthread.h>
#include <stdio.h>
#include <string.h>

static int price_of(const char *item, int count) { return (int)strlen(item) * count; }

static int with_tax(int price) { return price + price / 10; }

static int depth(int n) { return n ? depth(n - 1) : 0; }

int order(const char *item, int count) {
    int p = price_of(item, count);
    return with_tax(p) + depth(2);
}

void *night_shift(void *arg) {
    order("tea", 2);
    return arg;
}

int main(void) {
    pthread_t t;
    order("apple", 3);
    pthread_create(&t, NULL, night_shift, NULL);
    pthread_join(t, NULL);
    puts("closed");
    return order("bread", 1) > 100;
}
