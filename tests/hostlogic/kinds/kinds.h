#ifndef HAL_H
#define HAL_H
#include <stdbool.h>
#include <stddef.h>
#include <stdint.h>
#ifdef __cplusplus
extern "C" {
#endif
#define AXES 3
enum pin_mode { PIN_INPUT, PIN_OUTPUT = 4, PIN_ANALOG };
typedef enum { BUS_OK = 0, BUS_NAK = -1 } bus_status;
typedef struct { int16_t axis[AXES]; float temperature; struct { uint8_t major, minor; } version; } imu_sample;
struct timer;
typedef struct { volatile uint32_t DR, SR; } PORT_TypeDef;
#define PORTA ((PORT_TypeDef*)0x40020000)
typedef void (*tick_fn)(void* user);
struct with_pointer { char* name; };
void board_init(void);
void pin_mode(uint8_t pin, enum pin_mode mode);
void port_write(PORT_TypeDef* port, uint16_t bits);
uint16_t adc_read(uint8_t channel);
bus_status i2c_write(uint8_t address, const uint8_t* data, size_t length);
bus_status i2c_read(uint8_t address, uint8_t* data, size_t length);
int spi_transfer(uint8_t* data, size_t length);
bool imu_read(imu_sample* sample);
float scale(imu_sample sample, double by);
void log_line(const char* text);
const char* board_name(void);
struct timer* timer_open(int which);
long timer_count(const struct timer* t);
void levels(const int16_t* values, unsigned count);
void on_tick(tick_fn f, void* user);
int print(const char* format, ...);
void name_it(struct with_pointer* p);
void mac(uint8_t out[6]);
void raw(uint8_t* where);
static inline int twice(int x) { return 2 * x; }
#ifdef __cplusplus
}
#endif
#endif
