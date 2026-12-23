// Zephyr's kernel as a debugger sees it, without its scheduler, for QEMU's
// sifive_e (tests/drive/rtoslive.py): its structures with Zephyr 4's names
// and shapes (include/zephyr/kernel/thread.h, kernel_structs.h, kernel.h),
// and what a running kernel does to them, played by main: of every ten
// milliseconds five are main's, three sensor's (waiting for a message the
// rest of the time) and two idle's, each one's cycles counted
// (CONFIG_SCHED_THREAD_USAGE). Two objects: a message queue and a mutex.
typedef unsigned int u32;
typedef unsigned long long u64;
typedef struct dnode {
    struct dnode *next, *prev;
} sys_dlist_t, sys_dnode_t;
typedef struct {
    sys_dlist_t waitq;
} _wait_q_t;

struct k_cycle_stats {
    u64 total;
};
struct _thread_base {
    sys_dnode_t qnode_dlist;
    _wait_q_t *pended_on;
    unsigned char user_options, thread_state;
    signed char prio;
    unsigned char sched_locked;
    u32 order_key;
    struct k_cycle_stats usage;
};
struct _callee_saved {
    u32 sp, ra, s0, s1;
};
struct _thread_stack_info {
    u32 start, size, delta;
};
struct k_thread {
    struct _thread_base base;
    struct _callee_saved callee_saved;
    void *init_data;
    struct k_thread *next_thread;
    char name[32];
    struct _thread_stack_info stack_info;
};
struct _cpu {
    u32 nested;
    char *irq_stack;
    struct k_thread *current;
    struct k_thread *idle_thread;
};
struct z_kernel {
    struct _cpu cpus[1];
    struct {
        sys_dlist_t runq;
    } ready_q;
    struct k_thread *threads;
};
struct k_msgq {
    _wait_q_t wait_q;
    u32 lock, msg_size, max_msgs;
    char *buffer_start, *buffer_end, *read_ptr, *write_ptr;
    u32 used_msgs;
};
struct k_mutex {
    _wait_q_t wait_q;
    struct k_thread *owner;
    u32 lock_count;
    int owner_orig_prio;
};

extern u32 _estack;
struct z_kernel _kernel;
static u64 curr_tick;
static struct k_thread threads[3];
static u32 stacks[3][64];
static char samples_buffer[4 * 8];
struct k_msgq samples;
static struct k_mutex bus_lock;

enum { PENDING = 2 };
#define MTIME (*(volatile u32 *)0x0200BFF8)  // (the CLINT's, 32768 Hz)

static struct k_thread *thread(int n, const char *name, int prio, u32 used_words) {
    struct k_thread *t = &threads[n];
    for (int i = 0; i < 64; ++i) stacks[n][i] = i < 64 - (int)used_words ? 0xAAAAAAAA : 0x11111111;
    t->stack_info.start = (u32)stacks[n], t->stack_info.size = sizeof stacks[n];
    t->callee_saved.sp = (u32)&stacks[n][64 - used_words / 2];
    t->base.prio = (signed char)prio;
    for (int i = 0; i < 31 && name[i]; ++i) t->name[i] = name[i];
    t->next_thread = _kernel.threads;
    _kernel.threads = t;
    return t;
}

static void run(struct k_thread *t, u32 ms) {
    _kernel.cpus[0].current = t;
    for (u32 i = 0; i < ms; ++i) {
        for (const u32 from = MTIME; MTIME - from < 33;) {
        }
        ++curr_tick;
        t->base.usage.total += 16000;
    }
}

int main(void) {
    struct k_thread *idle = thread(0, "idle", 15, 16);
    struct k_thread *sensor = thread(1, "sensor", 5, 24);
    struct k_thread *app = thread(2, "main", 0, 40);
    _kernel.cpus[0].idle_thread = idle;
    samples.msg_size = 8, samples.max_msgs = 4;
    samples.buffer_start = samples.read_ptr = samples.write_ptr = samples_buffer;
    bus_lock.owner = app, bus_lock.lock_count = 1;
    sensor->base.thread_state = PENDING, sensor->base.pended_on = &samples.wait_q;
    for (;;) {
        run(app, 5);
        samples.used_msgs = 1;
        sensor->base.thread_state = 0, sensor->base.pended_on = 0;
        run(sensor, 3);
        samples.used_msgs = 0;
        sensor->base.thread_state = PENDING, sensor->base.pended_on = &samples.wait_q;
        run(idle, 2);
    }
}

__attribute__((naked, section(".start"))) void _start(void) { __asm volatile("la sp, _estack; j main"); }
