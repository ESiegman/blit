#include "vcdsplice.hpp"

#include <algorithm>
#include <unordered_map>
#include <vector>

namespace blit {

namespace {

bool space(char c) { return c == ' ' || c == '\t' || c == '\n' || c == '\r'; }

struct Words {
    std::string_view s;
    size_t i = 0;
    std::string_view next() {
        while (i < s.size() && space(s[i])) ++i;
        const size_t a = i;
        while (i < s.size() && !space(s[i])) ++i;
        return s.substr(a, i - a);
    }
    void past_end() {
        for (std::string_view w = next(); !w.empty() && w != "$end";) w = next();
    }
};

struct Var {
    std::string path, bits;  // (bits: how many, and which: the same signal has the same)
    size_t signal = 0;
};
// A dump read a change at a time.
struct Dump {
    Words w;
    std::string header;          // (as it was, without blit's own)
    std::vector<Var> vars;       // (those kept)
    std::vector<std::string_view> ids;
    std::unordered_map<std::string_view, size_t> by_id;
    std::vector<std::string> now;  // each signal's value, as written ("1", "b101", "r1.5")
    u64 tick = 1;                  // in femtoseconds
    u64 time = 0;
    bool ok = false;

    explicit Dump(std::string_view text) : w{text, 0} {
        std::vector<std::string> scopes;
        std::vector<bool> own;  // (blit's)
        for (;;) {
            const size_t from = w.i;
            const std::string_view word = w.next();
            if (word.empty()) return;
            const size_t at = static_cast<size_t>(word.data() - text.data());
            if (word == "$enddefinitions") {
                w.past_end();
                header += "$enddefinitions $end\n";
                break;
            }
            if (word == "$scope") {
                w.next();
                const std::string name(w.next());
                w.past_end();
                const bool mine = (!own.empty() && own.back()) || name.starts_with("blit_checkpoint_cut");
                scopes.push_back((scopes.empty() ? std::string() : scopes.back() + ".") + name);
                own.push_back(mine);
                if (!mine) keep(text, at);
            } else if (word == "$upscope") {
                w.past_end();
                if (scopes.empty()) return;
                if (!own.back()) keep(text, at);
                scopes.pop_back(), own.pop_back();
            } else if (word == "$var") {
                w.next();
                const std::string size(w.next());
                const std::string_view id = w.next();
                const std::string name(w.next());
                std::string range;
                for (std::string_view r = w.next(); !r.empty() && r != "$end"; r = w.next()) range += r;
                if ((!own.empty() && own.back()) || name.starts_with("blit_")) continue;
                const auto [it, fresh] = by_id.try_emplace(id, ids.size());
                if (fresh) ids.push_back(id);
                // (A range written onto the name is the same signal's: a[7:0], a [7:0].)
                std::string whole = (scopes.empty() ? std::string() : scopes.back() + ".") + name + range;
                vars.push_back({std::move(whole), size, it->second});
                keep(text, at);
            } else if (word == "$timescale") {
                std::string scale;
                for (std::string_view r = w.next(); !r.empty() && r != "$end"; r = w.next()) scale += r;
                u64 n = 0;
                size_t k = 0;
                for (; k < scale.size() && scale[k] >= '0' && scale[k] <= '9'; ++k) n = n * 10 + static_cast<u64>(scale[k] - '0');
                const std::string unit = scale.substr(k);
                tick = (n ? n : 1) * (unit == "s" ? 1'000'000'000'000'000 : unit == "ms" ? 1'000'000'000'000 : unit == "us" ? 1'000'000'000 : unit == "ns" ? 1'000'000 : unit == "ps" ? 1000 : 1);
                keep(text, at);
            } else if (word[0] == '$') {
                w.past_end();
                keep(text, at);
            } else {
                w.i = from;  // (changes with no $enddefinitions)
                break;
            }
        }
        now.resize(ids.size());
        ok = !scopes.empty() || !vars.empty() || text.find("$scope") != std::string_view::npos;
    }
    void keep(std::string_view text, size_t from) { (header += text.substr(from, w.i - from)) += '\n'; }

