#pragma once
// A note's live results read (noteresult.hpp): the newest build and test run
// of a project from its Recent Runs feed (runfeed.hpp), its FPGA builds'
// timing (fpgahistory.hpp), a data file's columns, a dump's signals; each
// kept in the notes folder as it is read, and shown from there where the
// project or the file is not on this machine. Nothing is ever run, nothing is
// asked of another machine, and a project's state is only read. A worker's calls.
#include <memory>
#include <stop_token>
#include <string>
#include <string_view>
#include <utility>
#include <vector>

#include "notefolders.hpp"
#include "noteresult.hpp"

namespace blit {

struct Wave;

// Where the results of a notes folder are kept: attachments/results in it.
std::string note_results_folder(const std::string& notes);

// Whose results: a notes folder, and why nothing outside it is read for its
// notes ("": it is). What is read is kept in the folder, which others may
// have too: so a note of a folder that may not link out (notefolders.hpp)
// shows what is kept there, and of what is in the folder itself.
struct NoteResultHome {
    std::string folder, shut;
    NoteResultHome() = default;
    NoteResultHome(std::string path) : folder(std::move(path)) {}
    bool operator==(const NoteResultHome&) const = default;
};
NoteResultHome note_result_home_of(const NoteFolders& folders, std::string_view place);

// The result a block asks for, as it is to be shown now. (`keep`: what is new
// is kept; not for a notes folder that is only looked at.)
NoteResultShown note_result_get(const std::string& block, const NoteResultHome& notes, bool keep, std::stop_token stop);

// A run a result can be frozen at.
struct NoteResultRun {
    i64 at = 0;
    std::string said;  // "Dec 23 2026, 14:05:10: ok, 12.3 s, commit 1a2b3c4d5e"
};
std::vector<NoteResultRun> note_result_runs(const std::string& block, const NoteResultHome& notes);

// The files and folders whose changes can make it another.
std::vector<std::string> note_result_watched(const std::string& block, const NoteResultHome& notes);

// What a project has to show: its tasks' builds, tests and timing, the last run first.
struct NoteResultFound {
    NoteResultAsk ask;
    std::string said;
};
std::vector<NoteResultFound> note_results_of(const std::string& project);

// The whole path of what a block names: "~/..." is in the home folder.
std::string note_result_path(const std::string& path);
// And a whole path as a block has it, "~" for the home folder.
std::string note_result_home(const std::string& path);
// A picture's file, which a "plot:" shows as it is.
bool note_result_picture(std::string_view path);

// A signal of a dump as a block names it: "tb.count (unsigned)", and a time
// of it; and a time read ("100 ns", "100": the dump's own units). Hold the
// wave's lock shared.
std::string note_wave_time(const Wave& w, u64 t);
bool note_wave_time_read(const Wave& w, std::string_view s, u64* out);

}  // namespace blit
