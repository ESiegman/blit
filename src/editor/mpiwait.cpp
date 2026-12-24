#include "mpiwait.hpp"

#include <algorithm>
#include <charconv>
#include <cmath>
#include <cstdio>
#include <map>
#include <numeric>
#include <set>
#include <tuple>
#include <utility>

#include "mpioutput.hpp"
#include "shell.hpp"
#include "strutil.hpp"

namespace blit {

namespace {

constexpr std::string_view kMark = "==blit== ";
constexpr double kLittle = 0.03;       // of the run: less lost than this is nothing to say
constexpr double kStepLittle = 0.05;   // of a step, between the ranks that waited least and most
constexpr double kStepLeast = 20'000;  // ns: no clock's or scheduler's noise

// The numbers of a line, one after another (what is not one ends them).
struct Numbers {
    std::string_view s;
    bool ok = true;
    template <class N>
    N next() {
        while (!s.empty() && s[0] == ' ') s.remove_prefix(1);
        N n{};
        const auto [end, e] = std::from_chars(s.data(), s.data() + s.size(), n);
        if (e != std::errc() || (end != s.data() + s.size() && *end != ' ')) return ok = false, N{};
        s.remove_prefix(static_cast<size_t>(end - s.data()));
        return n;
    }
    int site() {  // ("-": none)
        while (!s.empty() && s[0] == ' ') s.remove_prefix(1);
        if (s != "-" && !s.starts_with("- ")) return next<int>();
        s.remove_prefix(1);
        return -1;
    }
};

MpiRound join(const MpiRound& a, const MpiRound& b) {
    MpiRound r = a.top_ns >= b.top_ns ? a : b;
    r.leave = b.leave, r.wait = a.wait + b.wait, r.other = a.other + b.other, r.site = b.site;
    return r;
}
MpiSlot join(const MpiSlot& a, const MpiSlot& b) { return {a.ns + b.ns, a.ns >= b.ns ? a.top : b.top}; }

// Each two of them one.
template <class R>
void halve(std::vector<R>* v) {
    for (size_t i = 0; i < v->size(); i += 2) (*v)[i / 2] = i + 1 < v->size() ? join((*v)[i], (*v)[i + 1]) : (*v)[i];
    v->resize((v->size() + 1) / 2);
}

std::string percent(double k) { return std::to_string(static_cast<int>(std::lround(k * 100))) + "%"; }

std::string leaf(const std::string& path) { return std::string(path_base(path)); }

// Who held a step up: the ranks that waited least, where the others waited
// a good deal more. Given each rank's wait and the step's length.
struct Late {
    std::vector<size_t> who;
    double idle = 0, alike = 0;  // what a rank lost to them, and what all lost alike (the mean, ns)
};
Late late_in(const std::vector<double>& wait, double length) {
    Late l;
    if (wait.empty()) return l;
    const auto [low, high] = std::ranges::minmax(wait);
    l.alike = low;
    l.idle = std::accumulate(wait.begin(), wait.end(), 0.0) / static_cast<double>(wait.size()) - low;
    if (high - low < std::max(kStepLeast, length * kStepLittle)) return l;
    for (size_t r = 0; r < wait.size(); ++r)
        if (wait[r] - low <= 0.25 * (high - low)) l.who.push_back(r);
    if (l.who.size() * 2 > wait.size()) l.who.clear();  // (most were as late: it is some that were early)
    return l;
}

}  // namespace

bool mpi_waits_add(MpiWaits* w, std::string_view text, std::string* why) {
    MpiRank r;
    std::map<int, int> site;  // (the rank's number of one: ours)
    const auto ours = [&](int n) {
        const auto it = site.find(n);
        return it == site.end() ? -1 : it->second;
    };
    std::map<std::tuple<std::string, std::string, u64>, int> known;
    for (size_t i = 0; i < w->sites.size(); ++i) known[{w->sites[i].call, w->sites[i].module, w->sites[i].offset}] = static_cast<int>(i);
    std::vector<MpiSite> sites = w->sites;
    int size = 0;
    bool first = true;
    for (size_t at = 0; at < text.size();) {
        const size_t nl = std::min(text.find('\n', at), text.size());
        const std::string_view line = text.substr(at, nl - at);
        at = nl + 1;
        if (std::exchange(first, false)) {
            if (line == "blit-mpi 1") continue;
            return *why = "it is not a record of blit's", false;
        }
        const size_t sp = line.find(' ');
        const std::string_view key = line.substr(0, sp);
        Numbers n{sp == std::string_view::npos ? std::string_view() : line.substr(sp)};
        if (key == "rank") {
            r.rank = n.next<int>(), size = n.next<int>();
        } else if (key == "span") {
            r.span = n.next<u64>();
        } else if (key == "threads") {
            r.threads = n.next<u64>();
        } else if (key == "joined") {
            r.joined = std::max<u64>(1, n.next<u64>());
        } else if (key == "site") {
            MpiSite s;
            const int id = n.next<int>();
            s.calls = n.next<u64>(), s.ns = n.next<u64>(), s.most = n.next<u64>(), s.offset = n.next<u64>();
            const std::string_view rest = str_trim(n.s);
            const size_t gap = rest.find(' ');
            s.call = rest.substr(0, gap);
            if (gap != std::string_view::npos) s.module = rest.substr(gap + 1);
            if (s.call.ends_with("_c")) s.call.resize(s.call.size() - 2);
            const auto [it, fresh] = known.emplace(std::tuple{s.call, s.module, s.offset}, static_cast<int>(sites.size()));
            site[id] = it->second;
            if (fresh) {
                sites.push_back(std::move(s));
            } else {
                MpiSite& o = sites[static_cast<size_t>(it->second)];
                o.calls += s.calls, o.ns += s.ns, o.most = std::max(o.most, s.most);
            }
        } else if (key == "r") {
            MpiRound x;
            x.leave = n.next<u64>(), x.wait = n.next<u64>(), x.other = n.next<u64>();
            x.site = ours(n.site()), x.top = ours(n.site()), x.top_ns = n.next<u64>();
            if (n.ok) r.rounds.push_back(x);
        } else if (key == "slots") {
            r.slot_ns = n.next<u64>();
        } else if (key == "s") {
            MpiSlot x;
            x.ns = n.next<u64>(), x.top = ours(n.site());
            if (n.ok) r.slots.push_back(x);
        } else if (key == "end") {
            r.whole = true;
        }
        if (!n.ok && at < text.size()) return *why = "a line of it is damaged: " + std::string(line.substr(0, 60)), false;
    }
    if (size <= 0 || r.rank < 0 || r.rank >= size) return *why = "it says no rank", false;
    if (!r.whole) return *why = "rank " + std::to_string(r.rank) + "'s is cut short", false;
    if (std::ranges::any_of(w->ranks, [&](const MpiRank& o) { return o.rank == r.rank; })) return *why = "rank " + std::to_string(r.rank) + " is there twice", false;
    w->size = std::max(w->size, size);
    w->sites = std::move(sites);
    w->ranks.push_back(std::move(r));
    return true;
}

void mpi_waits_done(MpiWaits* w) {
    std::ranges::sort(w->ranks, {}, &MpiRank::rank);
    if (w->ranks.empty()) return;
    // (Ranks told to end may be a few calls apart: as many rounds as all have, each as many of the program's.)
    w->joined = std::ranges::max(w->ranks, {}, &MpiRank::joined).joined;
    const u64 slot = std::ranges::max(w->ranks, {}, &MpiRank::slot_ns).slot_ns;
    size_t rounds = ~size_t{0}, slots = 0;
    for (MpiRank& r : w->ranks) {
        while (r.joined < w->joined) halve(&r.rounds), r.joined *= 2;
        while (r.slot_ns && r.slot_ns < slot) halve(&r.slots), r.slot_ns *= 2;
        rounds = std::min(rounds, r.rounds.size()), slots = std::max(slots, r.slots.size());
    }
    for (MpiRank& r : w->ranks) r.rounds.resize(rounds), r.slots.resize(slots);
}

// ---- the calls' lines

std::vector<MpiAsk> mpi_sites_ask(const MpiWaits& w) {
    std::vector<MpiAsk> out;
    for (size_t i = 0; i < w.sites.size(); ++i) {
        if (w.sites[i].module.empty() || w.sites[i].module == "?") continue;
        auto it = std::ranges::find(out, w.sites[i].module, &MpiAsk::module);
        if (it == out.end()) it = out.insert(out.end(), {w.sites[i].module, {}});
        it->sites.push_back(i);
    }
    return out;
}

std::string mpi_sites_script(const std::vector<MpiAsk>& ask, const MpiWaits& w) {
    std::string s = "if [ \"$(uname -s)\" = Darwin ]; then\n";
    // (atos is told where the image would be: at the usual place, wherever it says itself.)
    constexpr u64 kBase = 0x100000000;
    const auto each = [&](const char* before, const char* after, u64 base) {
        for (size_t i = 0; i < ask.size(); ++i) {
            s += "echo '" + std::string(kMark) + std::to_string(i) + "'\n" + before + sh_word(ask[i].module) + after;
            for (const size_t k : ask[i].sites) s += " " + hex_u64(base + w.sites[k].offset);
            s += " 2>/dev/null\n";
        }
    };
    each("atos -fullPath -o ", " -l 0x100000000", kBase);
    s += "else\na=$(command -v addr2line || command -v llvm-addr2line || echo addr2line)\n";
    each("\"$a\" -f -C -e ", "", 0);
    return s + "fi\ntrue\n";
}

void mpi_sites_place(MpiWaits* w, const std::vector<MpiAsk>& ask, std::string_view said) {
    const MpiAsk* of = nullptr;
    size_t nth = 0;
    std::string function;
    bool have = false;
    const auto put = [&](std::string_view fn, std::string_view place) {
        if (!of || nth >= of->sites.size()) return;
        MpiSite& s = w->sites[of->sites[nth++]];
        if (fn != "??") s.function = fn;
        // ("/p/solver.c:45 (discriminator 3)")
        place = place.substr(0, place.find(" (discriminator"));
        const size_t colon = place.rfind(':');
        if (colon == std::string_view::npos || place.starts_with("??")) return;
        u32 line = 0;
        std::from_chars(place.data() + colon + 1, place.data() + place.size(), line);
        if (line) s.file = place.substr(0, colon), s.line = line;
    };
    for (const std::string_view l : str_split(said, '\n')) {
        if (l.starts_with(kMark)) {
            size_t i = ask.size();
            std::from_chars(l.data() + kMark.size(), l.data() + l.size(), i);
            of = i < ask.size() ? &ask[i] : nullptr, nth = 0, have = false;
        } else if (l.empty()) {
            continue;
        } else if (const size_t in = l.find(" (in "); in != std::string_view::npos) {  // atos: main (in solver) (/p/solver.c:45)
            const size_t open = l.rfind('(');
            put(l.substr(0, in), l.ends_with(')') && open > in + 1 ? l.substr(open + 1, l.size() - open - 2) : std::string_view());
        } else if (!have) {
            function = l, have = true;
        } else {
            put(function, l), have = false;
        }
    }
}

std::string mpi_site_words(const MpiSite& s) {
    if (s.line) return s.call + " at " + leaf(s.file) + ":" + std::to_string(s.line);
    if (!s.function.empty()) return s.call + " in " + s.function + "()";
    return s.module.empty() || s.module == "?" ? s.call : s.call + " in " + leaf(s.module) + " (" + hex_u64(s.offset) + ")";
}

// ---- steps

std::vector<MpiStepRule> mpi_step_rules(const MpiWaits& w) {
    std::vector<MpiStepRule> out;
    if (w.ranks.empty()) return out;
    const std::vector<MpiRound>& rounds = w.ranks[0].rounds;
    if (w.joined == 1) {
        std::map<int, size_t> count;
        for (const MpiRound& r : rounds) ++count[r.site];
        for (const auto& [site, n] : count)
            if (site >= 0 && n > 1) out.push_back({site, 1, false, n, "each " + mpi_site_words(w.sites[static_cast<size_t>(site)])});
        std::ranges::stable_sort(out, std::greater<>(), &MpiStepRule::steps);
    }
    if (rounds.size() > 1)
        out.push_back({-1, 1, false, rounds.size(), w.joined == 1 ? std::string("each operation of all the ranks") : "every " + std::to_string(w.joined) + " operations of all the ranks"});
    out.push_back({-1, 1, true, w.ranks[0].slots.size(), "slices of time"});
    return out;
}

size_t mpi_step_rule_best(const MpiWaits& w, const std::vector<MpiStepRule>& rules) {
    if (rules.empty()) return 0;
    const std::vector<MpiRound>& rounds = w.ranks[0].rounds;
    size_t best = rules.size(), most = rules.size();
    for (size_t i = 0; i < rules.size(); ++i) {
        if (rules[i].site < 0) continue;
        // (A program's time step holds the calls inside it: the least often
        // made, of those made through most of the run.)
        const auto here = [&](const MpiRound& r) { return r.site == rules[i].site; };
        const auto from = std::ranges::find_if(rounds, here);
        const auto to = std::find_if(rounds.rbegin(), rounds.rend(), here);
        if ((to->leave - from->leave) * 2 < rounds.back().leave) continue;
        if (most == rules.size() || rules[i].steps > rules[most].steps) most = i;
        if (rules[i].steps >= 10 && (best == rules.size() || rules[i].steps < rules[best].steps)) best = i;
    }
    if (best < rules.size()) return best;
    if (most < rules.size() && rules[most].steps >= 4) return most;
    for (size_t i = 0; i < rules.size(); ++i)
        if (rules[i].site < 0 && !rules[i].time && rules[i].steps >= 8) return i;
    return rules.size() - 1;
}

MpiMap mpi_map(const MpiWaits& w, const MpiStepRule& rule, size_t most) {
    MpiMap m;
    m.rule = rule;
    const size_t n = w.ranks.size();
    m.of_rank.resize(n), m.held_ns.resize(n);
    if (!n) return m;

    // Each rank's steps.
    std::vector<std::vector<MpiCell>> steps(n);
    for (size_t r = 0; r < n; ++r) {
        const MpiRank& of = w.ranks[r];
        std::vector<MpiCell>& out = steps[r];
        if (rule.time) {
            for (size_t i = 0; i < of.slots.size(); ++i) {
                const u64 from = i * of.slot_ns, to = std::min(of.span, from + of.slot_ns);
                out.push_back({to > from ? to - from : 0, of.slots[i].ns, of.slots[i].top});
            }
            continue;
        }
        MpiCell c;
        std::map<int, u64> at;
        u64 from = 0;
        u32 in = 0;
        const auto end = [&] {
            u64 top = 0;
            for (const auto& [site, ns] : at)
                if (ns > top) top = ns, c.top = site;
            out.push_back(std::exchange(c, {}));
            at.clear(), in = 0;
        };
        for (const MpiRound& x : of.rounds) {
            c.ns += x.leave > from ? x.leave - from : 0, c.wait += x.wait + x.other;
            at[x.site] += x.wait;
            if (x.top >= 0) at[x.top] += x.top_ns;
            from = x.leave, ++in;
            if (rule.site >= 0 ? x.site == rule.site : in == rule.rounds) end();
        }
        if (in) end();  // (after the last of them)
    }
    const size_t all = steps[0].size();

    // Who held them up: from one operation of all to the next, whatever a
    // step is taken to be (a step whose every part another rank was late for
    // has them all wait alike); where there are hardly any, slice by slice.
    MpiVerdict& v = m.verdict;
    const bool by_round = w.ranks[0].rounds.size() >= 4;
    const size_t parts = by_round ? w.ranks[0].rounds.size() : w.ranks[0].slots.size();
    double lost = 0, alike = 0, length = 0;
    std::vector<Late> late;
    std::vector<double> wait(n);
    for (size_t i = 0; i < parts; ++i) {
        double long_ = 0;
        for (size_t r = 0; r < n; ++r) {
            const MpiRank& of = w.ranks[r];
            const u64 from = !by_round ? i * of.slot_ns : i ? of.rounds[i - 1].leave : 0, to = !by_round ? std::min(of.span, from + of.slot_ns) : of.rounds[i].leave;
            wait[r] = static_cast<double>(by_round ? of.rounds[i].wait + of.rounds[i].other : of.slots[i].ns);
            long_ += to > from ? static_cast<double>(to - from) / static_cast<double>(n) : 0;
        }
        Late l = late_in(wait, long_);
        for (const size_t r : l.who) m.held_ns[r] += l.idle;
        v.steps += !l.who.empty();
        lost += l.idle, alike += l.alike, length += long_;
        late.push_back(std::move(l));
    }
    v.lost = length > 0 ? lost / length : 0, v.alike = length > 0 ? alike / length : 0, v.lost_ns = static_cast<u64>(lost);
    std::set<size_t> group;
    if (v.lost < kLittle) {
        v.kind = v.alike >= 0.3 ? MpiVerdict::kAlike : MpiVerdict::kEven;
    } else {
        const double top = std::ranges::max(m.held_ns);
        for (size_t r = 0; r < n; ++r)
            if (top > 0 && m.held_ns[r] >= top / 2) group.insert(r);
        double theirs = 0;
        for (const Late& l : late)
            if (std::ranges::any_of(l.who, [&](size_t r) { return group.contains(r); })) theirs += l.idle, ++v.held;
        // (Much more of it than so many ranks would have by chance.)
        const double share = static_cast<double>(group.size()) / static_cast<double>(n);
        v.kind = !group.empty() && share <= 0.5 && theirs >= lost * (0.5 + share / 2) ? MpiVerdict::kSlow : MpiVerdict::kMoves;
        if (v.kind == MpiVerdict::kSlow) {
            for (const size_t r : group) v.slow.push_back(w.ranks[r].rank);
            v.lost = theirs / length, v.lost_ns = static_cast<u64>(theirs);
        } else {
            group.clear();
        }
    }
    std::map<int, u64> at;
    for (size_t r = 0; r < n; ++r) {
        if (group.contains(r)) continue;
        for (const MpiRound& x : w.ranks[r].rounds) {
            at[x.site] += x.wait;
            if (x.top >= 0) at[x.top] += x.top_ns;
        }
        if (w.ranks[r].rounds.size() <= 1)
            for (const MpiSlot& x : w.ranks[r].slots) at[x.top] += x.ns;
    }
    at.erase(-1);
    if (!at.empty()) v.where = std::ranges::max_element(at, {}, [](const auto& p) { return p.second; })->first;

    // As columns.
    m.all = all, m.per = std::max<size_t>(1, (all + most - 1) / std::max<size_t>(1, most));
    m.steps = (all + m.per - 1) / m.per;
    m.cells.resize(n * m.steps);
    for (size_t r = 0; r < n; ++r) {
        std::vector<u64> top(m.steps);
        for (size_t s = 0; s < all; ++s) {
            const MpiCell& c = steps[r][s];
            MpiCell& o = m.cells[r * m.steps + s / m.per];
            o.ns += c.ns, o.wait += c.wait;
            if (c.top >= 0 && c.wait >= top[s / m.per]) top[s / m.per] = c.wait, o.top = c.top;
            m.of_rank[r].ns += c.ns, m.of_rank[r].wait += c.wait;
        }
    }
    for (size_t s = 0; s < m.steps; ++s) {
        double long_ = 0;
        for (size_t r = 0; r < n; ++r) wait[r] = static_cast<double>(m.at(r, s).wait), long_ += static_cast<double>(m.at(r, s).ns) / static_cast<double>(n);
        const Late l = late_in(wait, long_);
        m.late.push_back(l.who.empty() ? -1 : static_cast<int>(*std::ranges::min_element(l.who, {}, [&](size_t r) { return wait[r]; })));
    }
    return m;
}

// ---- in words

std::string mpi_time_words(double ns) {
    static constexpr std::pair<double, const char*> kUnits[] = {{1e9, " s"}, {1e6, " ms"}, {1e3, " \xC2\xB5s"}, {1, " ns"}};
    for (const auto& [unit, word] : kUnits) {
        if (ns < unit && unit > 1) continue;
        const double v = ns / unit;
        char b[32];
        std::snprintf(b, sizeof b, v >= 99.95 || unit == 1 ? "%.0f" : v >= 9.995 ? "%.1f" : "%.2f", v);
        return b + std::string(word);
    }
    return "0 ns";
}

std::string mpi_verdict_words(const MpiWaits& w, const MpiMap& m) {
    const MpiVerdict& v = m.verdict;
    const std::string at = v.where < 0 ? std::string() : ", most of it in " + mpi_site_words(w.sites[static_cast<size_t>(v.where)]);
    switch (v.kind) {
        case MpiVerdict::kSlow: {
            const bool one = v.slow.size() == 1;
            return (one ? "Rank " : "Ranks ") + mpi_ranks_words(v.slow) + (one ? " is slow" : " are slow") + ": the others wait for " + (one ? "it " : "them ") + percent(v.lost) + " of the run (" +
                   mpi_time_words(static_cast<double>(v.lost_ns)) + " each)" + at;
        }
        case MpiVerdict::kMoves: return "The ranks wait for one another " + percent(v.lost) + " of the run, not for the same one each time" + at;
        case MpiVerdict::kAlike: return "Every rank waits alike, " + percent(v.alike) + " of the run: for the messages themselves, not for a slow rank" + at;
        case MpiVerdict::kEven: break;
    }
    return "The work is even: the ranks wait for one another " + (v.lost < 0.005 ? std::string("less than 1%") : percent(v.lost)) + " of the run";
}

std::string mpi_step_words(const MpiMap& m, size_t step) {
    if (m.rule.time) {
        u64 from = 0;
        for (size_t s = 0; s < step; ++s) from += m.at(0, s).ns;
        return mpi_time_words(static_cast<double>(from)) + " to " + mpi_time_words(static_cast<double>(from + m.at(0, step).ns));
    }
    const size_t from = step * m.per + 1, to = std::min(m.all, from + m.per - 1);
    return from == to ? "step " + std::to_string(from) : "steps " + std::to_string(from) + "-" + std::to_string(to);
}

std::string mpi_cell_words(const MpiWaits& w, const MpiMap& m, size_t rank, size_t step) {
    const MpiCell& c = m.at(rank, step);
    std::string s = "rank " + std::to_string(w.ranks[rank].rank) + ", " + mpi_step_words(m, step) + ": waited " + mpi_time_words(static_cast<double>(c.wait));
    if (!m.rule.time) s += " of " + mpi_time_words(static_cast<double>(c.ns));
    s += " (" + percent(c.share()) + ")";
    if (c.top >= 0) s += ", most in " + mpi_site_words(w.sites[static_cast<size_t>(c.top)]);
    if (m.late[step] == static_cast<int>(rank)) s += " \xC2\xB7 the others waited for it";
    return s;
}

size_t mpi_worst_step(const MpiMap& m, int rank) {
    size_t best = m.steps;
    double most = 0;
    const size_t n = m.of_rank.size();
    for (size_t s = 0; s < m.steps; ++s) {
        if (m.late[s] < 0 || (rank >= 0 && m.late[s] != rank)) continue;
        double sum = 0;
        for (size_t r = 0; r < n; ++r) sum += static_cast<double>(m.at(r, s).wait);
        sum = sum / static_cast<double>(n) - static_cast<double>(m.at(static_cast<size_t>(m.late[s]), s).wait);
        if (sum > most) most = sum, best = s;
    }
    return best;
}

}  // namespace blit