    // The changes until a time that is past `until` (femtoseconds): each given to `f` with its signal. False at the end.
    // The time reached is left in `time`; a time past `until` is not read over.
    template <class F> bool changes(u64 until, const F& f) {
        for (;;) {
            const size_t before = w.i;
            const std::string_view word = w.next();
            if (word.empty()) return false;
            const char c = word[0];
            if (c == '#') {
                u64 t = 0;
                for (const char d : word.substr(1))
                    if (d >= '0' && d <= '9') t = t * 10 + static_cast<u64>(d - '0');
                if (t * tick > until) {
                    w.i = before;
                    return true;
                }
                time = t * tick;
            } else if (c == '$') {
                if (word == "$comment") w.past_end();
            } else {
                std::string_view value, id;
                if (c == 'b' || c == 'B' || c == 'r' || c == 'R' || c == 's' || c == 'S') value = word, id = w.next();
                else value = word.substr(0, 1), id = word.substr(1);
                const auto it = by_id.find(id);
                if (it == by_id.end()) continue;
                now[it->second].assign(value);
                f(it->second);
            }
        }
    }
    // The next time there is (UINT64_MAX: none).
    u64 next_time() const {
        Words k = w;
        for (std::string_view x = k.next(); !x.empty(); x = k.next())
            if (x[0] == '#') {
                u64 t = 0;
                for (const char d : x.substr(1))
                    if (d >= '0' && d <= '9') t = t * 10 + static_cast<u64>(d - '0');
                return t * tick;
            }
        return ~u64{0};
    }
};

// A value in one way of writing it: no digit in front that says nothing.
std::string_view plain(std::string_view v) {
    if (v.empty() || (v[0] != 'b' && v[0] != 'B')) return v;
    v.remove_prefix(1);
    while (v.size() > 1 && ((v[0] == '0' && (v[1] == '0' || v[1] == '1')) || (v[0] == v[1] && (v[0] == 'x' || v[0] == 'z')))) v.remove_prefix(1);
    return v;
}

void put(std::string* out, const std::string& value, std::string_view id) {
    *out += value;
    if (value.size() > 1) *out += ' ';
    (*out += id) += '\n';
}

}  // namespace

bool vcd_join(const std::string_view* base, std::string_view again, u64 fs, std::string* out, std::string* why) {
    Dump b(again);
    out->clear();
    if (!b.ok) return *why = "the run wrote no waves blit can read", false;
    *out = b.header;
    out->reserve(again.size() + (base ? base->size() / 2 : 0));
    auto step = [&](u64 t) { (*out += '#') += std::to_string(t / b.tick) + "\n"; };
    if (base) {
        Dump a(*base);
        if (!a.ok) return *why = "the kept run's waves cannot be read", false;
        std::unordered_map<std::string_view, size_t> where;
        for (const Var& v : a.vars) where.try_emplace(v.path, &v - a.vars.data());
        std::vector<std::vector<size_t>> into(a.ids.size());  // (a signal of the kept run's: the new one's that are it)
        std::vector<bool> placed(b.ids.size());
        for (const Var& v : b.vars) {
            const auto it = where.find(v.path);
            if (it == where.end() || a.vars[it->second].bits != v.bits || placed[v.signal]) continue;
            into[a.vars[it->second].signal].push_back(v.signal);
            placed[v.signal] = true;
        }
        std::vector<std::string> now(b.ids.size());
        u64 said = ~u64{0};
        a.changes(fs, [&](size_t s) {
            for (const size_t k : into[s]) {
                if (now[k] == a.now[s]) continue;
                if (said != a.time) step(said = a.time);
                put(out, now[k] = a.now[s], b.ids[k]);
            }
        });
        // (What it wrote before it woke is of a design asleep; at the time it did, only what is not as it was.)
        b.changes(fs, [](size_t) {});
        bool any = said == fs;
        for (size_t k = 0; k < now.size(); ++k) {
            if (b.now[k].empty() || plain(b.now[k]) == plain(now[k])) continue;
            if (!any) step(fs), any = true;
            put(out, b.now[k], b.ids[k]);
        }
    }
    // The rest, as it comes.
    u64 said = ~u64{0};
    for (u64 t = base ? b.next_time() : 0;;) {
        const bool more = b.changes(t, [&](size_t s) {
            if (said != b.time) step(said = b.time);
            put(out, b.now[s], b.ids[s]);
        });
        if (!more) break;
        t = b.next_time();
        if (t == ~u64{0}) break;
    }
    if (b.time > fs && said != b.time) step(b.time);  // (its end)
    return true;
}

VcdCompared vcd_compare(std::string_view one, std::string_view two, u64 fs) {
    VcdCompared out;
    Dump a(one), b(two);
    if (!a.ok || !b.ok) return out.why = "there are no waves to compare", out;
    out.ok = true;
    struct Pair {
        const Var *a, *b;
    };
    std::unordered_map<std::string_view, const Var*> where;
    for (const Var& v : a.vars) where.try_emplace(v.path, &v);
    std::vector<Pair> pairs;
    std::vector<std::vector<size_t>> of_a(a.ids.size()), of_b(b.ids.size());
    for (const Var& v : b.vars) {
        const auto it = where.find(v.path);
        if (it == where.end() || it->second->bits != v.bits) continue;
        of_a[it->second->signal].push_back(pairs.size()), of_b[v.signal].push_back(pairs.size());
        pairs.push_back({it->second, &v});
    }
    out.signals = pairs.size();
    auto differs = [&](size_t p) { return plain(a.now[pairs[p].a->signal]) != plain(b.now[pairs[p].b->signal]); };
    auto found = [&](u64 t, const std::vector<size_t>& asked) {
        std::vector<size_t> bad;
        for (const size_t p : asked)
            if (differs(p) && std::ranges::find(bad, p) == bad.end()) bad.push_back(p);
        if (bad.empty()) return false;
        const Pair& p = pairs[bad[0]];
        out.first = VcdDifference{t, p.a->path, std::string(plain(a.now[p.a->signal])), std::string(plain(b.now[p.b->signal])), bad.size() - 1};
        return true;
    };
    std::vector<size_t> asked(pairs.size());
    for (size_t k = 0; k < asked.size(); ++k) asked[k] = k;
    for (u64 t = fs;;) {
        const bool more_a = a.changes(t, [&](size_t s) { asked.insert(asked.end(), of_a[s].begin(), of_a[s].end()); });
        const bool more_b = b.changes(t, [&](size_t s) { asked.insert(asked.end(), of_b[s].begin(), of_b[s].end()); });
        out.end = std::max(a.time, b.time);
        if (found(t, asked)) return out;
        asked.clear();
        if (more_a != more_b) break;
        const u64 next = std::min(more_a ? a.next_time() : ~u64{0}, more_b ? b.next_time() : ~u64{0});
        if (next == ~u64{0}) break;
        t = next;
    }
    // (One of them ends here, and the other goes on.)
    const u64 ends = std::min(a.time, b.time);
    a.changes(~u64{0} - 1, [](size_t) {}), b.changes(~u64{0} - 1, [](size_t) {});
    out.end = std::max(a.time, b.time);
    if (a.time != b.time) out.first = VcdDifference{ends, "the end of the run", std::to_string(a.time / a.tick), std::to_string(b.time / b.tick), 0};
    return out;
}

}  // namespace blit
