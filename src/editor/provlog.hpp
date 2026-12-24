#pragma once
// The provenance log (appprov.cpp keeps it, the runs table of the project's
// state.db, blitstate.hpp): each run written as a line of JSON, and read back.
#include <string>
#include <string_view>
#include <vector>

#include "common.hpp"

namespace blit {

// A file a run read or wrote: its path, its content's hash, its size.
struct ProvFile {
    std::string path, hash;
    u64 size = 0;
};

// A run, as the provenance log keeps it: what ran, where, at which commit
// (and whether the tree had changes), its outcome, its time, its files.
struct ProvRun {
    std::string name, cmd, dir, commit, variants;
    bool dirty = false;
    int status = 0;
    i64 started = 0, ended = 0;
    std::vector<ProvFile> inputs, written;
};

// A command's words, quotes taken off; output: one the command names as
// what it writes ("-o app", "--output x.csv", "of=disk.img", "> log").
struct ProvWord {
    std::string text;
    bool output = false;
};
std::vector<ProvWord> prov_words(std::string_view cmd);

// Whether a file a command names, changed while it ran, is one it read (a
// script or a source, edited meanwhile) and not one it wrote: by its name
// and how it starts.
bool prov_is_source(std::string_view path, std::string_view head);

// A run as a line of the log (JSON), as prov_runs_read reads it back.
std::string prov_line(const ProvRun& r);

// The log's lines, each a run; a line that is not one left out.
std::vector<ProvRun> prov_runs_read(const std::string& text);

}  // namespace blit
