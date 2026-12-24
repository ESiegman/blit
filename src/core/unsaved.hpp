#pragma once
// The text of tabs with changes not saved, kept on disk while blit runs so
// that a crash, a kill or a power cut loses none of it (App::session_save
// writes them, App::snap_restore brings them back).
//
// They are in a folder: one for each project folder, one for the windows
// with none. Every blit running (a run) writes only files of its own there:
// each text in RUN.N, and RUN.list, which says of each text whose it is. So
// two blits on one folder keep out of each other's way. A run holds a file
// of its own locked for as long as it goes on (RUNS/RUN), and the system
// lets go of that lock however it ends: a list whose run no longer goes on
// is what a crash left, and the next blit there takes it over
// (unsaved_left). It lets go of the files it took only once its own list,
// with those texts in it, is on disk.
#include <set>
#include <span>
#include <string>
#include <string_view>
#include <vector>

#include "buffer.hpp"
#include "common.hpp"

namespace blit {

// One text kept.
struct UnsavedText {
    std::string name;  // its file, in the folder
    std::string path;  // the file it is of ("": a new one)
    u64 line = 0, col = 0;  // where the cursor was
    i64 stamp = 0;  // the change time of that file as the text was kept (0: not there)
};

// This blit's name among those running, its file in `runs` made and locked
// the first time (and those of runs that have ended taken away).
const std::string& unsaved_run(const std::string& runs);
// Whether a run still goes on: this one, or another whose file is locked.
bool unsaved_running(const std::string& runs, const std::string& run);

// A list as text, a line each ("snap", the file, the line, the byte in it,
// the change time, the path), and one line of it read.
std::string unsaved_line(const UnsavedText& t);
bool unsaved_line_read(std::string_view line, UnsavedText* out);

// What runs that have ended left in the folder: their texts, and the names
// of all their files (*files), to take away once the texts are kept anew.
// `named`: the texts the folder's session itself names, as blits before
// there were lists had it (PID-N).
std::vector<UnsavedText> unsaved_left(const std::string& folder, const std::string& runs, const std::vector<UnsavedText>& named, std::set<std::string>* files);

// A text written (its pieces, one after another), or the run's list (none
// for an empty one), whole or not at all, and on the disk before the file
// takes its name. False with *why.
bool unsaved_write(const std::string& folder, const std::string& name, std::span<const Piece> pieces, std::string* why);
bool unsaved_list_write(const std::string& folder, const std::string& run, const std::string& list, std::string* why);
// This run's texts not in `keep` taken away, the files in `taken`, and what
// a run that has ended was in the middle of writing; the folder too, once
// there is nothing in it.
void unsaved_clean(const std::string& folder, const std::string& runs, const std::set<std::string>& keep, const std::set<std::string>& taken);

}  // namespace blit
