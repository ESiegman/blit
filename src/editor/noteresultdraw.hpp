#pragma once
// The pictures of a note's live results (noteresult.hpp), kept as text so
// that they are drawn in the colours and at the width they are looked at in:
// a stretch of a waveform, its signals' changes over a ruler of time, and a
// plot, its chart (chart.hpp). Diagrams of their own (a ```noteresult fence,
// noteresultdraw.cpp).
#include <string>
#include <string_view>
#include <utility>
#include <vector>

#include "common.hpp"

namespace blit {

struct Chart;

struct NoteWaveRow {
    enum Kind : char { kBit = 'b', kValues = 'v', kNumbers = 'n' };  // a line up and down; words in boxes; a curve
    std::string name;
    Kind kind = kValues;
    // What it became, and when; the first is what it was at the start. (kBusy:
    // more changes than can be told apart, until the next.)
    std::vector<std::pair<u64, std::string>> changes;
};
constexpr const char* kNoteWaveBusy = "~";
struct NoteWaves {
    u64 from = 0, to = 0;
    u32 unit_mult = 1;   // (a unit of its time: unit_mult * 10^unit_exp seconds; Wave's)
    i32 unit_exp = -9;
    bool samples = false;  // (its times are samples' numbers)
    std::vector<NoteWaveRow> rows;
};
std::string note_waves_text(const NoteWaves& w);
bool note_waves_read(std::string_view text, NoteWaves* out);

std::string note_plot_text(const Chart& c);
bool note_plot_read(std::string_view text, Chart* out);

}  // namespace blit
