/* A board of this machine's: a pseudo-terminal for its serial port, whose
 * name it says, and the hardware layer, which says on stderr what it is
 * asked. It ends when its stdin does. */
#ifndef _GNU_SOURCE
#define _GNU_SOURCE
#endif
#include <fcntl.h>
#include <poll.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include <termios.h>
#include <unistd.h>

#include "blit_board.h"
#include "kinds.h"

static int port;

void board_init(void) { fprintf(stderr, "init\n"); }
void pin_mode(uint8_t pin, enum pin_mode mode) { fprintf(stderr, "pin %d %d\n", pin, (int)mode); }
void port_write(PORT_TypeDef* p, uint16_t bits) { fprintf(stderr, "port %lx %x\n", (unsigned long)(uintptr_t)p, bits); }
uint16_t adc_read(uint8_t channel) { return (uint16_t)(65000 + channel); }
bus_status i2c_write(uint8_t address, const uint8_t* data, size_t length) {
    size_t i;
    fprintf(stderr, "write %d %s", address, data ? "" : "null");
    for (i = 0; i < length; ++i) fprintf(stderr, "%d ", data[i]);
    fprintf(stderr, "\n");
    return address == 0x48 ? BUS_OK : BUS_NAK;
}
bus_status i2c_read(uint8_t address, uint8_t* data, size_t length) {
    size_t i;
    (void)address;
    for (i = 0; i < length; ++i) data[i] = (uint8_t)(i * i);
    return BUS_NAK;
}
int spi_transfer(uint8_t* data, size_t length) {
    size_t i;
    for (i = 0; i < length; ++i) data[i] = (uint8_t)(data[i] * 10);
    return -3;
}
bool imu_read(imu_sample* sample) {
    sample->axis[0] = -32768, sample->axis[1] = 0, sample->axis[2] = 7;
    sample->temperature = 21.25f;
    sample->version.major = 2, sample->version.minor = 9;
    return true;
}
float scale(imu_sample sample, double by) { return (float)(sample.temperature * by); }
void log_line(const char* text) { fprintf(stderr, "log %s\n", text ? text : "null"); }
const char* board_name(void) { return "a board \xC2\xB5"; }
struct timer* timer_open(int which) { return (struct timer*)(uintptr_t)(0x40000000 + which); }
long timer_count(const struct timer* t) { return t ? -(long)(uintptr_t)t : 0; }
void levels(const int16_t* values, unsigned count) { fprintf(stderr, "levels %d of %u\n", values[0], count); }
void mac(uint8_t out[6]) { memcpy(out, "\x02\x00\x00\x00\x00\x2a", 6); }

static int get(void) {
    unsigned char c;
    return read(port, &c, 1) == 1 ? c : -1;
}
static void put(uint8_t c) {
    while (write(port, &c, 1) != 1) usleep(100);
}

int main(void) {
    struct termios raw;
    int slave;
    port = posix_openpt(O_RDWR | O_NOCTTY);
    if (port < 0 || grantpt(port) || unlockpt(port)) return 1;
    slave = open(ptsname(port), O_RDWR | O_NOCTTY); /* (held, so that it lasts) */
    tcgetattr(slave, &raw), cfmakeraw(&raw), tcsetattr(slave, TCSANOW, &raw);
    fcntl(port, F_SETFL, O_NONBLOCK);
    printf("%s\n", ptsname(port));
    fflush(stdout);
    blit_board_serial(get, put);
    for (;;) {
        struct pollfd p[2] = {{port, POLLIN, 0}, {0, POLLIN, 0}};
        blit_board_serve();
        poll(p, 2, 1);
        if (p[1].revents & (POLLHUP | POLLIN)) return 0;
    }
}
