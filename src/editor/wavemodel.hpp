#pragma once
// A golden model against a design ("Waves: compare with a model…"): the
// inputs a signal was made from, sampled at the clock as the design's
// registers take them, given to a function in Python or MATLAB (or Octave),
// or a file of the numbers it gave; what it gives lined up with the signal
// and drawn over its plot, and the error between the two in a row of its
// own. The line it is said in (wavescript.hpp):
//
//   model models/fir.py in=tb.x out=tb.y clk=tb.clk format=Q1.15
//
//   in=         the inputs, one argument each (left out: the function takes none)
//   in_valid=   a sample is taken only where this is 1 at the edge; out_valid= the same for out
//   format=     how the bits are read: Q1.15, UQ0.8, signed, unsigned, float; in_format= the inputs', where they differ
//   delay=      how many samples the design is behind the model (left out: the delay that fits best)
//   tol=        how large an error may be, in the last bit's worth (a real's: as it is)
//
// Another run of the design can be what it is compared with in a model's
// place (wavecompare.hpp).
//
// Knows no window and starts nothing (appwavescript.cpp does).
#include <stop_token>
#include <string>
#include <string_view>
#include <vector>

#include "common.hpp"
#include "timeline.hpp"
#include "wavescript.hpp"
#include "waveview.hpp"

namespace blit {

struct Wave;

// What a model's file is, by its name.
enum class WaveModelKind : u8 { kPython, kMatlab, kNumbers, kNone };
WaveModelKind wave_model_kind(std::string_view file);

// "Q1.15", "UQ4.4", "signed", "unsigned", "float" for a signal of `width` bits.
bool wave_format_named(std::string_view text, u32 width, WaveFormat* out, std::string* why);
std::string wave_format_name(const WaveFormat& f, u32 width);
// Whether two formats read the same number from the same bits.
bool wave_same_numbers(const WaveFormat& a, const WaveFormat& b);

// The samples of a line's signals. Hold the wave's lock shared. `as`: how
// out's bits are read, whatever its width (null: as the line says).
struct WaveModelTaken {
    std::vector<std::vector<double>> inputs;  // one each, as numbers (NaN: x or z)
    bool whole = false;                       // (whole numbers all)
    std::vector<double> out;
    std::vector<u64> from;  // when each of out's began to hold (as it changed, else the clock's edge before the one it was taken at)
    u64 end = 0;            // when the last one ends
    u32 out_var = 0;
    std::string out_path, script;  // (script: what it is compared with, in words)
    WaveFormat format;
    double step = 0;        // the last bit's worth (0: a real, or a float)
    bool cut = false;       // (there were more edges than are looked at)
    // Compared with another run's samples, not a model's: that run may be
    // the one behind (a delay below 0), and a sample known in one of the
    // two only is counted, and said.
    bool run = false;
};
bool wave_model_take(const Wave& w, const WaveLine& l, WaveModelTaken* out, std::string* why, const std::stop_token& stop = {}, const WaveFormat* as = nullptr);

// A model's numbers against those samples. (Of the wave only its unit of
// time is read: no lock is needed once it has its header.)
struct WaveModelGot {
    Lane model{LaneKind::kReal, 64}, error{LaneKind::kReal, 64};
    i64 delay = 0;     // samples the design is behind it (below 0: ahead, of a run)
    u64 compared = 0, over = 0;
    u64 unknown = 0;   // (known in one of two runs only)
    double worst = 0, rms = 0, snr = 0;
    u64 worst_at = 0, over_at = 0, unknown_at = 0;
    double lo = 0, hi = 0;  // the model's own lowest and highest
    std::string said;  // in words
};
bool wave_model_compare(const Wave& w, const WaveModelTaken& t, const std::vector<double>& model, const WaveLine& l, WaveModelGot* out, std::string* why, const std::stop_token& stop = {});

// A first line for a model, its signals guessed from the row chosen (`var`:
// the output) and its scope's names. Hold the wave's lock shared.
WaveLine wave_model_guess(const Wave& w, const std::string& what, i64 var, const WaveFormat& row);

// A model's numbers in a file: one after another (commas or blanks between,
// comments and a heading passed over), or bits in hex where it is a
// memory's (.hex, .mem), read in `f`.
bool wave_model_numbers(std::string_view text, std::string_view file, const WaveFormat& f, u32 width, std::vector<double>* out, std::string* why);

// The inputs as a file has them, a sample a line, their numbers side by side.
std::string wave_model_columns(const std::vector<std::vector<double>>& inputs);
// What MATLAB, or Octave, is given to run: the function of `file` called on
// the columns of the numbers in `in`, what it gives written into `out`.
std::string wave_model_statement(const std::string& file, size_t inputs, const std::string& in, const std::string& out);
// Whether a .m file's code is a function (a script has nothing to give back).
bool wave_m_function(std::string_view text);

}  // namespace blit
