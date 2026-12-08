#pragma once
// Logic analysers' captures opened as waves: sigrok's session files (.sr,
// as PulseView and sigrok-cli save them) and Saleae Logic's CSV exports,
// each made a VCD in memory and read as one is (the wave tab's decoders,
// wavedecode.hpp, then read a capture's UART, SPI or I2C as they read a
// simulation's).
//
// A .sr is a zip: `metadata` (an INI file: the samplerate, the probes'
// names, how many bytes a sample takes, the name its chunks start with) and
// the samples in chunks (`logic-1-1`, `logic-1-2`, ...), each sample
// `unitsize` bytes, probe k's level bit k - 1. Analog channels
// (`analog-1-N-M`, floats) become reals. The time unit is the sample's,
// rounded to a picosecond.
//
// A Saleae export (Logic 2's digital "Time [s],Channel 0,..." and Logic
// 1's "Time[s], Channel 0, ...") is a line a change: the time in seconds,
// then each channel's level; a column that has a value other than 0 and 1
// is analog, a real.
#include <string>
#include <string_view>

namespace blit {

// Whether a CSV's first line is a Saleae export's.
bool is_saleae_csv(std::string_view head);
bool sigrok_to_vcd(std::string zip, std::string* vcd, std::string* why);
bool saleae_to_vcd(std::string_view csv, std::string* vcd, std::string* why);

}  // namespace blit
