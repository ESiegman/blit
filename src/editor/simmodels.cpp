// What stands for each device of a devicetree in a simulator
// (simboard.hpp), as data, and the reading of its JSON, a project's
// .blit/simboard.json too. The first row that fits a device is the one
// taken, so the narrower come first.
#include <algorithm>
#include <cstdlib>

#include "json.hpp"
#include "simboard.hpp"

namespace blit {

namespace {

// "renode" names are Renode's own types, and "with" and "irq" what their
// constructors and outputs are called (its src/Emulator/Peripherals). The
// stubs' bits are from the chips' reference manuals: what start-up code
// waits for, and what a brown-out leaves in the reset cause.
// (Strings of more than 64 KB are not for every compiler: it is in parts.)
constexpr const char* kProcessors = R"json({ "parts": [
  { "device": ["arm,cortex-m0"], "kind": "processor", "renode": "CPU.CortexM", "with": { "cpuType": "'cortex-m0" } },
  { "device": ["arm,cortex-m0+", "arm,cortex-m0plus"], "kind": "processor", "renode": "CPU.CortexM", "with": { "cpuType": "'cortex-m0+" } },
  { "device": ["arm,cortex-m1"], "kind": "processor", "renode": "CPU.CortexM", "with": { "cpuType": "'cortex-m1" } },
  { "device": ["arm,cortex-m3"], "kind": "processor", "renode": "CPU.CortexM", "with": { "cpuType": "'cortex-m3" } },
  { "device": ["arm,cortex-m4"], "kind": "processor", "renode": "CPU.CortexM", "with": { "cpuType": "'cortex-m4" } },
  { "device": ["arm,cortex-m4f"], "kind": "processor", "renode": "CPU.CortexM", "with": { "cpuType": "'cortex-m4f" } },
  { "device": ["arm,cortex-m7"], "kind": "processor", "renode": "CPU.CortexM", "with": { "cpuType": "'cortex-m7" } },
  { "device": ["arm,cortex-m23"], "kind": "processor", "renode": "CPU.CortexM", "with": { "cpuType": "'cortex-m23" } },
  { "device": ["arm,cortex-m33", "arm,cortex-m33f"], "kind": "processor", "renode": "CPU.CortexM", "with": { "cpuType": "'cortex-m33" } },
  { "device": ["arm,cortex-m55", "arm,cortex-m55f"], "kind": "processor", "renode": "CPU.CortexM", "with": { "cpuType": "'cortex-m55" } },
  { "device": ["arm,cortex-m85", "arm,cortex-m85f"], "kind": "processor", "renode": "CPU.CortexM", "with": { "cpuType": "'cortex-m85" } },
  { "device": ["arm,v*m-nvic"], "kind": "controller", "renode": "IRQControllers.NVIC", "base": "-0x100", "cpu": "nvic",
    "with": { "systickFrequency": "clock" }, "wires": ["-> cpu@0"] },

  { "device": ["litex,vexriscv*", "spinalhdl,vexriscv"], "kind": "processor", "renode": "CPU.VexRiscv", "with": { "cpuType": "isa" } },
  { "device": ["riscv"], "when": { "riscv,isa": "rv64*" }, "kind": "processor", "renode": "CPU.RiscV64", "with": { "cpuType": "isa", "hartId": "$reg|0", "privilegedArchitecture": "PrivilegedArchitecture.Priv1_10" } },
  { "device": ["riscv"], "when": { "riscv,isa-base": "rv64*" }, "kind": "processor", "renode": "CPU.RiscV64", "with": { "cpuType": "isa", "hartId": "$reg|0", "privilegedArchitecture": "PrivilegedArchitecture.Priv1_10" } },
  { "device": ["riscv"], "kind": "processor", "renode": "CPU.RiscV32", "with": { "cpuType": "isa", "hartId": "$reg|0", "privilegedArchitecture": "PrivilegedArchitecture.Priv1_10" } },
  { "device": ["riscv,cpu-intc", "litex,vexriscv-intc0"], "kind": "cpu lines" },
  { "device": ["sifive,plic-1.0.0", "riscv,plic0"], "kind": "controller", "renode": "IRQControllers.PlatformLevelInterruptController",
    "with": { "numberOfSources": "$riscv,ndev<1023|1023", "numberOfContexts": "interrupts" }, "irq": "numbered" },
  { "device": ["sifive,clint0", "riscv,clint0"], "renode": "IRQControllers.CoreLevelInterruptor", "cpu": "timeProvider",
    "with": { "frequency": "$timebase-frequency|clock" }, "irq": "numbered" },
  { "device": ["riscv,machine-timer"], "when": { "size": "8" }, "renode": "IRQControllers.CoreLevelInterruptor", "reg": 1, "base": "-0x4000", "cpu": "timeProvider",
    "with": { "frequency": "clock" }, "wires": ["[0,1] -> cpu@[3,7]"] },

