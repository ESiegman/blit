// The simulation of a system of queues (queuemodel.hpp), an event at a
// time: when an item comes, when a server is done with one, when one is at
// the end of a stage's delay. Its random numbers are its own, from the same
// start, so that a model has one answer. Time is counted in whole ticks, so
// that times that are multiples of each other stay so: what a fixed
// schedule does at the same moment is done in one order, those that leave
// before those that come.
//
// A stage that is full holds back what is sent to it: the server that is
// done with it keeps it (blocking after service), and goes on to its next
// only once it has gone. Where a stage has a delay, it is the delay's end
// that is held, and nothing new is begun meanwhile (a pipeline's stall).
#include <algorithm>
#include <cmath>
#include <deque>
#include <queue>

#include "queuemodel.hpp"

namespace blit {

namespace {

// xoshiro256**, and the distributions made of it (the standard library's
// differ from one to another).
class Random {
public:
    Random() {
        u64 x = 0x9E3779B97F4A7C15ull;
        for (u64& s : s_) {  // (splitmix64)
            x += 0x9E3779B97F4A7C15ull;
            u64 z = x;
            z = (z ^ (z >> 30)) * 0xBF58476D1CE4E5B9ull;
            z = (z ^ (z >> 27)) * 0x94D049BB133111EBull;
            s = z ^ (z >> 31);
        }
    }
    double part() {  // over 0, under 1
        auto turn = [](u64 v, int by) { return (v << by) | (v >> (64 - by)); };
        const u64 out = turn(s_[1] * 5, 7) * 9, t = s_[1] << 17;
        s_[2] ^= s_[0], s_[3] ^= s_[1], s_[1] ^= s_[2], s_[0] ^= s_[3], s_[2] ^= t, s_[3] = turn(s_[3], 45);
        return (static_cast<double>(out >> 11) + 0.5) * 0x1p-53;
    }
    // Mean 1, of this deviation: gamma's, which cv 1 makes exponential.
    double spread(double cv) {
        if (cv <= 0) return 1;
        if (cv == 1) return -std::log(part());
        const double shape = 1 / (cv * cv);
        return gamma(shape) / shape;
    }

private:
    double normal() {
        double u = 0, v = 0, r = 0;
        do u = 2 * part() - 1, v = 2 * part() - 1, r = u * u + v * v;
        while (r >= 1);
        return u * std::sqrt(-2 * std::log(r) / r);
    }
    double gamma(double k) {  // (Marsaglia and Tsang, 2000)
        if (k < 1) {
            const double less = std::pow(part(), 1 / k);
            return gamma(k + 1) * less;
        }
        const double d = k - 1.0 / 3, c = 1 / std::sqrt(9 * d);
        for (;;) {
            const double x = normal(), t = 1 + c * x;
            if (t <= 0) continue;
            const double v = t * t * t;
            if (std::log(part()) < 0.5 * x * x + d - d * v + d * std::log(v)) return d * v;
        }
    }
    u64 s_[4];
};

struct Item {
    i64 born = 0;  // when it came into the system
    i64 came = 0;  // into the node it is in
};

struct Event {
    i64 t = 0;
    u64 no = 0;
    int node = 0;
    enum Kind : u8 { kServed, kOut, kCome } kind = kCome;  // (those that leave first)
    Item item;
    bool operator>(const Event& o) const { return t != o.t ? t > o.t : kind != o.kind ? kind > o.kind : no > o.no; }
};

// How much there is of something, over time.
struct Level {
    double area = 0, now = 0;
    i64 since = 0;
    void to(i64 t, double v) { area += now * static_cast<double>(t - since), now = v, since = t; }
    void restart(i64 t) { area = 0, since = t; }
    double mean(i64 t, i64 from) { return to(t, now), t > from ? area / static_cast<double>(t - from) : 0; }
};

struct Held {
    int node = -1;  // where it is held,
    Item item;
    int to = -1;    // and where it goes
};

struct Station {
    std::deque<Item> line;    // waiting
    std::deque<Held> held;    // held at the end of its delay, or a source's ready ones (the first to go first)
    std::deque<int> want;     // who holds one for it, in the order they were (a node each time)
    u32 serving = 0, stuck = 0;  // servers at work, servers holding one that is done
    u32 way = 0;              // in its delay
    u64 came = 0, left = 0, lost = 0;
    double stays = 0, waits = 0;
    u64 stayed = 0, waited = 0;
    Level waiting, busy, blocked, inside, full, door;
    std::vector<double> lengths;  // time at each number waiting
    i64 length_since = 0;
    double early = 0;  // how many waited, on average, in the first half
};

constexpr size_t kLengths = 4096;

class Simulation {
public:
    Simulation(const QueueModel& m, u64 items, std::stop_token stop) : m_(m), items_(items), stop_(std::move(stop)), at_(m.nodes.size()), ways_(m.nodes.size()) {}

