#pragma once
// A Python program watched from inside as it runs, by a runner of blit's
// own (pyrun/blit_pyrun.py, run by the project's Python in the program's
// place): each line's time through line_profiler; what each thread waited
// for (the interpreter lock, another lock, a core, a call) and which
// extension modules need the interpreter lock; and the objects still held
// when it ended, by what holds them, with the reference cycles it made.
// What the runner writes (JSON) read into a profile and into reports.
#include <string>
#include <string_view>

#include "common.hpp"

namespace blit {

struct Profile;

// The runner: `python THIS lines|waits|objects OUT.json PROGRAM|-m MODULE [ARGS...]`.
std::string_view pyrun_helper();

// Its threads' waits for the interpreter lock and for other locks as a
// profile: a lane a thread, each stack under what it waited for.
bool pyrun_waits_profile(std::string_view text, Profile* out, std::string* why);

// The waits as a page: what each thread did, who held the interpreter lock
// while others waited, where they wait, and what stands in the way of
// running without that lock. (prefix: before each file's path in the links,
// "ssh://host" for another machine's.) "": not what the runner writes.
std::string pyrun_waits_markdown(std::string_view text, std::string_view program, std::string_view prefix = {});

// The objects still held at the end as a page: which variables hold the
// most, each kind of object with where it was made and what keeps it, and
// the reference cycles.
std::string pyrun_objects_markdown(std::string_view text, std::string_view program, std::string_view prefix = {});

// Either report in one line, for the status line.
std::string pyrun_summary(std::string_view text);

}  // namespace blit