  { "device": ["soc-nv-flash", "cfi-flash", "sifive,maskrom0", "sifive,otp0", "nordic,nrf-uicr", "nordic,nrf-ficr", "st,stm32-nvm-otp", "atmel,sam0-id"], "memory": [0], "keeps": true },
  { "device": ["mmio-sram", "arm,dtcm", "arm,itcm", "st,stm32-ccm", "sifive,dtim0", "sifive,itim0", "sifive,l2lim0", "zephyr,memory-region"], "memory": [0] },
  { "device": ["*"], "when": { "device_type": "memory" }, "memory": [0] },
)json";

constexpr const char* kChips = R"json(
  { "device": ["st,stm32-usart", "st,stm32-uart"], "chip": ["st,stm32f1*", "st,stm32f2*", "st,stm32f4*", "st,stm32l1*"], "kind": "uart", "renode": "UART.STM32_UART", "room": "0x100",
    "with": { "frequency": "clock" }, "irq": "IRQ" },
  { "device": ["st,stm32-lpuart"], "kind": "uart", "renode": "UART.STM32F7_USART", "with": { "frequency": "clock", "lowPowerMode": "true" }, "irq": "IRQ" },
  { "device": ["st,stm32-usart", "st,stm32-uart"], "kind": "uart", "renode": "UART.STM32F7_USART", "with": { "frequency": "clock" }, "irq": "IRQ" },
  { "device": ["st,stm32-gpio"], "chip": ["st,stm32f1*"], "kind": "gpio", "pins": 16, "pins to": "st,stm32-exti", "renode": "GPIOPort.STM32F1GPIOPort", "room": "0x400" },
  { "device": ["st,stm32-gpio"], "kind": "gpio", "pins": 16, "pins to": "st,stm32-exti", "renode": "GPIOPort.STM32_GPIOPort", "room": "0x400" },
  { "device": ["st,stm32g0-exti", "st,stm32h7rs-exti"], "kind": "controller", "renode": "IRQControllers.STM32WBA_EXTI", "by port": true, "room": "0x400", "with": { "numberOfOutputLines": "32" }, "irq": "lines" },
  { "device": ["st,stm32-exti"], "chip": ["st,stm32h7*"], "kind": "controller", "renode": "IRQControllers.STM32H7_EXTI", "irq": "lines" },
  { "device": ["st,stm32-exti"], "chip": ["st,stm32wb*", "st,stm32wl*", "st,stm32mp*"] },
  { "device": ["st,stm32-exti"], "kind": "controller", "renode": "IRQControllers.STM32F4_EXTI", "with": { "numberOfOutputLines": "$num-lines|32" }, "irq": "lines" },
  { "device": ["st,stm32-i2c-v1"], "since": "1.17", "kind": "i2c", "renode": "I2C.STM32F1_I2C", "irq": { "event": "EventInterrupt", "error": "ErrorInterrupt", "combined": "EventInterrupt, ErrorInterrupt" } },
  { "device": ["st,stm32-i2c-v1"], "kind": "i2c", "renode": "I2C.STM32F4_I2C", "irq": { "event": "EventInterrupt", "error": "ErrorInterrupt", "combined": "EventInterrupt, ErrorInterrupt" } },
  { "device": ["st,stm32-i2c-v2"], "kind": "i2c", "renode": "I2C.STM32F7_I2C", "irq": { "event": "EventInterrupt", "error": "ErrorInterrupt", "combined": "EventInterrupt, ErrorInterrupt" } },
  { "device": ["st,stm32h7-spi"], "chip": ["st,stm32u5*", "st,stm32wba*"], "kind": "spi", "renode": "SPI.STM32WBA_SPI", "irq": "IRQ" },
  { "device": ["st,stm32h7-spi"], "kind": "spi", "renode": "SPI.STM32H7_SPI", "irq": "IRQ" },
  { "device": ["st,stm32-spi"], "chip": ["st,stm32f1*", "st,stm32f2*", "st,stm32f4*", "st,stm32l0*", "st,stm32l1*"], "since": "1.17", "kind": "spi", "renode": "SPI.STM32SPI", "with": { "series": "STM32Series.F4" }, "irq": "IRQ" },
  { "device": ["st,stm32-spi"], "since": "1.17", "kind": "spi", "renode": "SPI.STM32SPI", "with": { "series": "STM32Series.F7" }, "irq": "IRQ" },
  { "device": ["st,stm32-spi"], "kind": "spi", "renode": "SPI.STM32SPI", "irq": "IRQ" },
  { "device": ["st,stm32-timers"], "since": "1.17", "renode": "Timers.STM32_Timer", "with": { "frequency": "clock", "initialLimit": "0xFFFFFFFF" },
    "irq": { "global": "IRQ", "brk": "BreakInterrupt", "up": "UpdateInterrupt", "trgcom": "TriggerInterrupt", "cc": "CaptureCompareInterrupt",
             "brk_up_trg_com": "BreakInterrupt, UpdateInterrupt, TriggerInterrupt" } },
  { "device": ["st,stm32-timers"], "renode": "Timers.STM32_Timer", "with": { "frequency": "clock", "initialLimit": "0xFFFFFFFF" }, "irq": "IRQ" },
  { "device": ["st,stm32-lptim"], "renode": "Timers.STM32L0_LpTimer", "with": { "frequency": "32768" }, "irq": "IRQ" },
  { "device": ["st,stm32-rtc"], "chip": ["st,stm32f4*", "st,stm32f7*", "st,stm32l4*", "st,stm32h7*", "st,stm32f0*", "st,stm32f3*", "st,stm32l0*"], "renode": "Timers.STM32F4_RTC", "irq": "AlarmIRQ" },
  { "device": ["st,stm32-watchdog"], "renode": "Timers.STM32_IndependentWatchdog", "with": { "frequency": "32000" } },
  { "device": ["st,stm32-crc"], "chip": ["st,stm32f4*"], "renode": "CRC.STM32_CRC", "with": { "series": "STM32Series.F4" } },
  { "device": ["st,stm32-crc"], "renode": "CRC.STM32_CRC", "with": { "series": "STM32Series.F0", "configurablePoly": "true" } },
  { "device": ["st,stm32-rng"], "chip": ["st,stm32f4*", "st,stm32f7*"], "since": "1.17", "renode": "Miscellaneous.STM32_RNG", "with": { "series": "STM32Series.F4" }, "irq": "IRQ" },
  { "device": ["st,stm32-rng"], "chip": ["st,stm32l5*", "st,stm32u*", "st,stm32h5*", "st,stm32wba*", "st,stm32g*", "st,stm32wl*"], "since": "1.17", "renode": "Miscellaneous.STM32_RNG", "with": { "series": "STM32Series.L5" }, "irq": "IRQ" },
  { "device": ["st,stm32-rng"], "since": "1.17", "renode": "Miscellaneous.STM32_RNG", "with": { "series": "STM32Series.L0" }, "irq": "IRQ" },
  { "device": ["st,stm32-rng"], "renode": "Miscellaneous.STM32F4_RNG", "irq": "IRQ" },

