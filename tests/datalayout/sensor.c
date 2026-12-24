#include "sensor.h"

#define SENSORS 4096

static struct sensor sensors[SENSORS];
static const struct sensor none = {0, 1.0, 'n', 0, "none", 0};

void poll_all(void) {
    for (int i = 0; i < SENSORS; i++) {
        sensors[i].last = read_sensor(sensors[i].id);
        sensors[i].sum += sensors[i].last;
    }
}

double scaled(void) {
    double all = none.scale;
    for (int i = 0; i < SENSORS; i++) {
        const struct sensor *s = &sensors[i];
        all += s->sum * s->scale;
    }
    return all;
}
