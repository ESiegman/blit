#pragma once
// Optimisation remarks: what a compiler says its optimiser did and did not do,
// from whichever compiler wrote it.
// - Clang's -fsave-optimization-record writes beside each object
//   name.opt.yaml (for HIP, a file more for each GPU the code is compiled
//   for, name-hip-amdgcn-amd-amdhsa-gfx942.opt.yaml): YAML documents, one a
//   remark, "--- !Missed", "!Passed", "!Analysis" or "!Failure", each with
//   its pass, its name, its place (DebugLoc), its function and its message in
//   parts (Args).
// - GCC's -fsave-optimization-record writes name.opt-record.json.gz: its
//   passes, then a tree of records, each "success", "failure" or "note", or a
//   "scope" with the steps that led to them.
// - GCC's -fopt-info-all writes the same as text, a line each
//   ("a.c:16:23: optimized: loop vectorized using 32 byte vectors").
// All are read into the same Remark: as problems where one says what was not
// done (missed vectorisation and inlining beside the code), as a table of
// every remark, by pass, and as the loops they are of (loopreport.hpp).
#include <functional>
#include <initializer_list>
#include <string>
#include <string_view>
#include <vector>

#include "common.hpp"

namespace blit {

struct Remark {
    std::string kind;      // "Missed", "Passed", "Analysis", "Failure", ...
    std::string pass;      // "inline", "loop-vectorize", "vect", ... ("" not said: GCC's text)
    std::string name;      // the pass's own name for it: "NoDefinition", "Vectorized" (GCC has none)
    std::string function;  // demangled
    std::string file;      // as the compiler named it (made a full path by the reader where it can be)
    u32 line = 0, col = 0;  // from 1; 0: none
    std::string message;   // its Args joined, mangled names in them demangled
    u64 hotness = 0;       // (with a profile: how hot its place is)
    bool step = false;     // one of GCC's steps on its way to a result, not a result
};

// The remarks in a file's text, or in GCC's -fopt-info output (at most
// `most`). `steps`: the steps of GCC's vectorizer too, which say what a loop's
// result leaves out (what is not aligned, what is left over).
std::vector<Remark> parse_remarks(std::string_view text, size_t most = 200000, bool steps = false);
// Whether text is such a file's.
bool looks_like_remarks(std::string_view text);
// How such files' names end.
inline constexpr std::initializer_list<std::string_view> kRemarksEndings{".opt.yaml", ".opt-record.json.gz", ".opt-record.json"};
bool remarks_file(std::string_view path);
// The target a remarks file is of, from its name: "gfx942" for a HIP
// device's (…-hip-amdgcn-amd-amdhsa-gfx942.opt.yaml), else "host".
std::string remarks_target(std::string_view path);
// Remarks as a table's text (TSV): kind, pass, name, function, place
// ("file:line:col", for Enter), target, message; the passes in the order
// of how many remarks each has, the remarks of a pass by place. With how
// much a profile has at each (`heat`, one for each remark, in words `share`:
// "34%"), or, with none, how hot the compiler said each is: the hottest
// first, in a column before the others.
std::string remarks_table(const std::vector<std::pair<std::string, Remark>>& by_target, const std::vector<u64>& heat = {}, const std::function<std::string(u64)>& share = {});

}  // namespace blit
