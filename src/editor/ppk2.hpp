#pragma once
// A Nordic PPK2 through blit's own helper, blit_ppk2.py (its text is in
// ppk2.cpp): written out and started here for whoever measures with one
// (the power trace, appppk2.cpp; a hardware test, hwlink.hpp), and its
// samples read as they come. ppk2-api is GPL-2.0: the helper runs in a
// process of its own, with a Python of blit's own venv, never linked.
#include <string>
#include <string_view>
#include <vector>

#include "common.hpp"

namespace blit {

struct Ppk2Ask {
    std::string out = "-";  // the VCD it writes ("-": its standard output, what it says then on its errors)
    std::string port;       // "" the one that is plugged in
    bool source = false;    // it powers the board (else it measures one powered on its own)
    int mv = 3300;          // at so many millivolts
    int rate = 0;           // samples a second (0: its own, 10,000)
};
// The helper written to ~/.local/share/blit/ppk2 and the command that runs
// it. False, and why; `missing`: because its Python packages are not
// installed ("blit-ppk2:python", missing.hpp).
bool ppk2_command(const Ppk2Ask& ask, std::vector<std::string>* argv, std::string* why, bool* missing);

// Samples over one stretch of time, as numbers: what a script measures.
struct PowerWindow {
    u64 samples = 0;
    double from = 0, to = 0;  // seconds, of the meter's own time
    double lowest = 0, highest = 0;  // microamps
    double charge = 0;               // microcoulombs (microamps x seconds)
    std::string times, currents;     // f64 seconds from the first, f32 microamps: one each a sample, as many as kept
    bool cut = false;                // (more samples than are kept: the figures above have them all)
    static constexpr size_t kMostKept = 8'000'000;
    double seconds() const { return to - from; }
    double mean() const { return seconds() > 0 ? charge / seconds() : 0; }
};

// The helper's VCD read as it comes, and the stretch asked for kept.
class Ppk2Reader {
public:
    // More of it, come at `now` (seconds, any steady clock).
    void feed(std::string_view vcd, double now);
    bool begun() const { return begun_; }  // a sample has come
    // A stretch from `now` on: what was measured from then until end(now),
    // by when each sample was taken, not when it came. done() once samples
    // from after the end have come (or none has for a while).
    void begin(double now);
    void end(double now);
    bool done(double now) const;
    const PowerWindow& window() const { return w_; }
    PowerWindow take();

private:
    std::string part_;      // (a line not whole yet)
    bool head_ = true, begun_ = false;
    double t_ = 0, a_ = 0, b_ = 0;  // the sample being read: its time, its mean and lowest
    double last_ = -1;      // the time of the one before it
    double lag_ = -1;       // how long after it was taken a sample comes, at least (its own clock's start as this clock has it)
    double from_ = -1, to_ = -1, came_ = 0;
    PowerWindow w_;
};

}  // namespace blit
