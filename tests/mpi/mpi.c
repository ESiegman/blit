/* A stand-in for an MPI library, for tests/drive/mpiprograms.py: ranks on one
 * machine that meet in a file mapped by them all, started by tests/mpi/mpirun.py.
 * Its mpi.h, and what is only declared here, are made by the test, from what
 * blit's recorder (src/editor/mpirun/blit_mpiwait.c) wraps. */
#include <fcntl.h>
#include <stdatomic.h>
#include <stdlib.h>
#include <sys/mman.h>
#include <unistd.h>

#include "mpi.h"

static struct {
    _Atomic int in, turn;
    double given[64];
} *shared;
static int rank, size, up, over;

int PMPI_Init(int *argc, char ***argv) {
    const int fd = open(getenv("STANDIN_SHARED"), O_RDWR);
    (void)argc, (void)argv;
    rank = atoi(getenv("STANDIN_RANK")), size = atoi(getenv("STANDIN_SIZE"));
    shared = mmap(NULL, sizeof *shared, PROT_READ | PROT_WRITE, MAP_SHARED, fd, 0);
    close(fd);
    up = 1;
    return MPI_SUCCESS;
}
int PMPI_Init_thread(int *argc, char ***argv, int required, int *provided) {
    *provided = required;
    return PMPI_Init(argc, argv);
}
int PMPI_Barrier(MPI_Comm comm) {
    const int turn = atomic_load(&shared->turn);
    (void)comm;
    if (atomic_fetch_add(&shared->in, 1) + 1 == size) {
        atomic_store(&shared->in, 0);
        atomic_fetch_add(&shared->turn, 1);
    } else {
        while (atomic_load(&shared->turn) == turn) usleep(50);
    }
    return MPI_SUCCESS;
}
/* (Of one double, summed.) */
int PMPI_Allreduce(const void *b, void *to, int n, MPI_Datatype t, MPI_Op op, MPI_Comm comm) {
    double sum = 0;
    int i;
    (void)n, (void)t, (void)op;
    shared->given[rank] = *(const double *)b;
    PMPI_Barrier(comm);
    for (i = 0; i < size; ++i) sum += shared->given[i];
    PMPI_Barrier(comm);
    *(double *)to = sum;
    return MPI_SUCCESS;
}
int PMPI_Finalize(void) {
    over = 1;
    return PMPI_Barrier(MPI_COMM_WORLD);
}
int PMPI_Abort(MPI_Comm comm, int code) {
    (void)comm;
    _exit(code);
}
int PMPI_Comm_rank(MPI_Comm comm, int *n) { return (void)comm, *n = rank, MPI_SUCCESS; }
int PMPI_Comm_size(MPI_Comm comm, int *n) { return (void)comm, *n = size, MPI_SUCCESS; }
int PMPI_Comm_test_inter(MPI_Comm comm, int *is) { return (void)comm, *is = 0, MPI_SUCCESS; }
int PMPI_Initialized(int *is) { return *is = up, MPI_SUCCESS; }
int PMPI_Finalized(int *is) { return *is = over, MPI_SUCCESS; }

int MPI_Init(int *argc, char ***argv) { return PMPI_Init(argc, argv); }
int MPI_Init_thread(int *argc, char ***argv, int required, int *provided) { return PMPI_Init_thread(argc, argv, required, provided); }
int MPI_Barrier(MPI_Comm comm) { return PMPI_Barrier(comm); }
int MPI_Allreduce(const void *b, void *to, int n, MPI_Datatype t, MPI_Op op, MPI_Comm comm) { return PMPI_Allreduce(b, to, n, t, op, comm); }
int MPI_Finalize(void) { return PMPI_Finalize(); }
int MPI_Abort(MPI_Comm comm, int code) { return PMPI_Abort(comm, code); }
int MPI_Comm_rank(MPI_Comm comm, int *n) { return PMPI_Comm_rank(comm, n); }
int MPI_Comm_size(MPI_Comm comm, int *n) { return PMPI_Comm_size(comm, n); }