  { "device": ["st,stm32*-rcc"], "chip": ["st,stm32f1*", "st,stm32f3*", "st,stm32f0*"],
    "stub": { "ready": ["0x00[1] = 0x00[0]", "0x00[17] = 0x00[16]", "0x00[25] = 0x00[24]", "0x00[27] = 0x00[26]", "0x00[29] = 0x00[28]", "0x04[3:2] = 0x04[1:0]",
                        "0x20[1] = 0x20[0]", "0x24[1] = 0x24[0]", "0x34[1] = 0x34[0]", "0x34[17] = 0x34[16]"],
              "start": { "0x00": "0x83", "0x24": "0x0C000000" }, "brownout": { "0x24": "0x0C000000" } } },
  { "device": ["st,stm32*-rcc"], "chip": ["st,stm32f2*", "st,stm32f4*", "st,stm32f7*"],
    "stub": { "ready": ["0x00[1] = 0x00[0]", "0x00[17] = 0x00[16]", "0x00[25] = 0x00[24]", "0x00[27] = 0x00[26]", "0x00[29] = 0x00[28]", "0x08[3:2] = 0x08[1:0]", "0x70[1] = 0x70[0]", "0x74[1] = 0x74[0]"],
              "start": { "0x00": "0x83", "0x04": "0x24003010", "0x74": "0x0E000000" }, "brownout": { "0x74": "0x06000000" } } },
  { "device": ["st,stm32*-rcc"], "chip": ["st,stm32g4*", "st,stm32l4*", "st,stm32l5*", "st,stm32wb1*", "st,stm32wb3*", "st,stm32wb5*", "st,stm32wl*"],
    "stub": { "ready": ["0x00[1] = 0x00[0]", "0x00[10] = 0x00[8]", "0x00[17] = 0x00[16]", "0x00[25] = 0x00[24]", "0x00[27] = 0x00[26]", "0x00[29] = 0x00[28]", "0x08[3:2] = 0x08[1:0]",
                        "0x08[18:16] = 7", "0x90[1] = 0x90[0]", "0x94[1] = 0x94[0]", "0x94[3] = 0x94[2]", "0x98[1] = 0x98[0]", "0x108[17:16] = 3"],
              "start": { "0x00": "0x63", "0x0C": "0x1000", "0x94": "0x0C000600" }, "brownout": { "0x94": "0x0C000600" } } },
  { "device": ["st,stm32*-rcc"], "chip": ["st,stm32g0*", "st,stm32c0*", "st,stm32u0*"],
    "stub": { "ready": ["0x00[1] = 0x00[0]", "0x00[10] = 0x00[8]", "0x00[17] = 0x00[16]", "0x00[23] = 0x00[22]", "0x00[25] = 0x00[24]", "0x08[5:3] = 0x08[2:0]", "0x5C[1] = 0x5C[0]", "0x60[1] = 0x60[0]"],
              "start": { "0x00": "0x500", "0x0C": "0x1000", "0x60": "0x0C000000" }, "brownout": { "0x60": "0x0C000000" } } },
  { "device": ["st,stm32*-rcc"], "chip": ["st,stm32l0*", "st,stm32l1*"],
    "stub": { "ready": ["0x00[1] = 0x00[0]", "0x00[2] = 0x00[0]", "0x00[4] = 0x00[3]", "0x00[9] = 0x00[8]", "0x00[17] = 0x00[16]", "0x00[25] = 0x00[24]", "0x08[1] = 0x08[0]", "0x08[3:2] = 0x08[1:0]",
                        "0x0C[3:2] = 0x0C[1:0]", "0x34[1] = 0x34[0]", "0x34[9] = 0x34[8]", "0x50[1] = 0x50[0]", "0x50[9] = 0x50[8]"],
              "start": { "0x00": "0x300", "0x50": "0x0C000000" }, "brownout": { "0x34": "0x0C000000", "0x50": "0x0C000000" } } },
  { "device": ["st,stm32*-rcc"], "chip": ["st,stm32h72*", "st,stm32h73*", "st,stm32h74*", "st,stm32h75*", "st,stm32h7a*", "st,stm32h7b*"],
    "stub": { "ready": ["0x00[2] = 0x00[0]", "0x00[5] = 1", "0x00[8] = 0x00[7]", "0x00[13] = 0x00[12]", "0x00[14] = 1", "0x00[15] = 1", "0x00[17] = 0x00[16]", "0x00[25] = 0x00[24]",
                        "0x00[27] = 0x00[26]", "0x00[29] = 0x00[28]", "0x10[5:3] = 0x10[2:0]", "0x70[1] = 0x70[0]", "0x74[1] = 0x74[0]"],
              "start": { "0x00": "0x01", "0xD0": "0x00FE0000" }, "brownout": { "0xD0": "0x00FE0000" } } },
  { "device": ["st,stm32*-rcc"], "chip": ["st,stm32u5*", "st,stm32wba*"],
    "stub": { "ready": ["0x00[2] = 0x00[0]", "0x00[5] = 0x00[4]", "0x00[10] = 0x00[8]", "0x00[13] = 0x00[12]", "0x00[15] = 0x00[14]", "0x00[17] = 0x00[16]", "0x00[25] = 0x00[24]", "0x00[27] = 0x00[26]",
                        "0x00[29] = 0x00[28]", "0x1C[3:2] = 0x1C[1:0]", "0xF0[1] = 0xF0[0]", "0xF0[11] = 0xF0[7]", "0xF0[27] = 0xF0[26]"],
              "start": { "0x00": "0x35", "0xF4": "0x0C004400" }, "brownout": { "0xF4": "0x0C004400" } } },
  { "device": ["st,stm32*-rcc"], "chip": ["st,stm32h5*"],
    "stub": { "ready": ["0x00[1] = 0x00[0]", "0x00[5] = 1", "0x00[9] = 0x00[8]", "0x00[13] = 0x00[12]", "0x00[17] = 0x00[16]", "0x00[25] = 0x00[24]", "0x00[27] = 0x00[26]", "0x00[29] = 0x00[28]",
                        "0x1C[5:3] = 0x1C[2:0]", "0xF0[1] = 0xF0[0]", "0xF0[27] = 0xF0[26]"],
              "start": { "0x00": "0x2B", "0xF4": "0x0C000000" }, "brownout": { "0xF4": "0x0C000000" } } },
  { "device": ["st,stm32*-pwr"], "chip": ["st,stm32f4*", "st,stm32f7*", "st,stm32f2*"],
    "stub": { "ready": ["0x04[14] = 1", "0x04[16] = 0x00[16]", "0x04[17] = 0x00[17]"], "start": { "0x00": "0x4000" } } },
  { "device": ["st,stm32*-pwr"], "chip": ["st,stm32h7*"],
    "stub": { "ready": ["0x04[13] = 1", "0x04[15:14] = 0x18[15:14]", "0x18[13] = 1", "0x0C[16] = 1"], "start": { "0x18": "0x4000" } } },
  { "device": ["st,stm32*-pwr"], "chip": ["st,stm32u5*", "st,stm32wba*"],
    "stub": { "ready": ["0x0C[15] = 1", "0x0C[14] = 0x0C[18]", "0x3C[15] = 1", "0x3C[1] = 0x0C[1]"] } },
  { "device": ["st,stm32*-pwr"], "chip": ["st,stm32h5*"],
    "stub": { "ready": ["0x14[3] = 1", "0x14[13] = 1", "0x14[15:14] = 0x10[5:4]"] } },
  { "device": ["st,stm32*-pwr"], "stub": {} },
  { "device": ["st,stm32*-flash-controller"], "stub": {} },

