#pragma once
// What a change to many files (a rename, a code action, Replace in files,
// the #includes of a file moved) would do, to be looked over before it is
// done (apprefactor.cpp): each file's changes, the ones that touch the same
// lines together, each ticked or not; laid out as one diff with a checkbox
// per file and per change; and the workspace edit of what is still ticked.
// Nothing here reads a file or changes one: the texts are given.
#include <functional>
#include <string>
#include <string_view>
#include <vector>

#include "common.hpp"

namespace blit {

struct LspWorkspaceEdit;
struct LspTextEdit;

// An edit as bytes of the text it is made to.
struct PlanEdit {
    u64 start = 0, end = 0;
    std::string text;
    size_t from = 0;  // which of its file's edits it is
    bool operator==(const PlanEdit&) const = default;
};

// A file's edits as bytes of its text, in order (those at one place in the
// order given); one that is no range, or that overlaps one before it, is
// left out. And the text with them made.
std::vector<PlanEdit> plan_edits(std::string_view text, const std::vector<LspTextEdit>& edits, bool utf16);
std::string plan_made(std::string_view text, const std::vector<PlanEdit>& edits);
// And the other way: bytes of the text as a workspace edit's places (utf16 false).
std::vector<LspTextEdit> plan_places(std::string_view text, const std::vector<PlanEdit>& edits);

// One checkbox's: the edits that touch the same lines.
struct PlanChange {
    std::vector<size_t> edits;         // (of the workspace edit's file)
    u32 line = 0;                      // the first line it changes (from 0; what it adds goes before it when it takes none away)
    std::vector<std::string> was, now;  // the lines taken away, and those in their place
    bool on = true;
};

struct PlanFile {
    enum Kind : u8 { kText, kMake, kMove, kDelete };
    Kind kind = kText;
    std::string path, to;             // (to: kMove's)
    size_t from = 0;                  // which of the workspace edit's files it is (kText), or of its ops (the others)
    size_t text_from = ~size_t{0};    // (kMake: which of the files gives its text; ~0: none does)
    std::string at;                   // where its text is now (kText: a file moved first, where it was)
    std::string before;               // that text (kDelete: too, unless it is no text)
    std::vector<PlanChange> changes;  // (kText's, by line; a file made has its text as one)
    std::string cannot;               // why it cannot be changed (kText: shown, and never ticked)
    bool on = true;                   // (kMake, kMove, kDelete)
};

struct RefactorPlan {
    std::string title;
    std::vector<PlanFile> files;
};

// The plan of a workspace edit, all of it ticked. `read` gives a file's
// text as it is now (false, and why, when it cannot be changed: read only,
// not there).
using PlanReader = std::function<bool(const std::string& path, std::string* text, std::string* why)>;
RefactorPlan refactor_plan(const LspWorkspaceEdit& e, const std::string& title, const PlanReader& read);

// What is ticked of it as a workspace edit: a file not made has no edits;
// one not moved has its edits where it stays.
LspWorkspaceEdit refactor_ticked(const LspWorkspaceEdit& e, const RefactorPlan& plan);

// How much is ticked: changes (a file made, moved or deleted is one) and files.
struct PlanCount {
    size_t changes = 0, of_changes = 0, files = 0, of_files = 0;
    bool operator==(const PlanCount&) const = default;
};
PlanCount refactor_count(const RefactorPlan& plan);
// 1 when all of a file's changes are ticked, 0 when none is, 2 when some are.
int plan_file_state(const PlanFile& f);

// Ticked, or no longer: a change (what a file made holds goes with it), a
// file (change -1: unticked when all of it is ticked, else ticked whole),
// or everything (file -1).
void refactor_toggle(RefactorPlan& plan, i32 file, i32 change);

// The diff: a line of what is ticked, one of the keys, with more than one
// file a list of them (each with its checkbox and how many changes it has),
// then each file's heading and its changes, each with its checkbox, the lines taken away
// ("-") and those in their place ("+"), and two lines around them.
struct RefactorRow {
    i32 file = -1, change = -1;  // (change -1: the file's heading, or a line around a change)
    u32 line = ~0u;              // the file's line it is, or goes before (~0: none)
    u32 box = ~0u;               // the byte its checkbox starts at (~0: none on this row)
    bool listed = false;         // (a row of the list of files)
    bool heading() const { return file >= 0 && change < 0 && line == ~0u && !listed; }
};
struct RefactorText {
    std::string text;
    std::vector<u32> off;   // runs of colour: from off[i] on, style[i]
    std::vector<u8> style;  // (0 plain, 1 added, 2 taken away, 3 a heading, 4 quieter)
    std::vector<RefactorRow> rows;  // a row for each line of the text
};
RefactorText refactor_lay(const RefactorPlan& plan, const std::string& keys, const std::function<std::string(const std::string&)>& shown);
// The row of the next file's heading after row `at`, or of the one before it
// (from a row of the list, next is that file's own; before the first is the
// list, if there is one). -1: there is none.
i64 refactor_file_row(const std::vector<RefactorRow>& rows, size_t at, bool next);

}  // namespace blit
