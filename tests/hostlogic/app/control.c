#include "control.h"

#define GAIN 4

unsigned control_step(struct control* c, const struct hal_reading* r) {
    int percent = (c->wanted - r->centi_c) / GAIN;
    if (!r->valid || percent < 0) percent = 0;
    if (percent > 100) percent = 100;
    c->heater = (unsigned)percent;
    return c->heater;
}