  { "device": ["nordic,nrf-uarte"], "kind": "uart", "renode": "UART.NRF52840_UART", "with": { "easyDMA": "true" }, "irq": "IRQ" },
  { "device": ["nordic,nrf-uart"], "kind": "uart", "renode": "UART.NRF52840_UART", "irq": "IRQ" },
  { "device": ["nordic,nrf-gpio"], "kind": "gpio", "pins": 32, "reg": 1, "renode": "GPIOPort.NRF52840_GPIO" },
  { "device": ["nordic,nrf-gpiote"], "renode": "GPIOPort.NRF52840_GPIOTasksEvents", "with": { "port0": "&nordic,nrf-gpio", "port1": "&nordic,nrf-gpio#1" }, "irq": "IRQ" },
  { "device": ["nordic,nrf-twi", "nordic,nrf-twim", "nordic,nrf-twis"], "kind": "i2c", "renode": "I2C.NRF52840_I2C", "irq": "IRQ" },
  { "device": ["nordic,nrf-spim"], "kind": "spi", "renode": "SPI.NRF52840_SPI", "with": { "easyDMA": "true" }, "irq": "IRQ" },
  { "device": ["nordic,nrf-spi"], "kind": "spi", "renode": "SPI.NRF52840_SPI", "irq": "IRQ" },
  { "device": ["nordic,nrf-rtc"], "renode": "Timers.NRF52840_RTC", "with": { "numberOfEvents": "$cc-num|4" }, "irq": "IRQ" },
  { "device": ["nordic,nrf-timer"], "renode": "Timers.NRF52840_Timer", "with": { "numberOfEvents": "$cc-num|4" }, "irq": "IRQ" },
  { "device": ["nordic,nrf-clock"], "renode": "Miscellaneous.NRF_CLOCK", "irq": "IRQ" },
  { "device": ["nordic,nrf-rng"], "renode": "Miscellaneous.NRF52840_RNG", "irq": "IRQ" },
  { "device": ["nordic,nrf-ecb"], "renode": "Miscellaneous.NRF52840_ECB", "irq": "IRQ" },
  { "device": ["nordic,nrf-egu"], "renode": "Miscellaneous.NRF52840_EGU", "irq": "IRQ" },
  { "device": ["nordic,nrf-ppi"], "renode": "Miscellaneous.NRF52840_PPI" },
  { "device": ["nordic,nrf-wdt"], "renode": "Timers.NRF52840_Watchdog", "irq": "IRQ" },
  { "device": ["nordic,nrf*-flash-controller"], "stub": { "ready": ["0x400[0] = 1", "0x408[0] = 1"] } },

