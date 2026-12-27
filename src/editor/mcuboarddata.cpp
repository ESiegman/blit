// The boards (mcuboards.hpp), a block of lines each. A line is a word and
// what it says:
//   board NAME          starts a board
//   chip CHIP           as probe-rs names it (an AVR's as avrdude does)
//   arduino FQBN        the board to arduino-cli
//   pio PLATFORM BOARD  to PlatformIO, where it has the Arduino framework
//   zephyr TARGET       to west build -b
//   include HEADER      where the Arduino core has Serial in a header of its own
//   led PIN             where the Arduino core has no LED_BUILTIN
//   load JSON           run.json's "flash" object, over the board's own USB
//   usb IDS...          its own USB as its programs run
//   boot IDS...         and in its boot loader
//   daplink NNNN...     how its DAPLink's serial number starts
#include "mcuboards.hpp"

namespace blit {

// The FQBNs and USB ids are from each core's boards.txt: Arduino's
// ArduinoCore-avr, -megaavr, -samd, -sam, -mbed and -renesas, Adafruit's and
// Seeed's ArduinoCore-samd and Adafruit_nRF52_Arduino, PJRC's, WCH's
// arduino_core_ch32 and Silicon Labs' arduino. PlatformIO's from each
// platform's boards/*.json (platformio/platform-*, Community-PIO-CH32V/
// platform-ch32v). Zephyr's from v4.4.0's boards/**/*.yaml ("identifier").
// The chips from `probe-rs chip list` (0.32.0), else the maker's name; the
// DAPLinks' from pyOCD v0.46.1 (pyocd/board/board_ids.py).
const char* const kMcuBoardData = R"(
# Arduino's, with an AVR

board Arduino Uno R3
chip ATmega328P
arduino arduino:avr:uno
pio atmelavr uno
load {"tool": "avrdude", "interface": "arduino"}
usb 2341:0043 2341:0001 2341:0243 2a03:0043

board Arduino Nano
chip ATmega328P
arduino arduino:avr:nano
pio atmelavr nanoatmega328new
load {"tool": "avrdude", "interface": "arduino"}

board Arduino Nano (old bootloader)
chip ATmega328P
arduino arduino:avr:nano:cpu=atmega328old
pio atmelavr nanoatmega328
load {"tool": "avrdude", "interface": "arduino", "baud": 57600}

board Arduino Mega 2560
chip ATmega2560
arduino arduino:avr:mega
pio atmelavr megaatmega2560
load {"tool": "avrdude", "interface": "wiring"}
usb 2341:0010 2341:0042 2341:0210 2341:0242 2a03:0010 2a03:0042

board Arduino Leonardo
chip ATmega32U4
arduino arduino:avr:leonardo
pio atmelavr leonardo
load {"tool": "avrdude", "interface": "avr109"}
usb 2341:8036 2a03:8036
boot 2341:0036 2a03:0036

board Arduino Micro
chip ATmega32U4
arduino arduino:avr:micro
pio atmelavr micro
load {"tool": "avrdude", "interface": "avr109"}
usb 2341:8037 2341:8237 2a03:8037
boot 2341:0037 2341:0237 2a03:0037

board Arduino Nano Every
chip ATmega4809
arduino arduino:megaavr:nona4809
pio atmelmegaavr nano_every
load {"tool": "avrdude", "interface": "jtag2updi"}
usb 2341:0058

board Arduino Uno WiFi Rev2
chip ATmega4809
arduino arduino:megaavr:uno2018
pio atmelmegaavr uno_wifi_rev2

# Arduino's, with an Arm core

board Arduino Uno R4 Minima
chip R7FA4M1AB
arduino arduino:renesas_uno:minima
pio renesas-ra uno_r4_minima
zephyr arduino_uno_r4@minima
usb 2341:0069
boot 2341:0369

board Arduino Uno R4 WiFi
chip R7FA4M1AB
arduino arduino:renesas_uno:unor4wifi
pio renesas-ra uno_r4_wifi
zephyr arduino_uno_r4@wifi
usb 2341:1002
boot 2341:006d

board Arduino Nano R4
chip R7FA4M1AB
arduino arduino:renesas_uno:nanor4
pio renesas-ra nano_r4
usb 2341:0074
boot 2341:0374

board Arduino Zero
chip ATSAMD21G18A
arduino arduino:samd:arduino_zero_native
pio atmelsam zeroUSB
zephyr arduino_zero
load {"tool": "bossac"}
usb 2341:804d 2341:824d
boot 2341:004d 2341:024d

board Arduino MKR WiFi 1010
chip ATSAMD21G18A
arduino arduino:samd:mkrwifi1010
pio atmelsam mkrwifi1010
load {"tool": "bossac"}
usb 2341:8054
boot 2341:0054

board Arduino MKR Zero
chip ATSAMD21G18A
arduino arduino:samd:mkrzero
pio atmelsam mkrzero
zephyr arduino_mkrzero
load {"tool": "bossac"}
usb 2341:804f
boot 2341:004f

board Arduino Nano 33 IoT
chip ATSAMD21G18A
arduino arduino:samd:nano_33_iot
pio atmelsam nano_33_iot
zephyr arduino_nano_33_iot
load {"tool": "bossac"}
usb 2341:8057
boot 2341:0057

board Arduino Nano 33 BLE
chip nRF52840_xxAA
arduino arduino:mbed_nano:nano33ble
pio nordicnrf52 nano33ble
zephyr arduino_nano_33_ble
usb 2341:805a
boot 2341:005a

board Arduino Due
chip ATSAM3X8E
arduino arduino:sam:arduino_due_x_dbg
pio atmelsam due
zephyr arduino_due
load {"tool": "bossac"}
usb 2341:003d 2a03:003d

board Arduino Giga R1 WiFi
chip STM32H747XI
arduino arduino:mbed_giga:giga
pio ststm32 giga_r1_m7
zephyr arduino_giga_r1/stm32h747xx/m7
usb 2341:0266
boot 2341:0366

board Arduino Nano Matter
chip EFR32MG24B220F1536IM48
arduino SiliconLabs:silabs:nano_matter

# Adafruit's and Seeed's

board Adafruit Feather M0
chip ATSAMD21G18A
arduino adafruit:samd:adafruit_feather_m0
pio atmelsam adafruit_feather_m0
zephyr adafruit_feather_m0_basic_proto
load {"tool": "bossac"}
usb 239a:800b
boot 239a:000b 239a:0015

board Adafruit Feather M0 Express
chip ATSAMD21G18A
arduino adafruit:samd:adafruit_feather_m0_express
pio atmelsam adafruit_feather_m0_express
load {"tool": "bossac"}
usb 239a:801b
boot 239a:001b

board Adafruit Feather M4 Express
chip ATSAMD51J19A
arduino adafruit:samd:adafruit_feather_m4
pio atmelsam adafruit_feather_m4
zephyr adafruit_feather_m4_express
load {"tool": "bossac"}
usb 239a:8022
boot 239a:0022

board Adafruit Metro M4
chip ATSAMD51J19A
arduino adafruit:samd:adafruit_metro_m4
pio atmelsam adafruit_metro_m4
load {"tool": "bossac"}
usb 239a:8020
boot 239a:0020

board Adafruit ItsyBitsy M4
chip ATSAMD51G19A
arduino adafruit:samd:adafruit_itsybitsy_m4
pio atmelsam adafruit_itsybitsy_m4
zephyr adafruit_itsybitsy_m4_express
load {"tool": "bossac"}
usb 239a:802b
boot 239a:002b

board Adafruit Trinket M0
chip ATSAMD21E18A
arduino adafruit:samd:adafruit_trinket_m0
pio atmelsam adafruit_trinket_m0
zephyr adafruit_trinket_m0
load {"tool": "bossac"}
usb 239a:801e
boot 239a:001e

board Adafruit Feather nRF52840 Express
chip nRF52840_xxAA
arduino adafruit:nrf52:feather52840
include Adafruit_TinyUSB.h
pio nordicnrf52 adafruit_feather_nrf52840
zephyr adafruit_feather_nrf52840/nrf52840
usb 239a:8029 239a:802a
boot 239a:0029 239a:002a

board Adafruit ItsyBitsy nRF52840
chip nRF52840_xxAA
arduino adafruit:nrf52:itsybitsy52840
include Adafruit_TinyUSB.h
pio nordicnrf52 adafruit_itsybitsy_nrf52840
zephyr adafruit_itsybitsy/nrf52840
usb 239a:8051 239a:8052
boot 239a:0051 239a:0052

board Seeed XIAO SAMD21
chip ATSAMD21G18A
arduino Seeeduino:samd:seeed_XIAO_m0
pio atmelsam seeed_xiao
zephyr seeeduino_xiao
load {"tool": "bossac"}
usb 2886:802f
boot 2886:002f

board Seeed XIAO nRF52840
chip nRF52840_xxAA
arduino Seeeduino:nrf52:xiaonRF52840
include Adafruit_TinyUSB.h
zephyr xiao_ble
usb 2886:8044
boot 2886:0044

board Seeed XIAO nRF52840 Sense
chip nRF52840_xxAA
arduino Seeeduino:nrf52:xiaonRF52840Sense
include Adafruit_TinyUSB.h
zephyr xiao_ble/nrf52840/sense
usb 2886:8045
boot 2886:0045

board Seeed XIAO MG24
chip EFR32MG24B220F1536IM48
arduino SiliconLabs:silabs:xiao_mg24
zephyr xiao_mg24

# PJRC's

board Teensy 4.1
chip MIMXRT1062
arduino teensy:avr:teensy41
pio teensy teensy41
zephyr teensy41
load {"tool": "teensy_loader_cli", "device": "TEENSY41"}

board Teensy 4.0
chip MIMXRT1062
arduino teensy:avr:teensy40
pio teensy teensy40
zephyr teensy40
load {"tool": "teensy_loader_cli", "device": "TEENSY40"}

board Teensy 3.6
chip MK66FX1M0
arduino teensy:avr:teensy36
pio teensy teensy36
load {"tool": "teensy_loader_cli", "device": "TEENSY36"}

board Teensy 3.5
chip MK64FX512
arduino teensy:avr:teensy35
pio teensy teensy35
load {"tool": "teensy_loader_cli", "device": "TEENSY35"}

board Teensy 3.2
chip MK20DX256
arduino teensy:avr:teensy31
pio teensy teensy31
load {"tool": "teensy_loader_cli", "device": "TEENSY32"}

board Teensy LC
chip MKL26Z64
arduino teensy:avr:teensyLC
pio teensy teensylc
load {"tool": "teensy_loader_cli", "device": "TEENSYLC"}

# Nordic's

board Nordic nRF52 DK
chip nRF52832_xxAA
pio nordicnrf52 nrf52_dk
zephyr nrf52dk/nrf52832

board Nordic nRF52833 DK
chip nRF52833_xxAA
zephyr nrf52833dk/nrf52833

board Nordic nRF52840 DK
chip nRF52840_xxAA
pio nordicnrf52 nrf52840_dk
zephyr nrf52840dk/nrf52840

board Nordic nRF52840 Dongle
chip nRF52840_xxAA
zephyr nrf52840dongle/nrf52840

board Nordic nRF5340 DK
chip nRF5340_xxAA
zephyr nrf5340dk/nrf5340/cpuapp

board Nordic nRF54L15 DK
chip nRF54L15
zephyr nrf54l15dk/nrf54l15/cpuapp

board Nordic nRF9160 DK
chip nRF9160_xxAA
zephyr nrf9160dk/nrf9160

board Nordic nRF9151 DK
chip nRF9151_xxAA
zephyr nrf9151dk/nrf9151

board BBC micro:bit V2
chip nRF52833_xxAA
zephyr bbc_microbit_v2
daplink 9903 9904 9905 9906

# NXP's

board NXP FRDM-K64F
chip MK64FN1M0VLL12
zephyr frdm_k64f
daplink 0240

board NXP FRDM-KL25Z
chip MKL25Z128VLK4
zephyr frdm_kl25z
daplink 0200

board NXP FRDM-MCXN947
chip MCXN947
zephyr frdm_mcxn947/mcxn947/cpu0

board NXP FRDM-MCXA153
chip MCXA153
zephyr frdm_mcxa153

board NXP LPCXpresso55S69
chip LPC55S69JBD100
zephyr lpcxpresso55s69/lpc55s69/cpu0
daplink 0236

board NXP MIMXRT1050-EVK
chip MIMXRT1050_hyperflash
zephyr mimxrt1050_evk/mimxrt1052/hyperflash
daplink 0227

board NXP MIMXRT1060-EVK
chip MIMXRT1060
zephyr mimxrt1060_evk@A/mimxrt1062/qspi
daplink 0229

# Texas Instruments'

board TI LP-MSPM0G3507
chip MSPM0G3507
zephyr lp_mspm0g3507

board TI CC1352R1 LaunchPad
chip CC1352R
zephyr cc1352r1_launchxl

board TI CC26x2R1 LaunchPad
chip CC2652R
zephyr cc26x2r1_launchxl

board TI LP-EM-CC2340R5
chip CC2340R5
zephyr lp_em_cc2340r5

board TI Tiva C LaunchPad (TM4C123)
chip TM4C123GH6PM
pio titiva lptm4c123gh6pm
led RED_LED

board TI Tiva C LaunchPad (TM4C1294)
chip TM4C1294NCPDT
pio titiva lptm4c1294ncpdt
led D1_LED

board TI MSP430G2553 LaunchPad
chip MSP430G2553
pio timsp430 lpmsp430g2553
led RED_LED

board TI MSP430F5529 LaunchPad
chip MSP430F5529
pio timsp430 lpmsp430f5529
led RED_LED

board TI MSP430FR5969 LaunchPad
chip MSP430FR5969
pio timsp430 lpmsp430fr5969
led RED_LED

# Renesas'

board Renesas EK-RA4M1
chip R7FA4M1AB
zephyr ek_ra4m1

board Renesas EK-RA6M5
chip R7FA6M5BH
zephyr ek_ra6m5

board Renesas EK-RA8M1
chip R7FA8M1AH
zephyr ek_ra8m1

board Renesas FPB-RA4E1
chip R7FA4E10D
zephyr fpb_ra4e1

# Silicon Labs'

board Silicon Labs xG24 Dev Kit
chip EFR32MG24B310F1536IM48
arduino SiliconLabs:silabs:xg24devkit
zephyr xg24_dk2601b

board Silicon Labs xG24 Explorer Kit
chip EFR32MG24B210F1536IM48
arduino SiliconLabs:silabs:xg24explorerkit
zephyr xg24_ek2703a

board Silicon Labs Giant Gecko 11 (SLSTK3701A)
chip EFM32GG11B820F2048GL192
zephyr slstk3701a

# WCH's (their LEDs are to be wired to a pin)

board WCH CH32V003 EVT
chip CH32V003F4P6
arduino WCH:ch32v:CH32V00x_EVT
pio https://github.com/Community-PIO-CH32V/platform-ch32v.git ch32v003f4p6_evt_r0
zephyr ch32v003evt
led PD0

board WCH CH32V203 EVT
chip CH32V203C8T6
arduino WCH:ch32v:CH32V20x_EVT:pnum=CH32V203C8
pio https://github.com/Community-PIO-CH32V/platform-ch32v.git ch32v203c8t6_evt_r0
led PA0

board WCH CH32V307 EVT
chip CH32V307VCT6
arduino WCH:ch32v:CH32V30x_EVT
pio https://github.com/Community-PIO-CH32V/platform-ch32v.git ch32v307_evt
zephyr ch32v307v_evt_r1
led PA0

# GigaDevice's

board GigaDevice GD32F407V-START
chip GD32F407VK
zephyr gd32f407v_start

board GigaDevice GD32F450I-EVAL
chip GD32F450IK
zephyr gd32f450i_eval

board GigaDevice GD32VF103V-EVAL
chip GD32VF103VBT6
zephyr gd32vf103v_eval

# Microchip's

board Microchip SAM D21 Xplained Pro
chip ATSAMD21J18A
zephyr samd21_xpro

board Microchip SAM E54 Xplained Pro
chip ATSAME54P20A
zephyr sam_e54_xpro

board Microchip SAM E70 Xplained
chip ATSAME70Q21B
zephyr sam_e70_xplained/same70q21b

board Microchip ATmega4809 Curiosity Nano
chip ATmega4809
pio atmelmegaavr curiosity_nano_4809

board Microchip AVR128DB48 Curiosity Nano
chip AVR128DB48
pio atmelmegaavr curiosity_nano_db

# Infineon's

board Infineon PSoC 6 (CY8CPROTO-062-4343W)
chip CY8C624ABZI-S2D44
zephyr cy8cproto_062_4343w

board Infineon XMC4700 Relax Kit
chip XMC4700-F144x2048
zephyr xmc47_relax_kit

# Espressif's, Raspberry Pi's and ST's

board ESP32 Dev Module
chip esp32
arduino esp32:esp32:esp32
pio espressif32 esp32dev
zephyr esp32_devkitc/esp32/procpu
led 2

board ESP32-S3 Dev Module
chip esp32s3
arduino esp32:esp32:esp32s3
pio espressif32 esp32-s3-devkitc-1
zephyr esp32s3_devkitc/esp32s3/procpu

board ESP32-C3 Dev Module
chip esp32c3
arduino esp32:esp32:esp32c3
pio espressif32 esp32-c3-devkitm-1
zephyr esp32c3_devkitm

board ESP32-C6 Dev Module
chip esp32c6
arduino esp32:esp32:esp32c6
zephyr esp32c6_devkitc/esp32c6/hpcore

board Raspberry Pi Pico
chip RP2040
arduino rp2040:rp2040:rpipico
pio raspberrypi pico
zephyr rpi_pico

board Raspberry Pi Pico W
chip RP2040
arduino rp2040:rp2040:rpipicow
zephyr rpi_pico/rp2040/w

board Raspberry Pi Pico 2
chip RP235x
arduino rp2040:rp2040:rpipico2
zephyr rpi_pico2/rp2350a/m33

board STM32 Nucleo-F401RE
chip STM32F401RETx
arduino STMicroelectronics:stm32:Nucleo_64:pnum=NUCLEO_F401RE
pio ststm32 nucleo_f401re
zephyr nucleo_f401re

board STM32 Nucleo-F446RE
chip STM32F446RETx
arduino STMicroelectronics:stm32:Nucleo_64:pnum=NUCLEO_F446RE
pio ststm32 nucleo_f446re
zephyr nucleo_f446re

board STM32 Nucleo-G474RE
chip STM32G474RETx
arduino STMicroelectronics:stm32:Nucleo_64:pnum=NUCLEO_G474RE
pio ststm32 nucleo_g474re
zephyr nucleo_g474re

board STM32 Nucleo-L476RG
chip STM32L476RGTx
arduino STMicroelectronics:stm32:Nucleo_64:pnum=NUCLEO_L476RG
pio ststm32 nucleo_l476rg
zephyr nucleo_l476rg

board STM32 Nucleo-H743ZI
chip STM32H743ZITx
arduino STMicroelectronics:stm32:Nucleo_144:pnum=NUCLEO_H743ZI
pio ststm32 nucleo_h743zi
zephyr nucleo_h743zi

board STM32F103 Blue Pill
chip STM32F103C8
arduino STMicroelectronics:stm32:GenF1:pnum=BLUEPILL_F103C8
pio ststm32 bluepill_f103c8
)";

}  // namespace blit
