#pragma once
// Changes to files looked over one by one: each accepted or not, by itself,
// with its file's others, or with all of them, in one read-only page of
// text with buttons (the tests' expected files: goldenfiles.hpp; text
// brought back after a crash: apprecovery.hpp). Nothing here reads or writes
// a file: the two texts are given, and the text as decided so far is given
// back.
#include <functional>
#include <string>
#include <string_view>
#include <vector>

#include "common.hpp"

namespace blit {

struct PickChange {
    enum State : u8 { kAsked, kAccepted, kRejected };
    u32 line = 0;                       // the line of the text before it starts at (from 0)
    std::vector<std::string> was, now;  // its lines, each with its newline
    std::string label;                  // the part it is in, where the file has named ones (a snapshot)
    State state = kAsked;
};
struct PickFile {
    std::string path;
    std::string received;             // the file the new text is from ("": none of its own)
    std::string note;                 // said after its name
    bool there = true, stays = true;  // it is there; it would be, once accepted
    bool binary = false;              // (one change, the whole file: not text, or too much of it)
    std::string before, after;
    std::vector<PickChange> changes;
};
// Whether a line starts a named part of a file, and its name (null: files
// have no such parts).
using PickHeading = bool (*)(std::string_view line, std::string* name);

// One file's changes, each run of lines that differ (or each named part);
// none: the two are the same. (Null: there is no such file.)
PickFile pick_file(std::string path, const std::string* before, const std::string* after, PickHeading heading = nullptr);
// The file as decided so far, what is still asked as it was before (or,
// `asked`, as it would be); *there: whether there is one.
std::string pick_text(const PickFile& f, bool* there, bool asked = false);
size_t pick_asked(const PickFile& f);
// The whole file as a diff (one hunk, every line in it), whatever is decided.
std::string pick_diff(const PickFile& f, const std::string& name_before, const std::string& name_after);

struct PickRow {
    i32 file = -1, change = -1;  // (change -1: the file's heading)
    u32 line = ~0u;              // the line of the text before (~0: none)
};
struct PickButton {
    u32 row = 0, from = 0, to = 0;  // (bytes of that line of the text)
    i32 file = -1, change = -1;     // (file -1: all of them)
    bool accept = false;
};
struct PickPage {
    std::string text;
    std::vector<u32> off;   // runs of colour: from off[i] on, style[i]
    std::vector<u8> style;  // (0 plain, 1 added, 2 taken away, 3 a heading, 4 quieter)
    std::vector<PickRow> rows;
    std::vector<PickButton> buttons;
};
// What the page calls things.
struct PickWords {
    std::string file;                // "expected file"
    std::string reject, rejected;    // "Reject", "rejected"
    std::string fresh, gone;         // after the name of a file that is not there, and of one that would go
    std::string keys;                // its lines on the keys
    PickHeading heading = nullptr;
};
PickPage pick_page(const std::vector<PickFile>& files, const PickWords& words, const std::function<std::string(const std::string&)>& shown);
// The first row at or after `row` of a change still asked about, else the
// first one of all (-1: none is).
i64 pick_next(const std::vector<PickFile>& files, const std::vector<PickRow>& rows, size_t row);
// The first row of the change after the one at `row` (on: false: of the one
// before; -1: there is none).
i64 pick_step(const std::vector<PickRow>& rows, i64 row, bool on);

}  // namespace blit
