#pragma once
// What ranks said to each other, found once every rank's events are read
// (traceotf2.cpp, tracensys.cpp): a message's two ends matched by
// communicator, ranks and tag, in the order they were posted, as MPI matches
// them, and a collective's calls by its turn on its communicator. A call
// that takes part has a number; those of one exchange (a wait for four
// receives, the four sends) become one, their correlation id.
#include <algorithm>
#include <map>
#include <tuple>
#include <utility>
#include <vector>

#include "common.hpp"

namespace blit {

class RankLinks {
public:
    struct End {
        u64 comm = 0;
        u32 from = 0, to = 0, tag = 0;  // (ranks, or whatever tells them apart)
        u64 time = 0;                   // when it was posted
        u64 call = 0;                   // the call it was in, its number
    };

    // Numbers start past `first` (ids up to it are something else's).
    explicit RankLinks(u64 first = 0) : first_(first) {}
    u64 fresh() { return to_.push_back(to_.size()), first_ + to_.size() - 1; }
    void send(const End& e) { sends_.push_back(e); }
    void receive(const End& e) { receives_.push_back(e); }
    void collective(u64 comm, u64 nth, u64 call) {
        const auto [it, first] = collectives_.try_emplace({comm, nth}, call);
        if (!first) join(it->second, call);
    }
    void join(u64 a, u64 b) {
        a = find(a - first_), b = find(b - first_);
        if (a != b) to_[std::max(a, b)] = std::min(a, b);
    }
    // The messages matched, how many; then what each number becomes, 0 where
    // a call is joined with no other (its first entry is number `first`'s).
    u64 match() {
        auto key = [](const End& e) { return std::tuple(e.comm, e.from, e.to, e.tag, e.time); };
        std::ranges::stable_sort(sends_, {}, key);
        std::ranges::stable_sort(receives_, {}, key);
        u64 n = 0;
        for (size_t i = 0, k = 0; i < sends_.size() && k < receives_.size();) {
            const End &s = sends_[i], &r = receives_[k];
            const auto a = std::tuple(s.comm, s.from, s.to, s.tag), b = std::tuple(r.comm, r.from, r.to, r.tag);
            if (a == b) join(s.call, r.call), ++n;
            if (a <= b) ++i;
            if (b <= a) ++k;
        }
        sends_.clear(), receives_.clear();
        return n;
    }
    std::vector<u64> joined() {
        std::vector<u32> many(to_.size(), 0);
        for (u64 i = 1; i < to_.size(); ++i) ++many[find(i)];
        std::vector<u64> out(to_.size(), 0);
        for (u64 i = 1; i < to_.size(); ++i) out[i] = many[find(i)] > 1 ? first_ + find(i) : 0;
        return out;
    }
    u64 first() const { return first_; }

private:
    u64 find(u64 a) {
        while (to_[a] != a) a = to_[a] = to_[to_[a]];
        return a;
    }
    std::vector<u64> to_{0};
    std::vector<End> sends_, receives_;
    std::map<std::pair<u64, u64>, u64> collectives_;  // a communicator's nth: the first call of it met
    u64 first_ = 0;
};

}  // namespace blit