    QueueAnswer run();

private:
    const QueueNode& node(int k) const { return m_.nodes[static_cast<size_t>(k)]; }
    Station& at(int k) { return at_[static_cast<size_t>(k)]; }
    i64 ticks(double seconds) const { return std::llround(std::min(seconds / tick_, 1e18)); }
    i64 varied(double seconds, double cv) { return cv <= 0 ? ticks(seconds) : ticks(seconds * random_.spread(cv)); }
    void later(i64 dt, int k, Event::Kind kind, Item item) { events_.push({now_ + dt, ++no_, k, kind, item}); }

    int way(int k) {
        double r = random_.part();
        for (const auto& [to, share] : ways_[static_cast<size_t>(k)]) {
            if (r < share) return to;
            r -= share;
        }
        return -1;
    }
    bool room(int k) {
        const QueueNode& q = node(k);
        const Station& s = at(k);
        return q.buffer < 0 || static_cast<i64>(s.line.size()) + s.serving + s.stuck < q.buffer + q.servers;
    }
    void levels(int k) {
        const QueueNode& q = node(k);
        Station& s = at(k);
        const size_t waiting = q.source ? s.held.size() : s.line.size();
        const size_t was = std::min(static_cast<size_t>(s.waiting.now), kLengths - 1);
        if (s.lengths.size() <= was) s.lengths.resize(was + 1);
        s.lengths[was] += static_cast<double>(now_ - s.length_since), s.length_since = now_;
        s.waiting.to(now_, static_cast<double>(waiting));
        s.busy.to(now_, s.serving);
        s.blocked.to(now_, s.stuck ? s.stuck : s.held.empty() ? 0 : q.servers);
        s.inside.to(now_, static_cast<double>(s.line.size() + s.serving + s.stuck + s.way + s.held.size()));
        s.full.to(now_, !q.source && !room(k) ? 1 : 0);
        s.door.to(now_, s.want.empty() ? 0 : 1);
    }

