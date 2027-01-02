#pragma once
// A long refactor's plan, kept in the repository (refactors/NAME.toml, or
// .blit/refactors/NAME.toml): its steps, each the files it covers and what
// is searched for in them (an old name, a call, a pattern, files that lack
// something or are to go), so that what is left is counted, not written
// down. The plan read, a line of it changed (a step noted as finished), a
// first plan written from a name's uses, and the "Refactors" tab's lines.
// Pure: refactorcount.hpp counts, apprefactorsteps.cpp shows it.
#include <optional>
#include <set>
#include <string>
#include <string_view>
#include <utility>
#include <vector>

#include "common.hpp"

namespace blit {

struct RefactorStep {
    std::string name, why;
    std::vector<std::string> files, exclude;  // globs from the project's folder, as the search in files takes them (no files: all)
    // What is left is counted from these, all of a step's added up: whole
    // words and pieces of text, in the case they are written in, patterns
    // in Vim's syntax, and the files that have none of `lacks`.
    std::vector<std::string> words, texts, patterns, lacks;
    std::optional<std::string> to;  // the new text in their place (a pattern's: as :s takes it), where the plan names one
    bool gone = false;      // the files themselves are to go: each still there counts
    i64 was = -1;           // how many there were at the start (-1: not said)
    std::string done;       // the day it was finished, or anything said there ("": it is not)
    u32 line = 0;           // its [[step]], from 1
    bool counted() const { return gone || !words.empty() || !texts.empty() || !patterns.empty() || !lacks.empty(); }
    bool replaces() const { return !words.empty() || !texts.empty() || !patterns.empty(); }  // it searches for text, which another can replace
    std::string key() const;  // what it counts, as one text: two that differ count anew
};
struct RefactorMistake {
    u32 line = 0;
    std::string why;
};
struct RefactorLongPlan {
    std::string path;  // from the project's folder
    std::string name, why;
    std::vector<RefactorStep> steps;  // (the plan's own `exclude` is in each)
    std::vector<RefactorMistake> mistakes;
};
// Where plans are kept, from the project's folder; whether a path from there is one's.
inline constexpr std::string_view kRefactorFolders[] = {"refactors", ".blit/refactors"};
bool refactor_plan_path(std::string_view rel);
// False: it could be read, and is no plan (it has no [[step]]).
bool refactor_read(std::string_view text, RefactorLongPlan* out);
// The plan's text with a step's `done` or `was` set to a value as TOML
// writes it ("": taken out), the rest of it as it was. "": it could not be
// (the step is not a [[step]] of its own, or the file has a mistake).
std::string refactor_set(std::string_view text, size_t step, std::string_view key, std::string_view value);

// A string as TOML writes it. And why `to` cannot be a step's new text ("":
// it can): a word or a text it searches for is in it.
std::string refactor_quoted(std::string_view s);
std::string refactor_to_wrong(const RefactorStep& s, std::string_view to);
// What a step searches for, in a few words ("Widget and 2 more"), and the
// title of its replacement ("Replace Widget with Panel: The core").
std::string refactor_searched(const RefactorStep& s);
std::string refactor_title(const RefactorStep& s);

// What is left of a step.
struct RefactorPlace {
    std::string path;       // from the project's folder
    u32 line = 0, col = 0;  // from 0
    u32 len = 0;            // the match's bytes (0: a pattern's, or the whole file)
    u32 count = 1;          // how many start on the line
    std::string text;       // the line ("": it is the file that is meant)
    std::string what;       // what was found: the word, the text, the pattern
};
struct RefactorLeft {
    size_t files = 0;       // files it covers
    size_t with = 0;        // those with something left
    u64 left = 0;
    std::vector<RefactorPlace> places;  // by file and line
};
enum class RefactorState : u8 {
    kOpen,     // something is left (or, ticked by hand, it is not ticked)
    kNothing,  // nothing is left, which its plan does not say yet
    kDone,
    kBack,     // it was finished, and there is something left again
    kNoFiles,  // its files match none
};
RefactorState refactor_state(const RefactorStep& s, const RefactorLeft& l);
// "Widget", or "a file that lacks x.h": what a place left is.
std::string refactor_said(const RefactorPlace& p);

// A plan to start from: a step for each part of the project that has uses
// of `name` (files: each file's path and its uses), and a last one that
// holds everywhere. exclude: globs whose files were left out of it. to: the
// new text, if it is known.
std::string refactor_start(const std::string& name, const std::vector<std::pair<std::string, u64>>& files, const std::vector<std::string>& all, const std::vector<std::string>& exclude,
                           const std::optional<std::string>& to = {});
// The name of its file, without the ending ("old_api" -> "old-api").
std::string refactor_file_name(const std::string& name);

// The tab: every plan with its steps, the files left under those opened.
struct RefactorLongRow {
    enum Kind : u8 { kNone, kPlan, kStep, kPlace };
    Kind kind = kNone;
    size_t plan = 0, step = 0, place = 0;
};
struct RefactorPage {
    enum Ink : u8 { kPlain = 0, kGood = 1, kBad = 2, kHead = 3, kQuiet = 4, kWarn = 5 };
    std::string text;
    std::vector<u32> off;
    std::vector<u8> style;
    std::vector<RefactorLongRow> rows;  // each line's
};
// left[plan][step]. turned: the steps ({plan's path, step's name}) opened or
// shut by hand, against what they are at first (open: the first with
// something left, and those that came back).
RefactorPage refactor_page(const std::vector<RefactorLongPlan>& plans, const std::vector<std::vector<RefactorLeft>>& left, const std::set<std::pair<std::string, std::string>>& turned);

}  // namespace blit
