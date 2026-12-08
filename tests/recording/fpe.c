// A program for "Stop at the first NaN" (tests/drive/recording.py): a
// division of zero by zero, which makes a NaN.
#include <stdio.h>

int main(void)
{
    volatile double zero = 0.0;
    double ratio = zero / zero;
    printf("ratio=%f\n", ratio);
    return 0;
}
