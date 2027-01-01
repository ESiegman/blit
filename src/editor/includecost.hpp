#pragma once
// What the #include lines added to a file cost before it is saved: the
// files each translation unit reads now and would read then, by their
// #include lines and each one's own include folders, each file once however
// many ways lead to it; the units that get something new to read; and how
// long those took to compile, where an earlier build's times are kept
// (compiletimes.hpp). Nothing is timed or guessed here: a unit with no time
// is counted, and said to have none.
//
// Pure: files are read through what it is given (appincludecost.cpp reads
// the disk, the tests have made-up ones).
#include <functional>
#include <map>
#include <string>
#include <string_view>
#include <vector>

#include "common.hpp"
#include "cxxtext.hpp"

namespace blit {

// A translation unit: a compile the database has.
struct IncludeUnit {
    std::string source, out;          // whole paths (out: "" where the command names none)
    std::vector<std::string> dirs;    // searched for its #includes
    std::vector<std::string> forced;  // read before the source (-include), as the command has them
    std::string dir;                  // the folder it runs in
    bool cached = false;              // it runs through ccache or its like
};
// A compile_commands.json's text as units: one for each object made.
std::vector<IncludeUnit> include_units(std::string_view commands);

// The #include lines `text` has that `saved` has not (one more of a line it
// has is added too; one moved is not).
std::vector<IncludeLine> includes_added(std::string_view saved, std::string_view text);

struct IncludeFiles {
    std::function<bool(const std::string&, std::string*)> read;  // false: cannot be read
    std::function<bool(const std::string&)> is_file;
    std::function<bool()> stop;  // whether to leave it (null: never)
};

struct IncludeCost {
    std::string file;  // the one edited
    struct Header {
        std::string name, path;  // as written; the file it is ("": in none of the folders, so the compiler's own, or not made yet)
        bool angled = false;
        size_t fresh = 0;          // units it is new to
        size_t brings = 0;         // files it brings with it that were not read, at most, in one unit
        size_t before = 0, after = 0;  // units that read it: a change to it compiles them again
    };
    std::vector<Header> added;
    struct Unit {
        std::string source, out;
        size_t fresh = 0;  // files it reads then and not now
        double ms = -1;    // its compile, by earlier builds (negative: no time is kept)
    };
    std::vector<Unit> units;  // those that read the file (or are it): saving it compiles them again, whatever the edit
    size_t all = 0;           // units there are
    size_t less = 0;          // units that no longer read a file, its #include having gone
    bool cached = false;      // one of `units` runs through a compiler cache
    bool partial = false;     // too many files: not all were read

    size_t fresh() const;  // units with something new to read
};
// `ms`: how long each object takes, by its whole path.
IncludeCost include_cost(const std::string& file, const std::string& saved, const std::string& text, const std::vector<IncludeUnit>& units, const IncludeFiles& files,
                         const std::map<std::string, double>& ms);

// Compiles added up: how many have a time, all of it one after another, and
// with `jobs` at once (the longest first, each to the first job free).
struct IncludeWork {
    size_t units = 0, known = 0;
    double ms = 0, clock = 0;
};
IncludeWork include_work(const IncludeCost& c, bool only_fresh, size_t jobs);

// It as a page of Markdown. `root`: the project's folder; `database`:
// whether the units are a compile database's (else every source there is).
std::string include_cost_markdown(const IncludeCost& c, const std::string& root, size_t jobs, bool database);

}  // namespace blit
