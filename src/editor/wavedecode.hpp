#pragma once
// Protocol decoders: a dump's signals read as the transactions they carry,
// each decoded into a row of its own (a string lane: a box a byte, a beat,
// a transfer, labelled, and nothing drawn while the bus is idle), as
// Surfer's translators and sigrok's decoders show them. UART (by its baud
// rate), SPI (any mode, chip select or not), I2C (start, address and
// direction, each byte's ACK, stop), AXI4-Stream beats, and AXI4 or
// AXI4-Lite and Wishbone reads and writes (address paired with data, each
// named by the register and fields it touches where the project has a map of
// them: regspace.hpp). The same for a simulation, an ILA capture and a logic analyser's (sigrok's .sr, a Saleae
// export: wavecapture.hpp), since all three are a Wave.
//
// A decoder is said in a line of text, as it is kept with the view and
// typed: the protocol, then key=value words, a signal by its path in the
// dump (or the end of one, if only one path ends so; a bit of a bus as
// `tb.bus[3]`):
//
//   uart rx=tb.tx baud=115200 bits=8 parity=none stop=1
//   spi sclk=tb.sck mosi=tb.mosi miso=tb.miso cs=tb.cs_n mode=0 bits=8
//   i2c scl=tb.scl sda=tb.sda
//   axis clk=tb.clk prefix=tb.dut.m_axis_
//   axi clk=tb.clk prefix=tb.dut.s_axi_ regs=all
//   wb clk=tb.clk prefix=tb.dut.wb_ regs=timer0
//
// A bus of registers (axi, wb) names them with regs=: `all`, the bus's
// addresses are the system's; a peripheral's name, the bus is that
// peripheral's own port; an address (0x40000000), the bus starts there.
//
// Knows no window and nothing of the app, as wave.hpp.
#include <span>
#include <stop_token>
#include <string>
#include <string_view>
#include <utility>
#include <vector>

#include "common.hpp"
#include "timeline.hpp"

namespace blit {

struct Wave;
class RegSpace;

// The protocols, as a decoder's first word names them, with what a person
// is shown for each (the picker's list).
struct WaveProtocol {
    std::string_view word;
    std::string_view title;
};
inline constexpr WaveProtocol kWaveProtocols[] = {
    {"uart", "UART"},
    {"spi", "SPI"},
    {"i2c", "I2C"},
    {"axis", "AXI4-Stream"},
    {"axi", "AXI4 / AXI4-Lite"},
    {"wb", "Wishbone"},
};

struct WaveDecode {
    std::string protocol;
    std::stop_token stop;  // (asked to stop, wave_decode_run gives up: "stopped")
    std::vector<std::pair<std::string, std::string>> args;  // as written, in order
    // A word's value ("" when it is not given), and as a number (`dflt` when
    // it is not given; false when it is given and not a number).
    std::string get(std::string_view key) const;
    bool num(std::string_view key, double dflt, double* out) const;
    void set(std::string_view key, std::string value);
};

// A decoder's line read: false, and why, if its protocol is not one of
// kWaveProtocols or a word is not key=value.
bool wave_decode_parse(std::string_view text, WaveDecode* out, std::string* why);
std::string wave_decode_text(const WaveDecode& d);

// A first line for a protocol, its signals guessed from the dump's names
// (the row chosen's scope first: `var`, -1 for none): what the picker
// offers to be changed. `regs`: the project's registers, if it has any. The
// dump's lock held, shared.
std::string wave_decode_guess(const Wave& w, std::string_view protocol, i64 var, const RegSpace* regs = nullptr);

// What a decoder gave: rows' names ("uart:tx", "axi:write") and their lanes,
// each a string lane ("" where the bus is idle), and how many transactions
// it found.
struct WaveDecoded {
    std::string name;
    Lane lane{LaneKind::kText, 0};
    u64 count = 0;
};

// The dump decoded (read to its end, or as far as it is): false, and why,
// if a signal is missing or of the wrong kind, or a number is wrong. The
// dump's lock held, shared. `regs`: what regs= names registers from (null,
// or empty: each transfer is said by its address).
bool wave_decode_run(const Wave& w, const WaveDecode& d, std::vector<WaveDecoded>* out, std::string* why, const RegSpace* regs = nullptr);

// The spectrum of a row's values over [t0, t1] (the dump's time): sampled
// evenly (a power of two of points, at most 65536, the value held between
// changes), less its mean, under a Hann window, through an FFT: each bin's
// frequency (Hz; for a dump of samples, cycles a sample) and its level in
// dB of full scale. `values` gives the row's value at a change (false for
// one that has none: x, z). False, and why, with fewer than 8 points.
struct WaveSpectrum {
    std::vector<double> hz, db;
    bool per_sample = false;  // (a capture's: frequencies in cycles a sample)
    double peak_hz = 0, peak_db = 0;
    u64 points = 0;
};
bool wave_spectrum(const Wave& w, const Lane& lane, bool (*values)(const Lane&, u64, const void*, double*), const void* ctx, u64 t0, u64 t1,
                   WaveSpectrum* out, std::string* why);

// A tone's figures, as an ADC is tested with one (IEEE 1241): the samples
// themselves (no resampling), their last power of two (64 to 65536) less
// their mean under a 7-term Blackman-Harris window; the strongest bin the
// tone, 8 bins each side of it its own, the 2nd to 6th harmonics (folded
// about half the rate) the same, the bins next to 0 left out, the rest
// noise. SNR, SINAD and SFDR in dB (SFDR: the
// tone's bin over the strongest other); THD in dB of the tone (below 0);
// ENOB from SINAD ((SINAD - 1.76) / 6.02). `db`: the tone's level, a sine
// of amplitude 1 at 0 dB.
struct WaveTone {
    double rate_hz = 0, hz = 0, db = 0, snr = 0, thd = 0, sinad = 0, sfdr = 0, enob = 0;
    u64 points = 0;
};
bool spectrum_tone(std::span<const double> samples, double rate_hz, WaveTone* out, std::string* why);
// The same of a row's changes over [t0, t1], taken as samples: evenly
// spaced, a gap of a whole number of periods (the least gap) a value held
// (a dump has no change where a value came again). False, and why, where
// they are not (a serial plot's, timed by the host).
bool wave_tone(const Wave& w, const Lane& lane, bool (*values)(const Lane&, u64, const void*, double*), const void* ctx, u64 t0, u64 t1, WaveTone* out,
               std::string* why);

}  // namespace blit
