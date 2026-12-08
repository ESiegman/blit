// A program for the OpenMP test: a parallel region each round in which
// thread 0 does four times the others' work, so the others wait at the
// region's end (spinning, with OMP_WAIT_POLICY=active) and the region is
// plainly imbalanced.
#include <omp.h>
#include <stdlib.h>

__attribute__((noinline)) static double work(long n)
{
    volatile double s = 0;
    for (long i = 0; i < n; ++i)
        s += (double)i * 0.5;
    return s;
}

int main(int argc, char** argv)
{
    const int rounds = argc > 1 ? atoi(argv[1]) : 20;
    double sum = 0;
    for (int r = 0; r < rounds; ++r) {
#pragma omp parallel reduction(+ : sum)
        {
            const int me = omp_get_thread_num();
            sum += work(me == 0 ? 4000000L : 1000000L);
        }
    }
    return sum < 0;
}
