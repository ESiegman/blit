/* Firmware with an RTOS, and Linux's way of saying it. */
#include "uart.h"

struct ring {
    spinlock_t lock;
    int head; /* protected by lock */
    int size;
};

/**
 * ring_put - add one
 * @r: the ring; must not be NULL
 * @size: must be a power of two
 *
 * Context: Process context. May sleep.
 * Return: 0, or a negative errno on failure.
 */
int ring_put(struct ring *r, int size);

static void ring_step(struct ring *r) __must_hold(&r->lock)
{
    r->head++;
}

/* Must be called with interrupts disabled. */
static void uart_kick(void) {}

int ring_put(struct ring *r, int size)
{
    spin_lock(&r->lock);
    if (size > r->size)
        goto out;
    ring_step(r);
out:
    spin_unlock(&r->lock);
    ring_step(r); // BROKEN lock: ring_step() needs r.lock held, and it isn't here
    return 0;
}

static struct ring rx;

static void on_byte(void)
{
    ring_put(&rx, 16); // BROKEN thread: ring_put() must not be called from an interrupt, and this runs in an interrupt (by its name an interrupt's handler; UART0_IRQHandler > on_byte)
}
void UART0_IRQHandler(void) { on_byte(); uart_kick(); }

static void task(void *arg)
{
    uart_kick(); // BROKEN lock: uart_kick() needs interrupts off, and they are on here
    taskENTER_CRITICAL();
    uart_kick();
    taskEXIT_CRITICAL();
    ring_put(&rx, 12); // BROKEN condition: ring_put() asks for size > 0 && (size & (size - 1)) == 0, and size is 12 here
    ring_put(NULL, 16); // BROKEN condition: ring_put() asks for r != nullptr, and r is NULL here
}

int main(void)
{
    xTaskCreate(task, "uart", 256, NULL, 1, NULL);
    return ring_put(&rx, 32);
}
