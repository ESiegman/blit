/* The smaller root of x*x - b*x + 1 = 0 as it is taught: for a large b,
 * b and the root of the discriminant are nearly the same, and cancel. */
#include <math.h>
#include <stdio.h>

static double small_root(double b) {
    double root = sqrt(b * b - 4.0);
    double twice = b - root;
    return twice / 2.0;
}

int main(void) {
    double sum = 0;
    for (int i = 1; i <= 8; ++i) sum += 1.0 / i;
    printf("%.10f\n", sum);
    for (double b = 1e5; b < 1e9; b *= 10) {
        double r = small_root(b);
        printf("%.10e\n", r);
    }
    return 0;
}