  { "device": ["sifive,uart0"], "kind": "uart", "renode": "UART.SiFive_UART", "irq": "IRQ" },
  { "device": ["sifive,gpio0"], "kind": "gpio", "pins": 32, "renode": "GPIOPort.SiFive_GPIO", "pins drive": "0x08", "irq": "numbered" },
  { "device": ["sifive,i2c0", "opencores,i2c-ocores"], "kind": "i2c", "renode": "I2C.OpenCoresI2C" },
  { "device": ["sifive,spi0"], "kind": "spi", "renode": "SPI.HiFive_SPI", "memory": [1], "keeps": true, "irq": "IRQ" },
  { "device": ["sifive,freedome300prci0"], "stub": { "ready": ["0x00[31] = 0x00[30]", "0x04[31] = 0x04[30]", "0x08[31] = 1"], "start": { "0x00": "0x40000000" } } },
  { "device": ["sifive,aon0"], "stub": { "ready": ["0x30[31] = 0x30[30]"], "brownout": { "0x104": "0x0" } } },

  { "device": ["litex,uart", "litex,uart0"], "kind": "uart", "renode": "UART.LiteX_UART", "irq": "IRQ" },
  { "device": ["litex,timer0"], "when": { "size": "16" }, "renode": "Timers.LiteX_Timer", "with": { "frequency": "clock" }, "irq": "IRQ" },
  { "device": ["litex,timer0"], "renode": "Timers.LiteX_Timer_CSR32", "with": { "frequency": "clock" }, "irq": "IRQ" },
  { "device": ["litex,i2c"], "kind": "i2c", "renode": "I2C.LiteX_I2C_Zephyr" },
  { "device": ["litex,spi"], "kind": "spi", "renode": "SPI.LiteX_SPI" },
  { "device": ["litex,gpio"], "when": { "port-is-output": "*" }, "kind": "gpio", "pins": 32, "renode": "GPIOPort.LiteX_GPIO", "with": { "type": "Type.Out" } },
  { "device": ["litex,gpio"], "kind": "gpio", "pins": 32, "renode": "GPIOPort.LiteX_GPIO", "with": { "type": "Type.In" } },

  { "device": ["atmel,sam-usart"], "kind": "uart", "renode": "UART.SAM_USART", "with": { "clockFrequency": "clock" }, "irq": "IRQ" },
  { "device": ["atmel,sam-uart"], "kind": "uart", "renode": "UART.SAM_USART", "with": { "clockFrequency": "clock", "uartOnlyMode": "true" }, "irq": "IRQ" },
  { "device": ["atmel,sam-gpio"], "kind": "gpio", "pins": 32, "renode": "GPIOPort.SAM4S_PIO", "irq": "IRQ" },
  { "device": ["atmel,sam-i2c-twi"], "kind": "i2c", "renode": "I2C.SAM4S_TWI", "irq": "IRQ" },
  { "device": ["atmel,sam-spi"], "kind": "spi", "renode": "SPI.SAM_SPI", "irq": "IRQ" },
  { "device": ["atmel,sam-tc"], "renode": "Timers.SAM_TC", "with": { "masterClockFrequency": "clock" }, "irq": "numbered" },
  { "device": ["atmel,sam-trng"], "renode": "Miscellaneous.SAM_TRNG" },
  { "device": ["atmel,sam-pmc"], "stub": { "ready": ["0x68[0] = 1", "0x68[1] = 1", "0x68[3] = 1", "0x68[16] = 1", "0x68[17] = 1"], "start": { "0x24": "0x10000" } } },
  { "device": ["atmel,sam-flash-controller", "atmel,sam-efc"], "stub": { "ready": ["0x08[0] = 1"] } },
  { "device": ["atmel,sam-supc"], "stub": { "ready": ["0x14[7] = 0x00[1]"], "brownout": { "0x14": "0x08" } } },
  { "device": ["atmel,sam0-uart"], "kind": "uart", "renode": "UART.SAMD5_UART", "irq": "IRQ" },
  { "device": ["atmel,sam0-i2c"], "kind": "i2c", "renode": "I2C.SAMD21_I2C", "irq": "IRQ" },
  { "device": ["atmel,sam0-gpio"], "kind": "gpio", "pins": 32, "renode": "GPIOPort.SAMD21_GPIO" },
  { "device": ["atmel,sam0-tc32"], "renode": "Timers.SAMD21_Timer", "with": { "baseFrequency": "clock" }, "irq": "IRQ" },
  { "device": ["atmel,sam0-rtc"], "renode": "Timers.SAMD21_RTC", "irq": "IRQ" },

  { "device": ["nxp,kinetis-uart"], "kind": "uart", "renode": "UART.K6xF_UART", "irq": "IRQ" },
  { "device": ["nxp,kinetis-mcg"], "renode": "Miscellaneous.K6xF_MCG" },
  { "device": ["nxp,kinetis-sim"], "renode": "Miscellaneous.K6xF_SIM" },
  { "device": ["nxp,lpuart", "nxp,kinetis-lpuart", "nxp,imx-lpuart"], "kind": "uart", "renode": "UART.NXP_LPUART", "with": { "frequency": "clock" }, "irq": "IRQ" },
  { "device": ["nxp,imx-gpio"], "kind": "gpio", "pins": 32, "renode": "GPIOPort.IMXRT_GPIO", "irq": "IRQ" },
  { "device": ["fsl,imx21-i2c", "nxp,ii2c"], "kind": "i2c", "renode": "I2C.NXP_IMX_I2C", "irq": "IRQ" },
  { "device": ["nxp,lpspi", "nxp,imx-lpspi"], "kind": "spi", "renode": "SPI.IMXRT_LPSPI", "irq": "IRQ" },

