/* Eight ranks step together, rank 5 of them slower than the rest. */
#include <mpi.h>
#include <stdio.h>
#include <stdlib.h>
#include <unistd.h>

int main(int argc, char **argv) {
    const int steps = argc > 1 ? atoi(argv[1]) : 12;
    int rank, size, step;
    double mine, all = 0;
    MPI_Init(&argc, &argv);
    MPI_Comm_rank(MPI_COMM_WORLD, &rank);
    MPI_Comm_size(MPI_COMM_WORLD, &size);
    printf("%d cells\n", rank == 5 ? 4000 : 1000);
    fflush(stdout);
    for (step = 0; step < steps; ++step) {
        usleep(rank == 5 ? 60000 : 5000);
        mine = rank;
        MPI_Allreduce(&mine, &all, 1, MPI_DOUBLE, MPI_SUM, MPI_COMM_WORLD);
    }
    if (rank == 5) fprintf(stderr, "rank five has too many cells\n");
    printf("sum %g\n", all);
    MPI_Finalize();
    return 0;
}