    // Its servers that can, begin.
    void begin(int k) {
        const QueueNode& q = node(k);
        Station& s = at(k);
        while (!s.line.empty() && s.serving + s.stuck < q.servers && s.held.empty()) {
            const Item i = s.line.front();
            s.line.pop_front();
            s.waits += static_cast<double>(now_ - i.came), ++s.waited;
            ++s.serving, ++working_;
            later(varied(q.time, q.cv), k, Event::kServed, i);
        }
        levels(k);
    }
    // It comes to a node there is room in (or that drops it).
    void enter(int k, Item i) {
        Station& s = at(k);
        ++s.came;
        if (!room(k)) {
            ++s.lost, ++lost_;
            return;
        }
        i.came = now_;
        s.line.push_back(i);
        begin(k);
    }
    void leave_node(int k, const Item& i) {
        Station& s = at(k);
        ++s.left;
        if (!node(k).source) s.stays += static_cast<double>(now_ - i.came), ++s.stayed;
    }
    void leave(const Item& i) {
        ++out_;
        times_.push_back(static_cast<float>(static_cast<double>(now_ - i.born) * tick_));
    }
    bool takes(int to) { return to < 0 || node(to).drops || room(to); }
    // An item done with at k goes on (it can).
    void go(int k, Item i, int to) {
        leave_node(k, i);
        if (to < 0) leave(i);
        else enter(to, i);
    }
    // Room was made at k: those held for it come, as far as there is; each
    // makes room where it was. (A list, not calls in calls: a loop of stages
    // may be as long as it likes.)
    void made_room(int first) {
        std::deque<int> look{first};
        while (!look.empty()) {
            const int k = look.front();
            look.pop_front();
            Station& s = at(k);
            while (!s.want.empty() && room(k)) {
                const int from = s.want.front();
                s.want.pop_front();
                Station& f = at(from);
                const auto h = std::ranges::find(f.held, k, &Held::to);
                const auto b = std::ranges::find_if(stuck_, [&](const Held& x) { return x.node == from && x.to == k; });
                if (b != stuck_.end()) {  // (a server's)
                    const Item i = b->item;
                    stuck_.erase(b);
                    --f.stuck, --held_;
                    go(from, i, k);
                } else if (h != f.held.end()) {
                    const Item i = h->item;
                    f.held.erase(h);
                    --held_;
                    go(from, i, k);
                    if (node(from).source && node(from).max) ready(from);
                    next_held(from);
                }
                if (!node(from).source) begin(from);
                else levels(from);
                look.push_back(from);
            }
            levels(k);
        }
    }
    // The first held at a source or a delay's end goes as soon as it can;
    // where it cannot, its stage is told who waits.
    void next_held(int k) {
        Station& s = at(k);
        while (!s.held.empty()) {
            const Held h = s.held.front();
            if (!takes(h.to)) {
                at(h.to).want.push_back(k);
                levels(h.to);
                return;
            }
            s.held.pop_front(), --held_;
            go(k, h.item, h.to);
            if (node(k).source && node(k).max) ready(k);
        }
    }
    void hold(int k, Item i, int to) {
        Station& s = at(k);
        s.held.push_back({k, i, to}), ++held_;
        if (s.held.size() == 1) next_held(k);
        levels(k);
    }
    void ready(int k) {  // (a source that always has one more)
        Station& s = at(k);
        s.held.push_back({k, {now_, now_}, way(k)}), ++held_;
    }

