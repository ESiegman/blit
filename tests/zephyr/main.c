#include <zephyr/kernel.h>
#include <zephyr/sys/printk.h>

struct motor {
	int id;
	int speed;
	const char *name;
};

static struct motor left = {1, 40, "left"};

static __noinline int motor_step(struct motor *m, int duty)
{
	volatile int *where = (volatile int *)(m->id == 2 ? 0xfffffff1 : (uintptr_t)&m->speed);

	*where = duty;
	return m->speed;
}

static __noinline int motor_run(struct motor *m, int steps)
{
	int sum = 0;

	for (int i = 0; i < steps; i++) {
		if (i == 3) {
			m->id = 2;
		}
		sum += motor_step(m, 10 * i);
	}
	return sum;
}

static void control(void *a, void *b, void *c)
{
	k_msleep(20);
	printk("sum %d\n", motor_run(&left, 5));
}

static void telemetry(void *a, void *b, void *c)
{
	while (1) {
		k_msleep(1000);
	}
}

K_THREAD_DEFINE(control_id, 1024, control, NULL, NULL, NULL, 5, 0, 0);
K_THREAD_DEFINE(telemetry_id, 1024, telemetry, NULL, NULL, NULL, 7, 0, 0);

int main(void)
{
	printk("motor on %s\n", CONFIG_BOARD);
	return 0;
}
