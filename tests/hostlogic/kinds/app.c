/* Each kind of argument and answer there is, from the logic's side. */
#include <stdio.h>
#include "kinds.h"

int main(int argc, char** argv) {
    static const int16_t many[70000];
    static const uint8_t kSent[] = {0, 1, 0, 255};
    const int16_t kLevels[] = {-5, 0, 32767};
    uint8_t in[5] = {9, 9, 9, 9, 9}, both[3] = {1, 2, 3}, address[6];
    imu_sample s;
    struct timer* t;
    (void)argv;
    board_init();
    pin_mode(13, PIN_OUTPUT);
    port_write(PORTA, 0xA5A5);
    printf("adc %u\n", adc_read(3));
    printf("write %d", i2c_write(0x48, kSent, sizeof kSent));
    printf(" %d", i2c_write(0x10, 0, 0));
    printf(", read %d", i2c_read(0x48, in, sizeof in));
    printf(" %d %d %d %d %d\n", in[0], in[1], in[2], in[3], in[4]);
    printf("transfer %d", spi_transfer(both, 3));
    printf(" %d %d %d\n", both[0], both[1], both[2]);
    printf("imu %d", imu_read(&s));
    printf(" %d %d %d %.2f %d.%d\n", s.axis[0], s.axis[1], s.axis[2], (double)s.temperature, s.version.major, s.version.minor);
    printf("scale %.3f\n", (double)scale(s, -0.5));
    log_line("a \"line\"\n");
    log_line(0);
    printf("name %s\n", board_name());
    t = timer_open(-2);
    printf("timer %ld %ld\n", timer_count(t), timer_count(0));
    levels(kLevels, 3);
    mac(address);
    printf("mac %02x %02x\n", address[0], address[5]);
    if (argc > 1) levels(many, 70000);
    return 0;
}
