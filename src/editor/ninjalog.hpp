#pragma once
// Ninja's log of a build (.ninja_log) and its graph as its own tools print
// it (ninja -t query, -t deps), read; and the critical path through the
// last build: the longest chain of steps that each wait for the one before.
// Pure functions of the text (appslowbuild.cpp runs the tools; the Profile
// tab's lanes are profread.cpp's, from the same steps).
#include <map>
#include <string>
#include <string_view>
#include <vector>

#include "common.hpp"

namespace blit {

// A step Ninja ran: what it made, and when it ran, in ms from the start of
// its build. `last`: in the last build the log has.
struct NinjaStep {
    std::vector<std::string> outs;
    u64 start = 0, end = 0;
    bool last = false;
    u64 ms() const { return end - start; }
};

// What a step does, by what it makes: "compile", "archive", "link" or
// "other".
std::string_view ninja_step_kind(std::string_view out);

// The log (v4 to v7) as steps: each output's last run, those of the last
// build marked, in the order they started. Empty: no steps in it.
std::vector<NinjaStep> ninja_log_read(std::string_view text);

// `ninja -t query OUT...`: each target asked of, with what it is made from
// (what it only waits for, after || or |, too).
std::map<std::string, std::vector<std::string>> ninja_query_read(std::string_view text);

// `ninja -t targets all`: each target there is, and the rule that makes it
// ("phony": a name for others).
std::map<std::string, std::string> ninja_targets_read(std::string_view text);

// `ninja -t deps`: each object with the files its compile read, the source
// first, as Ninja has them (relative to the build folder, or whole paths):
// pieces of `text` (a large build's is hundreds of MB), added to `out`.
void ninja_deps_read(std::string_view text, std::map<std::string_view, std::vector<std::string_view>>* out);

// The critical path through the last build.
struct BuildPath {
    struct Step {
        size_t step = 0;   // in the steps given
        u64 waited = 0;    // ms from when all it waits for was made to its start: no job was free
    };
    std::vector<Step> steps;  // the first to run first
    u64 ms = 0;               // theirs in all: no number of jobs builds it faster
    u64 wall = 0;             // the last build, from its first step's start to its last one's end
    u64 work = 0;             // every step's time added up
    u32 ran = 0, jobs = 0;    // steps run, and the most at once
};
// `inputs`: what each output is made from (ninja_query_read), through the
// phony targets between them. With none of it known, the path is one step.
BuildPath build_path(const std::vector<NinjaStep>& steps, const std::map<std::string, std::vector<std::string>>& inputs);

}  // namespace blit