    const QueueModel& m_;
    u64 items_;
    std::stop_token stop_;
    std::vector<Station> at_;
    std::vector<std::vector<std::pair<int, double>>> ways_;
    std::vector<Held> stuck_;  // what servers hold
    std::priority_queue<Event, std::vector<Event>, std::greater<>> events_;
    Random random_;
    double tick_ = 1;
    i64 now_ = 0;
    u64 no_ = 0, out_ = 0, lost_ = 0;
    u64 working_ = 0;  // served or in a delay: what will make something happen
    u64 held_ = 0;
    std::vector<float> times_;
};

QueueAnswer Simulation::run() {
    QueueAnswer a;
    const int n = static_cast<int>(at_.size());
    for (const QueueLink& l : m_.links)
        if (l.to >= 0) ways_[static_cast<size_t>(l.from)].push_back({l.to, l.share});
    // (The rounding of shares that make a whole: none leaves by it.)
    for (auto& w : ways_) {
        double all = 0;
        for (const auto& [to, share] : w) all += share;
        if (all > 1 - 1e-9 && !w.empty()) w.back().second = 2;
    }
    // A tick: a round part of a second (or of a cycle), under a millionth of the shortest time there is
    // (and no less than a million millionth of the longest).
    double least = 0, longest = 0;
    for (const QueueNode& q : m_.nodes)
        for (const double t : {q.time, q.delay})
            if (t > 0) least = least == 0 ? t : std::min(least, t), longest = std::max(longest, t);
    if (least <= 0) return a.why = "no times in it", a;
    tick_ = m_.cycle > 0 ? m_.cycle : 1;
    while (tick_ * 1e6 > least) tick_ /= m_.cycle > 0 ? 1000 : 10;
    while (tick_ * 1e8 < least || tick_ * 1e12 < longest) tick_ *= 10;

    for (int k = 0; k < n; ++k)
        if (node(k).source && !node(k).max) later(varied(node(k).time, node(k).cv), k, Event::kCome, {});
    // (A max source is lent to the first events: what it has ready goes as room is made.)
    for (int k = 0; k < n; ++k)
        if (node(k).source && node(k).max) ready(k), next_held(k), levels(k);

    // The first tenth is not counted: it begins empty.
    const u64 warm = items_ / 10;
    bool counted = false, halfway = false;
    i64 from = 0, half = 0;
    u64 steps = 0;
    const u64 most_steps = items_ * 20;
    times_.reserve(items_);
    while (!events_.empty() && out_ + lost_ < items_ && ++steps < most_steps) {
        if ((steps & 0xFFF) == 0 && stop_.stop_requested()) return a.why = "stopped", a;
        const Event e = events_.top();
        if (e.t > 4'000'000'000'000'000'000) break;
        events_.pop();
        now_ = e.t;
        if (!counted && (out_ + lost_ >= warm || steps >= most_steps / 10)) {
            counted = true, from = now_, out_ = lost_ = 0, times_.clear(), steps = 0;
            items_ -= warm;
            for (Station& s : at_) {
                s.came = s.left = s.lost = s.stayed = s.waited = 0, s.stays = s.waits = 0;
                s.lengths.clear(), s.length_since = now_;
                for (Level* l : {&s.waiting, &s.busy, &s.blocked, &s.inside, &s.full, &s.door}) l->restart(now_);
            }
        }
        if (counted && !halfway && (out_ + lost_ >= items_ / 2 || steps >= most_steps / 2)) {
            halfway = true, half = now_;
            for (Station& s : at_) s.early = s.waiting.mean(now_, from);
        }
        const QueueNode& q = node(e.node);
        Station& s = at(e.node);
        switch (e.kind) {
            case Event::kCome:
                for (u32 b = 0; b < q.burst; ++b) hold(e.node, {now_, now_}, way(e.node));
                later(varied(q.time, q.cv), e.node, Event::kCome, {});
                break;
            case Event::kServed: {
                --s.serving, --working_;
                if (q.delay > 0) {
                    ++s.way, ++working_;
                    later(ticks(q.delay), e.node, Event::kOut, e.item);
                } else if (const int to = way(e.node); to == e.node || takes(to)) {
                    go(e.node, e.item, to);  // (back to itself: its own place is free)
                } else {
                    ++s.stuck, ++held_;
                    stuck_.push_back({e.node, e.item, to});
                    at(to).want.push_back(e.node);
                    levels(to);
                }
                begin(e.node);
                made_room(e.node);
                break;
            }
            case Event::kOut:
                --s.way, --working_;
                hold(e.node, e.item, way(e.node));
                begin(e.node);
                made_room(e.node);
                break;
        }
        if (working_ == 0 && held_ > 0) {
            // Nothing is under way and something is held: if it is a stage's,
            // it is held for good (its room is made only by what waits for it).
            std::string who;
            for (int k = 0; k < n; ++k)
                if (at(k).stuck || (!node(k).source && !at(k).held.empty())) {
                    const auto b = std::ranges::find(stuck_, k, &Held::node);
                    const int to = b != stuck_.end() ? b->to : at(k).held.front().to;
                    who += (who.empty() ? "" : ", ") + node(k).name + " waits for room in " + node(to).name;
                }
            if (!who.empty()) return a.why = "It locks up: " + who, a;
        }
    }
    if (!counted || now_ <= from) return a.why = "Too little gets through to say anything of it", a;

    const double seconds = static_cast<double>(now_ - from) * tick_;
    for (int k = 0; k < n; ++k) {
        const QueueNode& q = node(k);
        Station& s = at(k);
        levels(k);
        QueueNumbers v;
        v.in = static_cast<double>(q.source ? s.left : s.came) / seconds, v.out = static_cast<double>(s.left) / seconds;
        v.lost = static_cast<double>(s.lost) / seconds;
        v.busy = q.source ? 0 : s.busy.mean(now_, from) / q.servers;
        v.blocked = q.source ? 0 : std::min(1.0, s.blocked.mean(now_, from) / q.servers);
        v.waiting = s.waiting.mean(now_, from);
        v.wait = q.source ? (v.out > 0 ? v.waiting / v.out : 0) : s.waited ? s.waits / static_cast<double>(s.waited) * tick_ : 0;
        v.inside = s.inside.mean(now_, from);
        v.stay = q.source ? v.wait : s.stayed ? s.stays / static_cast<double>(s.stayed) * tick_ : 0;
        v.full = s.full.mean(now_, from), v.door = s.door.mean(now_, from);
        if (s.waiting.now >= static_cast<double>(kLengths) || s.lengths.size() >= kLengths) {
            v.most = -1;
        } else {
            double under = 0;
            for (const double t : s.lengths) under += t;
            double sum = 0;
            for (size_t i = 0; i < s.lengths.size(); ++i)
                if (sum += s.lengths[i]; sum >= 0.99 * under) {
                    v.most = static_cast<double>(i);
                    break;
                }
        }
        // Without end: in the second half far more than in the first (three
        // times as many, of one that grows steadily), and no few of all that came.
        if (halfway && now_ > half && (q.source ? !q.max : q.buffer < 0)) {
            const double early = s.early, late = (v.waiting * static_cast<double>(now_ - from) - early * static_cast<double>(half - from)) / static_cast<double>(now_ - half);
            if (late > 2 * early && s.waiting.now > 0.01 * static_cast<double>(q.source ? s.left + s.held.size() : s.came)) v.grows = s.waiting.now / seconds;
        }
        a.nodes.push_back(v);
        a.inside += v.inside;
    }
    a.through = static_cast<double>(out_) / seconds, a.lost = static_cast<double>(lost_) / seconds;
    if (!times_.empty()) {
        double sum = 0;
        for (const float t : times_) sum += static_cast<double>(t);
        a.mean = sum / static_cast<double>(times_.size());
        // Its error, from how twenty stretches of it differ (one item's time is much like the next's).
        constexpr size_t kParts = 20;
        if (const size_t each = times_.size() / kParts; each > 0) {
            double off = 0;
            for (size_t p = 0; p < kParts; ++p) {
                double of = 0;
                for (size_t i = p * each; i < (p + 1) * each; ++i) of += static_cast<double>(times_[i]);
                off += (of / static_cast<double>(each) - a.mean) * (of / static_cast<double>(each) - a.mean);
            }
            a.error = 2.093 * std::sqrt(off / (kParts - 1) / kParts);
        }
        auto part = [&](double p) {
            const auto it = times_.begin() + static_cast<std::ptrdiff_t>(p * static_cast<double>(times_.size() - 1));
            std::ranges::nth_element(times_, it);
            return static_cast<double>(*it);
        };
        a.p50 = part(0.5), a.p95 = part(0.95), a.p99 = part(0.99);
    }
    a.seen = a.mean;
    if (std::ranges::any_of(a.nodes, [](const QueueNumbers& v) { return v.grows > 0; })) a.mean = -1;
    return a;
}

}  // namespace

QueueAnswer queue_simulate(const QueueModel& m, u64 items, std::stop_token stop) { return Simulation(m, items, std::move(stop)).run(); }

}  // namespace blit