  { "device": ["microchip,coreuart"], "kind": "uart", "renode": "UART.MiV_CoreUART", "with": { "clockFrequency": "clock" } },
  { "device": ["microchip,mpfs-gpio"], "kind": "gpio", "pins": 32, "renode": "GPIOPort.MPFS_GPIO", "irq": "IRQ" },
  { "device": ["microchip,mpfs-i2c"], "kind": "i2c", "renode": "I2C.MPFS_I2C", "irq": "IRQ" },
  { "device": ["neorv32,uart"], "kind": "uart", "renode": "UART.NEORV32_UART", "irq": { "rx": "RxInterrupt", "tx": "TxInterrupt" } },
  { "device": ["neorv32,gpio"], "kind": "gpio", "pins": 32, "renode": "GPIOPort.NEORV32_GPIO", "irq": "IRQ" },
  { "device": ["raspberrypi,pico-uart", "arm,pl011", "ti,stellaris-uart", "ambiq,uart", "ambiq,pl011-uart"], "kind": "uart", "renode": "UART.PL011", "irq": "IRQ" },
  { "device": ["arm,cmsdk-uart"], "kind": "uart", "renode": "UART.CMSDK_APB_UART", "with": { "frequency": "clock" }, "irq": { "tx": "TxInterrupt", "rx": "RxInterrupt", "": "TxInterrupt, RxInterrupt" } },
  { "device": ["arm,cmsdk-gpio"], "kind": "gpio", "pins": 16, "renode": "GPIOPort.ARM_AHB_GPIO", "irq": "CombinedIRQ" },
  { "device": ["andestech,atcgpio100"], "kind": "gpio", "pins": 32, "renode": "GPIOPort.AndesATCGPIO100", "irq": "IRQ" },
  { "device": ["ns16550", "ns16550a", "snps,dw-apb-uart", "nuvoton,ns16550"], "kind": "uart", "renode": "UART.NS16550", "with": { "wideRegisters": "$reg-shift=2" }, "irq": "IRQ" },
  { "device": ["snps,designware-i2c"], "kind": "i2c", "renode": "I2C.DesignWare_APB_I2C", "irq": "IRQ" },
  { "device": ["snps,designware-gpio", "snps,dw-apb-gpio"], "kind": "gpio", "pins": 32, "renode": "GPIOPort.DesignWare_APB_GPIO", "irq": "IRQ" },
  { "device": ["xlnx,xuartps", "cdns,uart*"], "kind": "uart", "renode": "UART.Cadence_UART", "irq": "IRQ" },
  { "device": ["cdns,i2c*"], "kind": "i2c", "renode": "I2C.Cadence_I2C", "irq": "IRQ" },
  { "device": ["silabs,gecko-usart", "silabs,usart-uart"], "kind": "uart", "renode": "UART.EFR32_USART", "room": "0x400", "irq": { "rx": "ReceiveIRQ", "tx": "TransmitIRQ" } },
)json";

