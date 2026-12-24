/* A thermostat: the sensor read, the heater set, a page of the log written
 * now and then. Its argument: how many times round (none: for ever). */
#include <stdio.h>
#include <stdlib.h>
#include <time.h>

#include "control.h"

void hal_delay_ms(uint32_t ms) {
    const struct timespec t = {(time_t)(ms / 1000), (long)(ms % 1000) * 1000000};
    nanosleep(&t, 0);
}

int main(int argc, char** argv) {
    static const uint8_t kId[] = {0xF0, 0x32};
    const int rounds = argc > 1 ? atoi(argv[1]) : -1;
    struct control c = {2150, 0};
    uint8_t id[4] = {0}, page[HAL_PAGE] = {0};
    int i;
    if (hal_i2c_write(HAL_SENSOR, kId, sizeof kId) != HAL_OK || hal_i2c_read(HAL_SENSOR, id, sizeof id) != HAL_OK) {
        printf("no sensor\n");
        return 1;
    }
    printf("sensor %02x%02x%02x%02x\n", id[0], id[1], id[2], id[3]);
    for (i = 0; rounds < 0 || i < rounds; ++i) {
        struct hal_reading r = {0, 0, false};
        const hal_status s = hal_sensor_read(&r);
        if (s != HAL_OK) printf("the sensor is busy\n");
        hal_heater(control_step(&c, &r));
        hal_led(1, c.heater > 0);
        printf("%d.%02d C, heater %u%%\n", r.centi_c / 100, r.centi_c % 100, c.heater);
        fflush(stdout);
        page[i % HAL_PAGE] = (uint8_t)c.heater;
        if (i % 4 == 3 && hal_page_write((uint16_t)(i / HAL_PAGE), page) != HAL_OK) printf("the log is full\n");
        hal_delay_ms(20);
    }
    printf("done\n");
    return 0;
}
