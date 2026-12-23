#pragma once
// Tests' expected files (golden files, snapshots) that no longer match what
// the tests make, to be looked over and accepted or not
// (apptestgolden.cpp). Two ways to know what a test made instead: a file it
// left beside the expected one (ApprovalTests' x.received.txt, insta's
// x.snap.new, x.actual), or the tests run once more told to write their
// expected files, as each runner has a way to, the files then put back as
// they were. Then each file's changes, one by one accepted or rejected.
// Nothing here reads a file or runs a thing: the texts are given, and what
// is run is given back as a script.
#include <functional>
#include <string>
#include <string_view>
#include <vector>

#include "common.hpp"

namespace blit {

// ------------------------------------------------- what a test left beside

// The files that may be the expected one of a file a test wrote, likeliest
// first ("a/x.received.txt": "a/x.approved.txt", ...); none: its name says
// nothing of the kind. *fresh: which of them is it when none is there yet
// (-1: such a file is no test's then).
std::vector<std::string> golden_expected_of(const std::string& path, int* fresh);
// What such a file has, as the expected one would (insta's note of where it
// was asserted, which its own tool takes out, is not in it).
std::string golden_received_text(const std::string& path, std::string text);
// The files under the folder it is run in that a test may have left (sh).
std::string golden_received_sh();

// ------------------------------------------------- the tests told to write

// The options among a runner's --help that have it write its expected files
// ("--snapshot-update", "--update-goldens", "--force-regen"): one that takes
// a value is not.
std::vector<std::string> golden_options(std::string_view help);
// The environment variables a project's own tests look at for that, in lines
// of its code that read one: getenv("UPDATE_GOLDEN").
std::vector<std::string> golden_variables(std::string_view lines);
// The lines of code under a folder that read the environment (sh).
std::string golden_variables_sh();

// The words of test.golden_update: "NAME=value" before a command, the others after it.
struct GoldenWords {
    std::vector<std::string> env, args;
    bool empty() const { return env.empty() && args.empty(); }
};
GoldenWords golden_words(std::string_view typed);

// `run` (a shell's command) run in the folder `root`, the expected files it
// changes kept in the folder `work` (old/ and new/, and `changes`: a line
// each) and put back as they were, even when it is stopped. Those are the
// files whose names or folders say so (golden, snapshots, expected, ...),
// `globs`, and any file git has that the run changed.
std::string golden_trial_sh(const std::string& root, const std::string& work, const std::vector<std::string>& globs, const std::string& run);
struct GoldenTouched {
    char how = 'M';    // 'M' changed, 'A' new, 'D' deleted
    std::string path;  // (from the folder)
};
std::vector<GoldenTouched> golden_touched(std::string_view changes);

// ------------------------------------------------- the changes, looked over

struct GoldenChange {
    enum State : u8 { kAsked, kAccepted, kRejected };
    u32 line = 0;                       // the expected file's line it starts at (from 0)
    std::vector<std::string> was, now;  // its lines, each with its newline
    std::string label;                  // the snapshot it is in, where the file has many
    State state = kAsked;
};
struct GoldenFile {
    std::string path;                 // the expected file
    std::string received;             // the file the test left ("": the tests were run to write it)
    bool there = true, stays = true;  // it is there; it would be, once accepted
    bool binary = false;              // (one change, the whole file)
    std::string before, after;
    std::vector<GoldenChange> changes;
};
// One file's changes; none: the two are the same.
GoldenFile golden_file(std::string path, std::string received, const std::string* before, const std::string* after);
// The expected file as decided so far (what is still asked, as it was);
// *there: whether there is one.
std::string golden_text(const GoldenFile& f, bool* there);
size_t golden_asked(const GoldenFile& f);

struct GoldenRow {
    i32 file = -1, change = -1;  // (change -1: the file's heading)
    u32 line = ~0u;              // the expected file's line (~0: none)
};
struct GoldenButton {
    u32 row = 0, from = 0, to = 0;  // (bytes of that line of the text)
    i32 file = -1, change = -1;     // (file -1: all of them)
    bool accept = false;
};
struct GoldenPage {
    std::string text;
    std::vector<u32> off;   // runs of colour: from off[i] on, style[i]
    std::vector<u8> style;  // (0 plain, 1 added, 2 taken away, 3 a heading, 4 quieter)
    std::vector<GoldenRow> rows;
    std::vector<GoldenButton> buttons;
};
GoldenPage golden_page(const std::vector<GoldenFile>& files, const std::string& keys, const std::function<std::string(const std::string&)>& shown);

}  // namespace blit
