#include "bitlogic.hpp"

#include <algorithm>

namespace blit {

BitLogic::Bit BitLogic::node(u32 v, Bit low, Bit high) {
    if (low == high) return low;
    const auto [it, fresh] = known_.try_emplace(Key{v, low, high}, static_cast<Bit>(nodes_.size()));
    if (!fresh) return it->second;
    if (nodes_.size() >= most_) {
        known_.erase(it);
        full_ = true;
        return kZero;
    }
    nodes_.push_back({v, low, high});
    return static_cast<Bit>(nodes_.size() - 1);
}

BitLogic::Bit BitLogic::choose(Bit c, Bit a, Bit b) {
    if (c == kOne || a == b) return a;
    if (c == kZero) return b;
    if (a == kOne && b == kZero) return c;
    const Key key{c, a, b};
    if (const auto it = chosen_.find(key); it != chosen_.end()) return it->second;
    if (full_) return kZero;
    const u32 v = std::min({nodes_[c].var, nodes_[a].var, nodes_[b].var});  // (a constant's is the last)
    const Bit low = choose(side(c, v, false), side(a, v, false), side(b, v, false));
    const Bit high = choose(side(c, v, true), side(a, v, true), side(b, v, true));
    const Bit out = node(v, low, high);
    chosen_.emplace(key, out);
    return out;
}

BitLogic::Bit BitLogic::held(Bit a, u32 v, bool value) {
    std::unordered_map<Bit, Bit> done;
    const auto go = [&](const auto& self, Bit x) -> Bit {
        if (x <= kOne || nodes_[x].var > v) return x;
        if (nodes_[x].var == v) return value ? nodes_[x].high : nodes_[x].low;
        if (const auto it = done.find(x); it != done.end()) return it->second;
        const Node n = nodes_[x];
        const Bit low = self(self, n.low), high = self(self, n.high);
        return done[x] = node(n.var, low, high);
    };
    return go(go, a);
}

const std::set<u32>& BitLogic::of(Bit a) {
    const auto [it, fresh] = of_.try_emplace(a);
    std::set<u32>& out = it->second;
    if (!fresh) return out;
    std::vector<Bit> todo{a};
    std::set<Bit> seen;
    while (!todo.empty()) {
        const Bit x = todo.back();
        todo.pop_back();
        if (x <= kOne || !seen.insert(x).second) continue;
        out.insert(nodes_[x].var);
        todo.push_back(nodes_[x].low), todo.push_back(nodes_[x].high);
    }
    return out;
}

}  // namespace blit
