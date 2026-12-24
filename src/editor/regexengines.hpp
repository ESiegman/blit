#pragma once
// A pattern tried in several regular expression engines on the same text,
// and a page of what each found and where two of them differ. An engine is
// a row of regex_engines(): the real one, driven by a small program in its
// own language (or, PCRE2's, by blit itself: regexpcre2.cpp), which prints
// what regextest.hpp's Python prints. No engine is imitated; one that is
// not here is named, with what it needs.
#include <span>
#include <string>
#include <string_view>
#include <utility>
#include <vector>

#include "common.hpp"
#include "regextest.hpp"

namespace blit {

struct RegexEngine {
    const char* id;    // its folder's name
    const char* name;  // "PCRE2"
    std::vector<std::pair<const char*, std::string>> files;  // written into its folder
    // Shell scripts run in its folder, with $PY (the project's Python) and
    // $BLIT set. The first makes what the second runs, and may take a while
    // the first time (null: nothing to make); the second is given the files
    // with the pattern and the text. Besides regextest.hpp's lines they print
    // "v" and the engine's version, "w" and a note, "n" and what is to be
    // installed, "x" and why it stopped.
    const char* build = nullptr;
    const char* run = nullptr;
};
std::span<const RegexEngine> regex_engines();

// How an engine fared.
struct RegexOutcome {
    enum State : u8 { kRunning, kRan, kMissing, kStopped } state = kRunning;
    std::string version, note;
    std::string why;  // (kMissing: what it needs; kStopped: why)
    PyReRun run;
};
RegexOutcome regex_outcome(std::string_view out);

// blit --regex-pcre2 PATTERN-FILE TEXT-FILE: the pattern run by the system's
// PCRE2, a library loaded as it is needed.
int regex_pcre2_main(const char* pattern_file, const char* text_file);

// The page: each engine (outcomes are in regex_engines' order) with what it
// found, the places where they differ, then the matches of the first that
// has some.
std::string regex_engines_markdown(std::span<const RegexOutcome> outcomes, std::string_view pattern, std::string_view text, const std::string& path, u32 first_line);
// The same in a line: "5 engines: 2 answers".
std::string regex_engines_summary(std::span<const RegexOutcome> outcomes);

}  // namespace blit
