#pragma once
// An oscilloscope's traces read over SCPI, by its make's description
// (instrument.hpp), and written as a wave's dump: each channel an analog row
// in volts, the trigger a row of its own, and, where blit itself stopped the
// scope or armed it, the wall-clock time the trace is of, which puts it on
// the shared time cursor (timebus.hpp).
//
// A record longer than is kept (12 million samples would be a dump of a
// gigabyte) is read whole, and of each run of its samples the lowest and the
// highest kept, each at its own time: a glitch is never lost.
#include <atomic>
#include <functional>
#include <memory>
#include <string>
#include <string_view>
#include <vector>

#include "common.hpp"
#include "instrument.hpp"

namespace blit {

// What is asked for: "192.168.1.50 single 1,3 points=50000".
struct ScopeAsk {
    std::string address;
    bool single = false;                // armed, and the trigger waited for (else what is on its screen)
    std::vector<std::string> channels;  // (none: those shown)
    u64 most = 1'000'000;               // samples kept of a channel
};
bool scope_ask_read(std::string_view text, ScopeAsk* out, std::string* why);

struct ScopeChannel {
    std::string name;  // its label, else "CH1"
    double t0 = 0, dt = 0;  // seconds from the trigger to its first sample, and between two
    u64 samples = 0;        // of the scope's record
    std::vector<u64> at;    // those kept: which samples, and their volts
    std::vector<float> volts;
    u64 of = 1;  // the lowest and highest of how many samples were kept (1: every one)
};

struct ScopeTrace {
    std::string model;   // "DS1104Z"
    std::vector<ScopeChannel> channels;
    bool placed = false;  // the trigger's wall-clock time is known
    i64 trigger_unix_ns = 0;
    i64 within_ns = 0;    // give or take
};

// The traces read; false, and why. Blocks. `stop` gives up between two
// commands (a trigger that never comes), and the scope is left as it was
// found: running again if it ran, but for a single one, whose trace stays on
// its screen.
bool scope_capture(ScpiLink& link, const InstrumentDesc& desc, const std::string& idn, const ScopeAsk& ask, const std::shared_ptr<const HwGate>& gate, const std::atomic<bool>& stop,
                   ScopeTrace* out, std::string* why);

// Of n samples (value(i)), those kept so that there are `most` at the most.
void scope_thin(u64 n, u64 most, const std::function<float(u64)>& value, ScopeChannel* out);

std::string scope_vcd(const ScopeTrace& t);
// "CH1 and CLK, 12000 samples each, 1 µs apart" and the like, for the user.
std::string scope_words(const ScopeTrace& t);

}  // namespace blit