constexpr const char* kSensors = R"json(
  { "device": ["bosch,bme280", "bosch,bmp280"], "kind": "sensor", "renode": "I2C.BME280" },
  { "device": ["bosch,bmp180", "bosch,bmp085"], "kind": "sensor", "renode": "Sensors.BMP180" },
  { "device": ["ti,tmp103"], "kind": "sensor", "renode": "Sensors.TMP103" },
  { "device": ["ti,tmp108", "ams,as6212"], "kind": "sensor", "renode": "Sensors.TMP108" },
  { "device": ["ams,as6221"], "kind": "sensor", "renode": "Sensors.AS6221" },
  { "device": ["ti,tmp102", "ti,tmp112", "ti,tmp105", "ti,tmp75", "national,lm75", "national,lm75a", "microchip,tcn75a", "lm75"], "kind": "sensor", "qemu": "tmp105", "channels": { "Temperature": ["temperature", 1000] } },
  { "device": ["ti,tmp421", "ti,tmp422", "ti,tmp423"], "kind": "sensor", "qemu": "tmp421", "channels": { "Temperature": ["temperature0", 1000] } },
  { "device": ["silabs,si7021"], "kind": "sensor", "renode": "Sensors.SI70xx", "with": { "model": "Model.SI7021" } },
  { "device": ["silabs,si7006"], "kind": "sensor", "renode": "Sensors.SI70xx", "with": { "model": "Model.SI7006" } },
  { "device": ["silabs,si7210"], "kind": "sensor", "renode": "Sensors.SI7210" },
  { "device": ["sensirion,sht4x", "sensirion,sts4x"], "kind": "sensor", "renode": "I2C.SHT45" },
  { "device": ["sensirion,sht21", "sensirion,sht2x"], "kind": "sensor", "renode": "I2C.SHT21" },
  { "device": ["renesas,hs300x"], "kind": "sensor", "renode": "Sensors.HS3001" },
  { "device": ["st,lis2dw12"], "kind": "sensor", "renode": "Sensors.LIS2DW12" },
  { "device": ["st,lis2ds12"], "kind": "sensor", "renode": "Sensors.LIS2DS12" },
  { "device": ["st,lsm6dso"], "kind": "sensor", "spi": true, "renode": "Sensors.LSM6DSO_IMU" },
  { "device": ["st,lsm9ds1"], "kind": "sensor", "renode": "Sensors.LSM9DS1_IMU" },
  { "device": ["st,lsm9ds1_mag"], "kind": "sensor", "renode": "Sensors.LSM9DS1_Magnetic" },
  { "device": ["st,lsm303dlhc-accel"], "kind": "sensor", "renode": "Sensors.LSM303DLHC_Accelerometer" },
  { "device": ["st,lsm303dlhc-magn", "st,lsm303agr-magn"], "kind": "sensor", "renode": "Sensors.LSM303DLHC_Gyroscope",
    "qemu": "lsm303dlhc_mag", "channels": { "MagneticFieldX": ["mag-x", 1], "MagneticFieldY": ["mag-y", 1], "MagneticFieldZ": ["mag-z", 1], "Temperature": ["temperature", 1000] } },
  { "device": ["st,iis2mdc", "st,lis2mdl"], "kind": "sensor", "renode": "Sensors.IIS2MDC" },
  { "device": ["st,lps25hb-press"], "kind": "sensor", "renode": "Sensors.LPS25HB" },
  { "device": ["adi,adxl345"], "kind": "sensor", "renode": "Sensors.ADXL345" },
  { "device": ["adi,adxl372"], "kind": "sensor", "spi": true, "renode": "Sensors.ADXL372" },
  { "device": ["asahi-kasei,akm09918c", "asahi-kasei,ak09918"], "kind": "sensor", "renode": "Sensors.AK09918" },
  { "device": ["invensense,icp101xx"], "kind": "sensor", "renode": "Sensors.ICP_101xx" },
  { "device": ["maxim,max30208"], "kind": "sensor", "renode": "Sensors.MAX30208" },
  { "device": ["ti,ina228"], "kind": "sensor", "renode": "Sensors.INA228" },
  { "device": ["vishay,veml7700"], "kind": "sensor", "renode": "Sensors.VEML7700" }
],
"machines": [
  { "board": ["st,stm32l475-disco-iot"], "qemu": "b-l475e-iot01a" },
  { "board": ["st,stm32vldiscovery"], "qemu": "stm32vldiscovery" },
  { "board": ["olimex,stm32-h405"], "qemu": "olimex-stm32-h405" },
  { "board": ["st,stm32f405"], "qemu": "netduinoplus2" },
  { "board": ["st,stm32f205"], "qemu": "netduino2" },
  { "board": ["bbc,microbit", "bbc,qemu-microbit"], "qemu": "microbit" },
  { "board": ["ti,lm3s6965*"], "qemu": "lm3s6965evb" },
  { "board": ["arm,mps2"], "chip": ["arm,cortex-m3"], "qemu": "mps2-an385" },
  { "board": ["arm,mps2"], "chip": ["arm,cortex-m4*"], "qemu": "mps2-an386" },
  { "board": ["arm,mps2"], "chip": ["arm,cortex-m7"], "qemu": "mps2-an500" },
  { "board": ["arm,mps2"], "chip": ["arm,cortex-m33*"], "qemu": "mps2-an521" },
  { "board": ["sifive,hifive1*", "sifive,FE310G*"], "qemu": "sifive_e" },
  { "board": ["sifive,hifive-unleashed*", "sifive,FU540*", "fu540-dev"], "qemu": "sifive_u" },
  { "board": ["microchip,mpfs-icicle*"], "qemu": "microchip-icicle-kit" },
  { "board": ["riscv-virtio"], "qemu": "virt" }
] })json";

