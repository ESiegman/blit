#pragma once
// What to cut to break the cycles of a project's dependencies: its rings
// of files or of layers (strongly connected components, Tarjan), and for
// each the fewest dependencies without which nothing in it depends on
// itself (a minimum feedback arc set: exact for a ring of up to 16, by
// dynamic programming over its subsets, Held and Karp's way; larger ones
// by Eades, Lin and Smyth's ordering, made better by moving one at a
// time). Plain graphs: archrules.hpp says what they are of.
#include <functional>
#include <map>
#include <string>
#include <utility>
#include <vector>

#include "archmodel.hpp"
#include "common.hpp"

namespace blit {

// The strongly connected component of each node (`out`: the nodes each one
// depends on), a component numbered after those it depends on.
std::vector<int> arch_components(const std::vector<std::vector<size_t>>& out, int* count);

using ArchEdges = std::map<std::pair<std::string, std::string>, std::vector<ArchDep>>;

struct ArchCut {
    std::string from, to;
    std::vector<ArchDep> deps;  // the lines that make it
};
struct ArchCycle {
    std::vector<std::string> members;  // sorted
    std::vector<ArchCut> cuts;         // without these, no cycle is left among them
    std::vector<std::string> ring;     // a shortest way round through the first cut: from, to, ..., (back to from)
    bool fewest = true;                // no smaller cut there is (false: a large one, a good one found)
};
// Every cycle, the largest first. cost: what cutting an edge costs (none:
// the lines that make it); a dependency on itself is none.
std::vector<ArchCycle> arch_cycles(const ArchEdges& edges, const std::function<u32(const ArchCut&)>& cost = {});
// "a → b → a"
std::string arch_ring_text(const ArchCycle& c);

}  // namespace blit
