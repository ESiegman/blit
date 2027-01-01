#pragma once
// Rows of a wave tab that a script makes: a signal's values said by a
// function in Python or Lua ("Waves: translate with a script…"), and what
// it shares with the other rows made from a file (a model's, wavemodel.hpp;
// a timing simulation's log, timinglog.hpp) or from another run of the
// design (wavecompare.hpp). Each is a line of text kept
// with the view, as a protocol decoder's is (wavedecode.hpp): the kind,
// what is run or read, then key=value words.
//
//   translate riscv sig=tb.dut.ir
//   translate tools/packets.py:header sig=tb.valid,tb.data
//   model models/fir.py in=tb.x out=tb.y clk=tb.clk format=Q1.15
//   timing sim/timing.log
//   run kept out=tb.y clk=tb.clk format=Q1.15
//
// A translator is asked once for each value a signal takes, however often
// it takes it. What is here knows no window and starts nothing: it says
// what is to be asked, and makes the row of what was answered; the app
// (appwavescript.cpp) runs Python and Lua.
#include <memory>
#include <string>
#include <string_view>
#include <utility>
#include <vector>

#include "common.hpp"
#include "timeline.hpp"
#include "timinglog.hpp"
#include "wavedecode.hpp"
#include "waveview.hpp"

namespace blit {

struct Wave;
struct WaveRunCompared;

struct WaveLine {
    enum Kind : u8 { kTranslate, kModel, kTiming, kRun } kind = kTranslate;
    std::string what;  // a script's name or path ("fir.py", ":function" after it), a log's; "kept": the run kept to compare
    std::vector<std::pair<std::string, std::string>> args;
    std::string get(std::string_view key) const;
    void set(std::string_view key, std::string value);
    // What is after `what`'s last ':' ("" none), and what is before it.
    std::string function() const;
    std::string file() const;
};
// Whether a view's line is one of these (else a decoder's, or a virtual signal's).
bool wave_line_is(std::string_view text);
// A word with a blank in it is written in quotes ("my log.txt").
bool wave_line_parse(std::string_view text, WaveLine* out, std::string* why);
std::string wave_line_text(const WaveLine& l);
// Its signals' names (sig=, in=, out=, clk= ...) written whole, as resolved
// from `scope`; false, and why, for one the dump has not got. Hold the
// wave's lock shared.
bool wave_line_whole(const Wave& w, WaveLine* l, const std::string& scope, std::string* why);
// The signals a word names ("tb.a,tb.b"): their variables; false, and why.
bool wave_line_vars(const Wave& w, const WaveLine& l, std::string_view key, std::vector<u32>* out, std::string* why);

// ---------------------------------------------------------------- translators

// What a translator said of a value.
struct WaveSaid {
    enum Kind : u8 { kNothing, kText, kNumber } kind = kNothing;
    std::string text;
    double number = 0;
};

// The values the signals of a line take: `keys` each different one, once, as
// the script is given it (a word a signal, tabs between), and `row` the
// times the values change with which key each is. A word is 0x.. for bits,
// b10xz for bits with an x or a z, r1.5 for a real, "..." for a string,
// - for no value yet.
struct WaveValues {
    std::vector<std::string> keys;
    std::vector<std::pair<u64, u32>> row;
};
inline constexpr size_t kWaveMostValues = 1u << 20;  // (different ones)
bool wave_values(const Wave& w, const std::vector<u32>& vars, WaveValues* out, std::string* why);
// Whether a key has an x or z in it (which a translator is not asked, unless it says it takes them).
bool wave_key_unknown(std::string_view key);
// The row those answers make: numbers alone are a real's lane (it can be
// drawn as a plot), else text.
Lane wave_said_lane(const WaveValues& v, const std::vector<const WaveSaid*>& said);

// ---------------------------------------------------------------- what is asked, and answered

struct WaveSignalInfo {
    std::string name;  // its path
    u32 width = 1;
};
struct WaveScriptAsk {
    WaveLine line;
    std::vector<WaveSignalInfo> signals;
    std::vector<std::string> keys;             // (a translator's)
    std::vector<std::vector<double>> inputs;   // (a model's: each input's samples)
    bool whole = false;                        // (they are whole numbers)
    WaveFormat format;                         // (a file of a model's numbers: how its bits are read)
    u32 width = 0;
};
struct WaveScriptAnswer {
    std::string why;                 // "" it was answered
    std::vector<WaveSaid> said;      // (one a key)
    std::string warning;             // (some keys failed: the first one's error)
    std::vector<double> samples;     // (a model's)
    std::shared_ptr<const std::vector<TimingViolation>> violations;
    std::shared_ptr<WaveRunCompared> compared;  // (with the run kept)
};

// The program Python is given (python3 -c TEXT), its arguments (the script's
// path, the function's name or "") and its standard input, and what it
// wrote read back. Its own prints go to its standard error, so what a
// script prints breaks nothing.
extern const std::string_view kWavePython;
std::string wave_python_input(const WaveScriptAsk& a);
bool wave_python_output(std::string_view out, const WaveScriptAsk& a, WaveScriptAnswer* answer);

// A new translator's file, for someone who has none yet.
std::string wave_translator_example();

}  // namespace blit
