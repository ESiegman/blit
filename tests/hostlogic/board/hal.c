/* The hardware layer, with a room and a sensor made up in memory. */
#include "hal.h"
#include "board.h"

static int16_t room = 1950;
static unsigned heat;
static uint8_t leds;

uint32_t hal_ticks(void) { return board_ms(); }
void hal_led(uint8_t led, bool on) { leds = (uint8_t)(on ? leds | 1u << led : leds & ~(1u << led)); }
void hal_heater(unsigned percent) { heat = percent; }
hal_status hal_i2c_write(uint8_t address, const uint8_t* data, size_t length) { return address == HAL_SENSOR && length && data[0] == 0xF0 ? HAL_OK : HAL_NAK; }
hal_status hal_i2c_read(uint8_t address, uint8_t* data, size_t length) {
    static const uint8_t kId[] = {0x5A, 0x00, 0x32, 0x10};
    size_t i;
    if (address != HAL_SENSOR) return HAL_NAK;
    for (i = 0; i < length; ++i) data[i] = i < sizeof kId ? kId[i] : 0xFF;
    return HAL_OK;
}
hal_status hal_sensor_read(struct hal_reading* out) {
    room = (int16_t)(room + (int)heat / 2 - 8);
    out->centi_c = room;
    out->permille = 412;
    out->valid = true;
    return HAL_OK;
}
hal_status hal_page_write(uint16_t page, const uint8_t data[HAL_PAGE]) {
    const uint32_t from = board_ms();
    (void)data;
    while (board_ms() - from < 9) {}
    return page < 512 ? HAL_OK : HAL_BUSY;
}
void hal_delay_ms(uint32_t ms) {
    const uint32_t from = board_ms();
    while (board_ms() - from < ms) {}
}
void hal_on_button(void (*pressed)(void* user), void* user) { (void)pressed, (void)user; }
