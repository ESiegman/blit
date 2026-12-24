/* The thermostat's hardware: what app/ calls and board/hal.c does. */
#ifndef HAL_H
#define HAL_H

#include <stdbool.h>
#include <stddef.h>
#include <stdint.h>

#define HAL_PAGE 64
#define HAL_SENSOR 0x44

typedef enum { HAL_OK, HAL_BUSY, HAL_NAK } hal_status;

struct hal_reading {
    int16_t centi_c;
    uint16_t permille;
    bool valid;
};

uint32_t hal_ticks(void);
void hal_led(uint8_t led, bool on);
void hal_heater(unsigned percent);
hal_status hal_i2c_write(uint8_t address, const uint8_t* data, size_t length);
hal_status hal_i2c_read(uint8_t address, uint8_t* data, size_t length);
hal_status hal_sensor_read(struct hal_reading* out);
/* (An EEPROM's page: some milliseconds.) */
hal_status hal_page_write(uint16_t page, const uint8_t data[HAL_PAGE]);
/* (The logic has its own on a PC.) */
void hal_delay_ms(uint32_t ms);
/* (It is called from an interrupt.) */
void hal_on_button(void (*pressed)(void* user), void* user);

#endif
