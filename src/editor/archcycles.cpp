#include "archcycles.hpp"

#include <algorithm>
#include <bit>
#include <limits>
#include <set>

namespace blit {

std::vector<int> arch_components(const std::vector<std::vector<size_t>>& out, int* count) {
    // (Tarjan's, with a stack of its own: a chain of thousands of files is no recursion)
    const size_t n = out.size();
    std::vector<int> index(n, -1), low(n, 0), comp(n, -1);
    std::vector<bool> on(n, false);
    std::vector<size_t> stack;
    std::vector<std::pair<size_t, size_t>> calls;  // a node, and the next of its edges
    int counter = 0, comps = 0;
    for (size_t root = 0; root < n; ++root) {
        if (index[root] >= 0) continue;
        calls.push_back({root, 0});
        while (!calls.empty()) {
            const size_t v = calls.back().first;
            if (calls.back().second == 0) index[v] = low[v] = counter++, stack.push_back(v), on[v] = true;
            bool down = false;
            while (calls.back().second < out[v].size()) {
                const size_t w = out[v][calls.back().second++];
                if (index[w] < 0) {
                    calls.push_back({w, 0});
                    down = true;
                    break;
                }
                if (on[w]) low[v] = std::min(low[v], index[w]);
            }
            if (down) continue;
            // (a node with no edges left is done; one with none at all came here once)
            if (low[v] == index[v]) {
                for (;;) {
                    const size_t w = stack.back();
                    stack.pop_back(), on[w] = false;
                    comp[w] = comps;
                    if (w == v) break;
                }
                ++comps;
            }
            calls.pop_back();
            if (!calls.empty()) low[calls.back().first] = std::min(low[calls.back().first], low[v]);
        }
    }
    if (count) *count = comps;
    return comp;
}

namespace {

using Weights = std::vector<std::vector<std::pair<size_t, u32>>>;  // each node's edges, with their costs

constexpr size_t kExact = 16;

// The order of least cost, where an edge from a later node to an earlier one is cut.
std::vector<size_t> best_order(const Weights& w) {
    const size_t n = w.size(), all = size_t{1} << n;
    // (cost[v][S]: v's edges into the set S, each S from S without its lowest)
    std::vector<std::vector<u32>> flat(n, std::vector<u32>(n, 0));
    for (size_t v = 0; v < n; ++v)
        for (const auto& [to, c] : w[v]) flat[v][to] = c;
    std::vector<std::vector<u32>> cost(n, std::vector<u32>(all, 0));
    for (size_t v = 0; v < n; ++v)
        for (size_t s = 1; s < all; ++s) cost[v][s] = cost[v][s & (s - 1)] + flat[v][static_cast<size_t>(std::countr_zero(s))];
    std::vector<u32> best(all, std::numeric_limits<u32>::max());
    std::vector<u8> last(all, 0);
    best[0] = 0;
    for (size_t s = 0; s < all; ++s)
        for (size_t v = 0; v < n; ++v) {
            const size_t with = s | size_t{1} << v;
            if (with == s) continue;
            const u32 c = best[s] + cost[v][s];
            if (c < best[with]) best[with] = c, last[with] = static_cast<u8>(v);
        }
    std::vector<size_t> order(n);
    for (size_t s = all - 1, k = n; k-- > 0;) order[k] = last[s], s &= ~(size_t{1} << last[s]);
    return order;
}

// A good order: sinks last, sources first, else the node that gives most more than it takes; then each node moved to where it costs least.
std::vector<size_t> good_order(const Weights& w) {
    const size_t n = w.size();
    Weights in(n);
    for (size_t v = 0; v < n; ++v)
        for (const auto& [to, c] : w[v]) in[to].push_back({v, c});
    std::vector<i64> gives(n, 0), takes(n, 0);
    for (size_t v = 0; v < n; ++v)
        for (const auto& [to, c] : w[v]) gives[v] += c, takes[to] += c;
    std::vector<bool> gone(n, false);
    std::vector<size_t> head, tail;
    std::set<std::pair<i64, size_t>> by;  // (by what each gives less what it takes)
    for (size_t v = 0; v < n; ++v) by.insert({gives[v] - takes[v], v});
    std::vector<size_t> ends;
    auto drop = [&](size_t v) {
        gone[v] = true;
        by.erase({gives[v] - takes[v], v});
        for (const auto& [to, c] : w[v])
            if (!gone[to]) {
                by.erase({gives[to] - takes[to], to});
                takes[to] -= c;
                by.insert({gives[to] - takes[to], to});
                if (!takes[to]) ends.push_back(to);
            }
        for (const auto& [from, c] : in[v])
            if (!gone[from]) {
                by.erase({gives[from] - takes[from], from});
                gives[from] -= c;
                by.insert({gives[from] - takes[from], from});
                if (!gives[from]) ends.push_back(from);
            }
    };
    while (!by.empty()) {
        size_t v = by.rbegin()->second;
        while (!ends.empty() && gone[ends.back()]) ends.pop_back();
        if (!ends.empty()) v = ends.back(), ends.pop_back();
        (gives[v] == 0 && takes[v] != 0 ? tail : head).push_back(v);
        drop(v);
    }
    head.insert(head.end(), tail.rbegin(), tail.rend());
    if (n > 600) return head;  // (moving each one along the rest is n² a pass)
    for (int pass = 0; pass < 8; ++pass) {
        bool better = false;
        for (size_t v = 0; v < n; ++v) {
            std::vector<i64> to(n, 0), from(n, 0);
            for (const auto& [x, c] : w[v]) to[x] = c;
            for (const auto& [x, c] : in[v]) from[x] = c;
            const auto at = static_cast<size_t>(std::ranges::find(head, v) - head.begin());
            i64 least = 0;
            size_t where = at;
            i64 c = 0;
            for (size_t k = at; k-- > 0;)  // (before head[k]: what v depended on there is no longer cut, what depended on v is)
                if (c += from[head[k]] - to[head[k]]; c < least) least = c, where = k;
            c = 0;
            for (size_t k = at + 1; k < n; ++k)
                if (c += to[head[k]] - from[head[k]]; c < least) least = c, where = k;
            if (where == at) continue;
            head.erase(head.begin() + static_cast<std::ptrdiff_t>(at));
            head.insert(head.begin() + static_cast<std::ptrdiff_t>(where), v);
            better = true;
        }
        if (!better) break;
    }
    return head;
}

// The shortest way from a to b over the edges ({}: none), both with it.
std::vector<size_t> way(const Weights& w, const std::vector<std::vector<bool>>* cut, size_t a, size_t b) {
    std::vector<size_t> from(w.size(), w.size()), queue = {a};
    from[a] = a;
    for (size_t i = 0; i < queue.size() && from[b] == w.size(); ++i)
        for (size_t k = 0; k < w[queue[i]].size(); ++k) {
            const size_t to = w[queue[i]][k].first;
            if ((cut && (*cut)[queue[i]][k]) || from[to] != w.size()) continue;
            from[to] = queue[i], queue.push_back(to);
        }
    std::vector<size_t> out;
    if (from[b] == w.size()) return out;
    for (size_t v = b;; v = from[v]) {
        out.push_back(v);
        if (v == a) break;
    }
    std::ranges::reverse(out);
    return out;
}

}  // namespace

std::vector<ArchCycle> arch_cycles(const ArchEdges& edges, const std::function<u32(const ArchCut&)>& cost) {
    std::map<std::string, size_t> ix;
    for (const auto& [e, ds] : edges) ix.emplace(e.first, 0), ix.emplace(e.second, 0);
    std::vector<std::string> names;
    for (auto& [name, i] : ix) i = names.size(), names.push_back(name);
    std::vector<std::vector<size_t>> out(names.size());
    for (const auto& [e, ds] : edges)
        if (e.first != e.second) out[ix[e.first]].push_back(ix[e.second]);
    int comps = 0;
    const std::vector<int> comp = arch_components(out, &comps);
    std::vector<std::vector<size_t>> of(static_cast<size_t>(comps));
    for (size_t v = 0; v < names.size(); ++v) of[static_cast<size_t>(comp[v])].push_back(v);
    std::vector<ArchCycle> cycles;
    std::vector<size_t> local(names.size(), 0);
    for (const std::vector<size_t>& vs : of) {
        if (vs.size() < 2) continue;
        for (size_t i = 0; i < vs.size(); ++i) local[vs[i]] = i;
        Weights w(vs.size());
        for (size_t i = 0; i < vs.size(); ++i)
            for (const size_t to : out[vs[i]]) {
                if (comp[to] != comp[vs[i]]) continue;
                const ArchCut c{names[vs[i]], names[to], edges.at({names[vs[i]], names[to]})};
                w[i].push_back({local[to], std::max<u32>(1, cost ? cost(c) : static_cast<u32>(c.deps.size()))});
            }
        ArchCycle c;
        c.fewest = vs.size() <= kExact;
        const std::vector<size_t> order = c.fewest ? best_order(w) : good_order(w);
        std::vector<size_t> pos(order.size());
        for (size_t k = 0; k < order.size(); ++k) pos[order[k]] = k;
        std::vector<std::vector<bool>> cut(vs.size());
        std::vector<std::pair<size_t, size_t>> cuts;  // (a node, which of its edges)
        for (size_t v = 0; v < vs.size(); ++v)
            for (size_t k = 0; k < w[v].size(); ++k) {
                cut[v].push_back(pos[w[v][k].first] < pos[v]);
                if (cut[v].back()) cuts.push_back({v, k});
            }
        if (!c.fewest)  // (one that would close no cycle now is not cut, the dearest first)
            std::ranges::stable_sort(cuts, [&](const auto& a, const auto& b) { return w[a.first][a.second].second > w[b.first][b.second].second; });
        size_t arrows = 0;
        for (const auto& es : w) arrows += es.size();
        for (const auto& [v, k] : cuts)
            if (!c.fewest && cuts.size() * arrows < 200'000'000 && way(w, &cut, w[v][k].first, v).empty()) cut[v][k] = false;
        for (const size_t v : vs) c.members.push_back(names[v]);
        for (size_t v = 0; v < vs.size(); ++v)
            for (size_t k = 0; k < w[v].size(); ++k)
                if (cut[v][k]) {
                    const std::string &from = names[vs[v]], &to = names[vs[w[v][k].first]];
                    if (c.cuts.empty())
                        for (const size_t x : way(w, nullptr, w[v][k].first, v)) c.ring.push_back(names[vs[x]]);
                    c.cuts.push_back({from, to, edges.at({from, to})});
                }
        if (!c.ring.empty()) std::ranges::rotate(c.ring, c.ring.end() - 1);  // (from the cut's own start)
        cycles.push_back(std::move(c));
    }
    std::ranges::stable_sort(cycles, [](const ArchCycle& a, const ArchCycle& b) { return a.members.size() != b.members.size() ? a.members.size() > b.members.size() : a.members < b.members; });
    return cycles;
}

std::string arch_ring_text(const ArchCycle& c) {
    std::string out;
    for (const std::string& m : c.ring) out += m + " \xE2\x86\x92 ";
    return out + (c.ring.empty() ? "" : c.ring.front());
}

}  // namespace blit
