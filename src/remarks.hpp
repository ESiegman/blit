#pragma once
// Optimisation remarks: what Clang's -fsave-optimization-record writes
// beside each object (name.opt.yaml; for HIP, a file more for each GPU the
// code is compiled for, name-hip-amdgcn-amd-amdhsa-gfx942.opt.yaml): YAML
// documents, one a remark, "--- !Missed", "!Passed", "!Analysis" or
// "!Failure", each with its pass, its name, its place (DebugLoc), its
// function and its message in parts (Args). Read as problems where a
// remark says what was not done (missed vectorisation and inlining beside
// the code), and as a table of every remark, by pass.
#include <string>
#include <string_view>
#include <vector>

#include "common.hpp"

namespace blit {

struct Remark {
    std::string kind;      // "Missed", "Passed", "Analysis", "Failure", ...
    std::string pass;      // "inline", "loop-vectorize", "regalloc", ...
    std::string name;      // the pass's own name for it: "NoDefinition", "Vectorized"
    std::string function;  // demangled
    std::string file;      // as the compiler named it (made a full path by the reader where it can be)
    u32 line = 0, col = 0;  // from 1; 0: none
    std::string message;   // its Args joined, mangled names in them demangled
    u64 hotness = 0;       // (with a profile: how hot its place is)
};

// The remarks in an .opt.yaml file's text (at most `most`).
std::vector<Remark> parse_remarks(std::string_view text, size_t most = 200000);
// Whether text is such a file's.
bool looks_like_remarks(std::string_view text);
// The target a remarks file is of, from its name: "gfx942" for a HIP
// device's (…-hip-amdgcn-amd-amdhsa-gfx942.opt.yaml), else "host".
std::string remarks_target(std::string_view path);
// Remarks as a table's text (TSV): kind, pass, name, function, place
// ("file:line:col", for Enter), target, message; the passes in the order
// of how many remarks each has, the remarks of a pass by place.
std::string remarks_table(const std::vector<std::pair<std::string, Remark>>& by_target);

}  // namespace blit
