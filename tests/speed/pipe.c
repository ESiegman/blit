/* The same in C: a queue between two tasks, its struct with only a typedef's
   name, and a counter for each OpenMP thread. */
typedef struct {
    volatile unsigned written;
    volatile unsigned taken;
    unsigned char data[56];
    const char *name;
} pipe_t;

struct tally {
    int n;
    long sum[4];
};

int omp_get_thread_num(void);
int pthread_create(void *thread, const void *how, void *(*run)(void *), void *with);

static void *writer(void *arg) {
    pipe_t *p = arg;
    for (;;) {
        p->data[p->written % 56] = 1;
        p->written++;
    }
    return 0;
}
static void *reader(void *arg) {
    unsigned char last = 0;
    for (;;) {
        last += ((pipe_t *)arg)->data[((pipe_t *)arg)->taken % 56];
        ((pipe_t *)arg)->taken += 1 + (last & 0);
    }
    return 0;
}

void start(pipe_t *p) {
    long a, b;
    pthread_create(&a, 0, writer, p);
    pthread_create(&b, 0, reader, p);
}

void add(struct tally *t, const long *x, int n) {
#pragma omp parallel for
    for (int i = 0; i < n; ++i)
        t->sum[omp_get_thread_num()] += x[i];
}
