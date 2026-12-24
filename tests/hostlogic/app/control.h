#ifndef CONTROL_H
#define CONTROL_H

#include "hal.h"

struct control {
    int16_t wanted;  /* hundredths of a degree */
    unsigned heater; /* percent */
};

/* How much to heat for a reading. */
unsigned control_step(struct control* c, const struct hal_reading* r);

#endif
