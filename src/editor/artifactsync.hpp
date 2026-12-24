#pragma once
// What a build on another machine made, brought here: a project there says
// in its .blit/sync.toml which files come back (its programs, its
// bitstreams), and those whose bytes differ from the copies here are copied
// into a folder on this machine that mirrors the project's, where a board
// plugged in here is flashed from. A file is the same when its SHA-256 is:
// never by its time or its size, as two machines' clocks differ. What was
// copied is read back against the sum it had there before it takes its
// place, and what is no longer made there (or that no rule names any more)
// is taken away here, so that the folder never holds an older build's.
//
// How a machine is reached is fsio.hpp's to know (ssh, a container, a pod);
// what it sums files with, a row of a table in artifactsync.cpp.
// appartifacts.cpp fetches after a build, appflash.cpp before a flash.
#include <map>
#include <span>
#include <stop_token>
#include <string>
#include <string_view>
#include <vector>

#include "common.hpp"

namespace blit {

// The rules, from the project's folder.
inline constexpr const char* kSyncRules = ".blit/sync.toml";

// A [[files]] table: which files (globs from the project's folder, as
// .gitignore has them: one with no slash is of any folder), and which of
// those not.
struct SyncRule {
    std::vector<std::string> paths, except;
};
struct SyncRules {
    bool set = false;      // the project has the file
    std::string to;        // the folder here they go into, as written ("": blit's own for the project)
    bool here = false;     // flash = "here": the project's boards are plugged into this machine
    bool every_task = true;          // fetched after every task that goes well,
    std::vector<std::string> after;  // or after these alone (none: only when asked)
    std::vector<SyncRule> files;
    std::string problem;   // what is wrong with the file ("": nothing)
};
// .blit/sync.toml's text read.
SyncRules sync_rules(std::string_view text);
// Whether a file (its path from the project's folder) comes back.
bool sync_wants(const SyncRules& rules, std::string_view rel);
// Whether they are fetched once a task has gone well (its name, its kind:
// a flash makes nothing to fetch).
bool sync_after(const SyncRules& rules, std::string_view task, std::string_view kind);
// What a new .blit/sync.toml says: each of its keys, explained.
std::string sync_template();

// A path from the project's folder made plain ("./build//x": "build/x");
// "" for one that is outside it, or blit's own there.
std::string sync_path(std::string_view rel);

// The folder on this machine that the files of the project at `root`
// (ssh://host/...) go into, a whole path; "" when there is nowhere.
std::string sync_folder(const std::string& root, const SyncRules& rules);

// The lines for sh, run in the project's folder there, that list the files
// that could be wanted (only the folders the rules' paths begin with are
// walked), and what they printed; false: cut short, or not run.
std::string sync_list_command(const SyncRules& rules);
bool sync_list_read(std::string_view out, std::vector<std::string>* files);
// Those that sum these files, and the sums by file (one that is not there
// has none). `none`: the machine has no tool to sum them with.
std::string sync_sums_command(std::span<const std::string> files);
bool sync_sums_read(std::string_view out, std::map<std::string, std::string>* sums, bool* none);

// What blit fetched into a folder: from which project, and each file's sum;
// asked: fetched for a flash, not because a rule names it (kept up to date
// with the rest from then on).
struct SyncHad {
    struct File {
        std::string sum;
        bool asked = false;
    };
    std::string from;
    std::map<std::string, File> files;
};
bool sync_had_read(std::string_view json, SyncHad* out);
std::string sync_had_text(const SyncHad& had);

// What is to be done: `there` the sums of the files wanted, `here` those of
// the files of the same names (and of `had`'s) in the folder now.
struct SyncPlan {
    std::vector<std::string> copy, same, remove;
    std::string why;  // it cannot be: a file here that blit did not put there is in the way
};
SyncPlan sync_plan(const std::map<std::string, std::string>& there, const SyncHad& had, const std::map<std::string, std::string>& here);

// The files brought up to date here (a worker's call, one at a time
// whichever thread asks): those the rules name, and `also`, which must be
// there. When `why` says why not, no file is half written, but the folder
// may hold an older build's files: nothing is to be flashed from it.
struct SyncDone {
    std::string why, folder;
    std::vector<std::string> copied, removed;
    u32 same = 0;
};
SyncDone sync_fetch(const std::string& root, const SyncRules& rules, const std::vector<std::string>& also, std::stop_token stop);
// It in words: "Fetched 2 files from box: build/fw.elf and build/top.bit (3 unchanged)".
std::string sync_said(const SyncDone& done, std::string_view host);

}  // namespace blit