struct ModelReader {
    std::string where, why;
    void fail(const std::string& w) {
        if (why.empty()) why = where + ": " + w;
    }
    // A number, or one in words ("0x400", "-0x100").
    i64 number(json::Value v, const char* what) {
        if (v.is_number()) return v.integer();
        const std::string s(v.str());
        if (s.empty()) return 0;
        const bool minus = s[0] == '-';
        char* end = nullptr;
        const u64 n = std::strtoull(s.c_str() + (minus ? 1 : 0), &end, 0);
        if (*end) fail(std::string("\"") + what + "\" is not a number: " + s);
        return minus ? -static_cast<i64>(n) : static_cast<i64>(n);
    }
    std::vector<std::string> list(json::Value v) {
        std::vector<std::string> out;
        if (v.is_string()) out.emplace_back(v.str());
        for (const json::Value x : v)
            if (!x.str().empty()) out.emplace_back(x.str());
        return out;
    }
    static std::string word(json::Value v) {
        if (v.is_string()) return std::string(v.str());
        std::string out;
        json::dump(out, v);
        return out;
    }
    // "0x00[17:16]", "0x04"; false where it is not one.
    static bool bits(std::string_view s, u64* reg, int* high, int* low) {
        while (!s.empty() && s.front() == ' ') s.remove_prefix(1);
        while (!s.empty() && s.back() == ' ') s.remove_suffix(1);
        const std::string t(s);
        char* end = nullptr;
        *reg = std::strtoull(t.c_str(), &end, 0);
        if (end == t.c_str()) return false;
        *high = -1, *low = 0;
        if (!*end) return true;
        if (*end != '[') return false;
        const char* at = end + 1;
        *high = static_cast<int>(std::strtol(at, &end, 10));
        if (end == at) return false;
        *low = *high;
        if (*end == ':') {
            at = end + 1;
            *low = static_cast<int>(std::strtol(at, &end, 10));
            if (end == at) return false;
        }
        return std::string_view(end) == "]" && *high < 32 && *low >= 0 && *low <= *high;
    }
    SimStub stub(json::Value v) {
        SimStub s;
        for (const std::string& line : list(v["ready"])) {
            SimStub::Follow f;
            const size_t eq = line.find('=');
            if (eq == std::string::npos || !bits(std::string_view(line).substr(0, eq), &f.reg, &f.high, &f.low) || f.high < 0 ||
                !bits(std::string_view(line).substr(eq + 1), &f.from, &f.from_high, &f.from_low))
                fail("\"ready\" is written as \"0x00[17] = 0x00[16]\", or \"0x04[14] = 1\": " + line);
            s.ready.push_back(f);
        }
        const auto regs = [&](const char* key, std::map<u64, u64>* to) {
            for (const json::Value x : v[key]) {
                u64 reg = 0;
                int high = 0, low = 0;
                if (!bits(x.key(), &reg, &high, &low) || high >= 0) fail(std::string("\"") + key + "\": not a register's offset: " + std::string(x.key()));
                (*to)[reg] = static_cast<u64>(number(x, key));
            }
        };
        regs("start", &s.start), regs("brownout", &s.brownout);
        return s;
    }
    SimModel model(json::Value v) {
        SimModel m;
        m.devices = list(v["device"]);
        if (m.devices.empty()) fail("\"device\" is missing: the device's compatible");
        m.chips = list(v["chip"]);
        for (const json::Value x : v["when"]) m.when.emplace_back(x.key(), word(x));
        m.since = std::string(v["since"].str());
        m.type = std::string(v["renode"].str());
        for (const json::Value x : v["with"]) m.with.emplace_back(x.key(), word(x));
        const json::Value irq = v["irq"];
        const auto output = [&](std::string_view name, std::string_view outputs) {
            // (One interrupt that several outputs share: "A, B".)
            while (!outputs.empty()) {
                const size_t comma = std::min(outputs.find(','), outputs.size());
                std::string_view one = outputs.substr(0, comma);
                outputs.remove_prefix(std::min(comma + 1, outputs.size()));
                while (!one.empty() && one.front() == ' ') one.remove_prefix(1);
                if (!one.empty()) m.irqs.emplace_back(name, one);
            }
        };
        if (irq.str() == "numbered") m.irq = SimModel::kNumbered;
        else if (irq.str() == "lines") m.irq = SimModel::kLines;
        else if (irq) {
            m.irq = SimModel::kNamed;
            if (irq.is_string()) output("", irq.str());
            for (const json::Value x : irq) output(x.key(), x.str());
        }
        m.wires = list(v["wires"]);
        m.reg = static_cast<int>(number(v["reg"], "reg"));
        m.base = number(v["base"], "base");
        m.room = static_cast<u64>(number(v["room"], "room"));
        for (const json::Value x : v["memory"]) m.memory.push_back(static_cast<int>(x.integer()));
        m.keeps = v["keeps"].boolean();
        m.cpu = std::string(v["cpu"].str());
        static constexpr std::pair<std::string_view, SimModel::Kind> kKinds[] = {
            {"", SimModel::kDevice}, {"processor", SimModel::kProcessor}, {"cpu lines", SimModel::kCpuLines}, {"controller", SimModel::kController}, {"uart", SimModel::kUart},
            {"gpio", SimModel::kGpio}, {"i2c", SimModel::kI2c}, {"spi", SimModel::kSpi}, {"sensor", SimModel::kSensor},
        };
        const auto kind = std::ranges::find(kKinds, v["kind"].str(), &std::pair<std::string_view, SimModel::Kind>::first);
        if (kind == std::end(kKinds)) fail("\"kind\" is one of processor, cpu lines, controller, uart, gpio, i2c, spi and sensor, not " + std::string(v["kind"].str()));
        else m.kind = kind->second;
        m.cell = static_cast<u32>(number(v["cell"], "cell"));
        m.pins = static_cast<u32>(number(v["pins"], "pins"));
        m.pins_drive = std::string(v["pins drive"].str());
        m.pins_to = std::string(v["pins to"].str());
        m.by_port = v["by port"].boolean();
        m.spi = v["spi"].boolean();
        if (const json::Value s = v["stub"]) {
            m.stub = stub(s);
            m.stub.on = true;
        }
        m.qemu = std::string(v["qemu"].str());
        for (const json::Value x : v["channels"]) m.channels[std::string(x.key())] = {std::string(x.at(0).str()), x.at(1).number(1)};
        return m;
    }
};

}  // namespace

bool sim_models_read(const std::string& text, SimModels* out, std::string* why) {
    json::Doc doc;
    if (!doc.parse(text)) return *why = "not JSON: " + doc.error_where(), false;
    for (const json::Value v : doc.root())
        if (v.key() != "parts" && v.key() != "machines") return *why = "\"" + std::string(v.key()) + "\" is not known here: \"parts\" and \"machines\" are", false;
    SimModels got;
    for (const json::Value v : doc.root()["parts"]) {
        ModelReader r{"part " + std::to_string(got.models.size() + 1) + (v["device"].size() ? " (" + std::string(v["device"].at(0).str()) + ")" : ""), {}};
        SimModel m = r.model(v);
        if (!r.why.empty()) return *why = r.why, false;
        got.models.push_back(std::move(m));
    }
    for (const json::Value v : doc.root()["machines"]) {
        ModelReader r{"machine " + std::to_string(got.machines.size() + 1), {}};
        SimMachine m{r.list(v["board"]), r.list(v["chip"]), std::string(v["qemu"].str())};
        if (m.boards.empty() || m.qemu.empty()) return *why = r.where + ": it needs \"board\", a board's compatible, and \"qemu\", the machine", false;
        got.machines.push_back(std::move(m));
    }
    std::ranges::move(got.models, std::back_inserter(out->models));
    std::ranges::move(got.machines, std::back_inserter(out->machines));
    return true;
}

const SimModels& sim_models() {
    static const SimModels kModels = [] {
        SimModels m;
        std::string why;
        // (A test reads it too, and fails where it does not parse.)
        sim_models_read(std::string(kProcessors) + kChips + kSensors, &m, &why);
        return m;
    }();
    return kModels;
}

}  // namespace blit
