#pragma once
// Logic of single bits, each function of them kept once (a binary decision
// diagram): two that are alike are the same number, however each was
// written, and what one depends on, or is with some of its bits held, is
// asked of it directly. What rtleval.hpp works a design's signals out in.
#include <set>
#include <unordered_map>
#include <vector>

#include "common.hpp"

namespace blit {

class BitLogic {
public:
    using Bit = u32;  // a function of the variables
    static constexpr Bit kZero = 0, kOne = 1;

    explicit BitLogic(size_t most = 2'000'000) : most_(most) { nodes_.resize(2); }

    Bit var(u32 v) { return node(v, kZero, kOne); }  // (0 up, in the order they are decided)
    Bit choose(Bit c, Bit a, Bit b);                 // a where c, else b
    Bit no(Bit a) { return choose(a, kZero, kOne); }
    Bit both(Bit a, Bit b) { return choose(a, b, kZero); }
    Bit either(Bit a, Bit b) { return choose(a, kOne, b); }
    Bit differ(Bit a, Bit b) { return choose(a, no(b), b); }
    // It, with a variable held at a value.
    Bit held(Bit a, u32 v, bool value);
    // The variables it depends on.
    const std::set<u32>& of(Bit a);
    // The variable it is, or -1.
    i64 is_var(Bit a) const { return a > kOne && nodes_[a].low == kZero && nodes_[a].high == kOne ? static_cast<i64>(nodes_[a].var) : -1; }
    // More functions than there is room for were asked for: what was worked
    // out since says nothing.
    bool full() const { return full_; }

private:
    struct Node {
        u32 var = ~u32{0};
        Bit low = 0, high = 0;
    };
    struct Key {
        u32 a, b, c;
        bool operator==(const Key&) const = default;
    };
    struct Hash {
        size_t operator()(const Key& k) const { return static_cast<size_t>((((u64{k.a} * 0x9e3779b97f4a7c15u) ^ k.b) * 0xff51afd7ed558ccdu ^ k.c) * 0xc4ceb9fe1a85ec53u >> 7); }
    };
    Bit node(u32 v, Bit low, Bit high);
    Bit side(Bit a, u32 v, bool high) const { return a > kOne && nodes_[a].var == v ? (high ? nodes_[a].high : nodes_[a].low) : a; }
    size_t most_;
    bool full_ = false;
    std::vector<Node> nodes_;
    std::unordered_map<Key, Bit, Hash> known_, chosen_;
    std::unordered_map<Bit, std::set<u32>> of_;
};

}  // namespace blit
