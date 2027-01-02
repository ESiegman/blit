#pragma once
// The builds kept of a project's programs, to compare a later one with
// (appbinearlier.cpp offers them): each as its program is, with the symbols
// and debug information it has, and the linker's map made with it, at the
// commit its sources were.
//
// Each is a folder in the project's "builds" (fsio.hpp's project_state_here:
// in blit's own folder on this machine), made under another name and put in
// its place once it is whole, so that one cut short is never listed:
//
//   20270101-142233-01/build.json   what it is of (KeptBuild), its version
//   20270101-142233-01/fw.elf       the program, by its own name
//   20270101-142233-01/fw.map       the linker's map, by the program's
//
// Of each program's builds at one commit the last is kept, and of those with
// changes no commit has (or outside git) the last ten that differ. Most are
// built before they are committed: what was changed is kept with one, and
// once a commit holds just that, the build is of that commit
// (sourcestate.hpp). All of a project's take so much at most
// (build.kept_mb): first those of no commit go, the oldest first, then the
// oldest commits'.
//
// Before, only a board's map was kept, by when it was made, in the project's
// sizes/CONFIGURATION/20261203-142233-01.map: those are read too, and no
// more are written.
//
// Workers' calls, all of them: files are read, compared and copied.
#include <stop_token>
#include <string>
#include <vector>

#include "common.hpp"
#include "sourcestate.hpp"

namespace blit {

struct KeptBuild {
    std::string id;       // its folder's name ("": one of the maps kept before)
    std::string program;  // what it is a build of: a path from the project's folder, or a whole one
    std::string file;     // the program as it was kept ("": its map alone is)
    std::string map;      // the linker's map ("": none)
    std::string commit;   // the whole hash ("": no git, or the commit changed while it was built)
    std::string short_commit, subject, branch;
    bool clean = false;   // its sources were that commit's; else they had changes besides
    SourceState sources;  // (not clean: what was changed, where that is known)
    i64 at = 0;           // when it was built (seconds since 1970)
    u64 bytes = 0;        // what it takes
};

// The folder a project's are in ("": none can be kept).
std::string kept_builds_dir(const std::string& root);

// The program `file` and its map (`map`, "": none) kept as `b` says: its
// program, commit and sources, and when it was built (0: now). One with the
// same bytes as one kept stays one. True, and the build as it is kept; false,
// and why: it is larger than `limit`, changed as it was copied, could not be
// read or written, or was stopped. Nothing else is let go for one not kept.
bool kept_build_add(const std::string& dir, KeptBuild b, const std::string& file, const std::string& map, u64 limit, const std::stop_token& stop, KeptBuild* kept, std::string* why);

// Every build kept there, the newest first.
std::vector<KeptBuild> kept_builds(const std::string& dir);
// The maps a blit before kept of a board's builds in `dir`, the newest first.
std::vector<KeptBuild> kept_maps(const std::string& dir);

// Those of no commit whose changes a commit has had since: of that commit
// from here on, in `builds` and where they are kept.
void kept_builds_settle(const std::string& dir, const GitRunner& git, std::vector<KeptBuild>* builds);

// The builds of one program to offer: its own, then those of a program of
// its name elsewhere (another build folder's), each newest first.
std::vector<KeptBuild> kept_builds_of(const std::vector<KeptBuild>& all, const std::string& program);
// The one that is of a commit (null: none): its program's own, built of that commit's sources.
const KeptBuild* kept_build_at(const std::vector<KeptBuild>& builds, const std::string& program, const std::string& commit);

// Two files with the same bytes ("" and "": the same, none).
bool kept_same(const std::string& a, const std::string& b, const std::stop_token& stop);

// "a1b2c3d", "a1b2c3d and changes", "2026-12-03 14:22:33".
std::string kept_build_when(const KeptBuild& b);
// A row of the list it is chosen from (`now`: seconds since 1970; `program`:
// the one compared, another's folder is said).
std::string kept_build_row(const KeptBuild& b, const std::string& program, i64 now);

}  // namespace blit
