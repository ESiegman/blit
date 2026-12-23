#pragma once
// A trigger sequence (trigseq.hpp) in the form an analyser takes: Vivado's
// ILA as its trigger state machine's program, LiteScope as the script that
// loads its list of matches. Each analyser is a row of kAnalysers: what it
// can take, how it is written, and its own form tried on samples, so that
// what is tried is what the hardware will be given. Knows no window and no
// process: text out (the app's side is apptrig.cpp).
#include <span>
#include <string>
#include <string_view>
#include <utility>
#include <vector>

#include "common.hpp"
#include "trigseq.hpp"

namespace blit {

struct TrigForm {
    std::string text;                // the file
    std::string uses;                // of what it has: "2 of 16 states, 1 of 4 counters"
    std::vector<std::string> notes;  // what to know before using it
    // An analyser with a plain list of matches: each one's bits by probe
    // ("1x0x"), met one after another; and the state it is of.
    struct Match {
        std::string state;
        std::vector<std::pair<std::string, std::string>> bits;
    };
    std::vector<Match> matches;
};

struct TrigAnalyser {
    std::string_view key;     // "vivado", "litescope"
    std::string_view title;   // "Vivado's ILA"
    std::string_view ending;  // its file's: ".tsm"
    // Written for these probes (own: they are the analyser's own list, and
    // its names for them are used; else only their widths are known, and
    // the names are the sequence's). False, and why, for a sequence it cannot take.
    bool (*write)(const TrigSequence& s, std::string_view name, const std::vector<TrigSignal>& probes, bool own, TrigForm* out, std::string* why);
    // The form run on samples, as the analyser would.
    bool (*run)(const TrigSequence& s, const TrigForm& form, const TrigSamples& on, TrigRun* out, std::string* why);
};
std::span<const TrigAnalyser> trig_analysers();
const TrigAnalyser* trig_analyser(std::string_view key);

// LiteScope's list of its probes (the analyzer.csv its build writes), and
// how many samples it keeps (0: it does not say).
std::vector<TrigSignal> litescope_probes(std::string_view csv, u32* depth);

}  // namespace blit
