#pragma once
// The microcontroller boards blit knows, as data (mcuboarddata.cpp, a block
// of lines for each board): its chip, what Arduino, PlatformIO and Zephyr
// call it, how it shows on USB and what loads it there. The New Project
// form's Arduino, PlatformIO and Zephyr kinds, a sketch's "Choose the
// board", the chip of an Arduino or PlatformIO build and the probe picker
// all read this one table; a board more is a block more, with no code of
// its own. And what is told of a chip by its name: an AVR's programmer.
#include <string>
#include <string_view>
#include <vector>

namespace blit {

struct McuBoard {
    std::string name;     // as the forms show it: "Arduino Uno R3"
    std::string chip;     // as the debugging tools name it: "ATmega328P", "nRF52840_xxAA"
    std::string arduino;  // its FQBN, options too: "arduino:avr:uno"
    std::string platform, pio;  // PlatformIO's platform (platformio.ini's words for it) and board
    std::string zephyr;   // its board target: "nrf52840dk/nrf52840"
    std::string include;  // the header its Arduino core has Serial in, where Arduino.h does not bring it (Adafruit_TinyUSB.h)
    std::string led;      // the pin of its LED where the Arduino core names none (LED_BUILTIN)
    std::string load;     // run.json's "flash" object, for the board on its own USB
    std::vector<std::string> usb;      // its own USB's ids as its programs run ("2341:0043")
    std::vector<std::string> boot;     // and in its boot loader
    std::vector<std::string> daplink;  // the first four digits of its DAPLink's serial number
};

const std::vector<McuBoard>& mcu_boards();
// The table's text read: its boards, and *why (a line and what is wrong
// with it) for the first line that cannot be.
std::vector<McuBoard> mcu_boards_read(std::string_view text, std::string* why);
extern const char* const kMcuBoardData;

const McuBoard* mcu_board_named(std::string_view name);
// The board of an FQBN, whatever options either has; of a PlatformIO board id.
const McuBoard* mcu_board_of_fqbn(std::string_view fqbn);
const McuBoard* mcu_board_of_pio(std::string_view board);
// The board a USB device is, by its ids ("2341:0043"), else by its serial
// number where it is a DAPLink's; *boot: it is in its boot loader. Null:
// none, or ids several boards share.
const McuBoard* mcu_board_on_usb(std::string_view usb, std::string_view serial, bool* boot);

// The cores' package index for a vendor's FQBN ("" Arduino's own, which
// arduino-cli knows).
std::string_view arduino_index(std::string_view vendor);

// ---------------------------------------------------------------- AVR

// Whether a chip is one of Microchip's AVRs ("ATmega328P", "ATtiny85",
// "AVR128DB48"), and whether it is programmed through UPDI (the megaAVR
// 0-series, the tinyAVR 0, 1 and 2, the AVR Dx and Ex), not ISP.
bool avr_chip(std::string_view chip);
bool avr_updi(std::string_view chip);
// avrdude's name (-c) for a programmer by its USB ids and the chip's way in; "" for none it knows.
std::string avr_programmer(std::string_view usb, std::string_view chip);
// Whether simavr simulates a chip; and an MSP430.
bool simavr_chip(std::string_view chip);
bool msp430_chip(std::string_view chip);

}  // namespace blit
