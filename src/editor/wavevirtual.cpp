#include "wavevirtual.hpp"

#include <algorithm>
#include <cctype>
#include <map>
#include <set>
#include <vector>

#include "strutil.hpp"
#include "hdlexpr.hpp"

namespace blit {

namespace {

std::string trim(std::string_view s) { return std::string(str_trim(s, kIsSpace)); }

bool name_char(char c) { return std::isalnum(static_cast<unsigned char>(c)) || c == '_' || c == '.' || c == '$'; }

constexpr std::string_view kPrev = "__prev__";

}  // namespace

bool wave_virtual_parse(std::string_view text, WaveVirtual* out, std::string* why) {
    *out = {};
    const size_t eq = text.find('=');
    if (eq == std::string_view::npos || (eq + 1 < text.size() && text[eq + 1] == '=')) return *why = "name = expression (and @ posedge clk to sample at a clock)", false;
    out->name = trim(text.substr(0, eq));
    if (out->name.empty() || !std::all_of(out->name.begin(), out->name.end(), [](char c) { return std::isalnum(static_cast<unsigned char>(c)) || c == '_'; }) ||
        std::isdigit(static_cast<unsigned char>(out->name[0])))
        return *why = "Not a name for the signal: \"" + out->name + "\" (letters, digits and _)", false;
    std::string rest = trim(text.substr(eq + 1));
    if (const size_t at = rest.rfind('@'); at != std::string::npos) {
        std::string clk = trim(rest.substr(at + 1));
        rest = trim(rest.substr(0, at));
        if (clk.starts_with("(") && clk.ends_with(")")) clk = trim(clk.substr(1, clk.size() - 2));
        if (clk.starts_with("posedge ")) out->edge = 1, clk = trim(clk.substr(8));
        else if (clk.starts_with("negedge ")) out->edge = -1, clk = trim(clk.substr(8));
        else out->edge = 0;
        if (clk.empty() || !std::all_of(clk.begin(), clk.end(), name_char)) return *why = "Not a clock: \"" + clk + "\" (@ posedge clk)", false;
        out->clock = clk;
    }
    out->expr = rest;
    if (out->expr.empty()) return *why = "No expression after =", false;
    if (out->expr.find("prev(") != std::string::npos && out->clock.empty()) return *why = "prev() is the value a sample before: give a clock to sample at (@ posedge clk)", false;
    return true;
}

std::string wave_virtual_text(const WaveVirtual& v) {
    std::string s = v.name + " = " + v.expr;
    if (!v.clock.empty()) s += std::string(" @ ") + (v.edge > 0 ? "posedge " : v.edge < 0 ? "negedge " : "") + v.clock;
    return s;
}

i64 wave_resolve(const Wave& w, const std::string& n, const std::string& scope) {
    i64 var = w.find(n);
    for (std::string at = scope; var < 0 && !at.empty();) {
        var = w.find(at + "." + n);
        const size_t dot = at.rfind('.');
        at.resize(dot == std::string::npos ? 0 : dot);
    }
    for (u32 x = 0; var < 0 && x < w.vars.size(); ++x) {
        const std::string p = w.path(x);
        // (A whole path too: find looks in the first scope of a name, and a dump may have it several times.)
        if (p == n || (p.size() > n.size() && p.ends_with(n) && p[p.size() - n.size() - 1] == '.')) var = x;
    }
    return var;
}

void wave_virtual_whole(const Wave& w, WaveVirtual* v, const std::string& scope) {
    std::string out;
    const std::string& e = v->expr;
    for (size_t i = 0; i < e.size();) {
        const char c = e[i];
        const bool starts = (std::isalpha(static_cast<unsigned char>(c)) || c == '_' || c == '$') && (i == 0 || (e[i - 1] != '\'' && !name_char(e[i - 1])));
        if (!starts) {
            out += c, ++i;
            continue;
        }
        size_t j = i;
        while (j < e.size() && name_char(e[j])) ++j;
        const std::string n = e.substr(i, j - i);
        size_t k = j;
        while (k < e.size() && e[k] == ' ') ++k;
        const i64 var = n == "prev" && k < e.size() && e[k] == '(' ? -1 : wave_resolve(w, n, scope);
        out += var >= 0 ? w.path(static_cast<u32>(var)) : n;
        i = j;
    }
    v->expr = out;
    if (!v->clock.empty())
        if (const i64 var = wave_resolve(w, v->clock, scope); var >= 0) v->clock = w.path(static_cast<u32>(var));
}

bool wave_virtual_run(const Wave& w, const WaveVirtual& v, const std::string& scope, WaveDecoded* out, std::string* why, const std::stop_token& stop) {
    // prev(x) read as a name of its own, __prev__x.
    std::string text;
    for (size_t i = 0; i < v.expr.size();) {
        if (v.expr.compare(i, 5, "prev(") == 0 && (i == 0 || !name_char(v.expr[i - 1]))) {
            const size_t close = v.expr.find(')', i);
            if (close == std::string::npos) return *why = "prev( has no )", false;
            const std::string inner = trim(std::string_view(v.expr).substr(i + 5, close - i - 5));
            if (inner.empty() || !std::all_of(inner.begin(), inner.end(), name_char)) return *why = "prev() takes a signal's name: prev(" + inner + ")", false;
            text += std::string(kPrev) + inner;
            i = close + 1;
            continue;
        }
        text += v.expr[i++];
    }
    HdlExpr e;
    std::string err;
    if (!e.parse(text, &err)) return *why = "Not an expression (" + err + "): " + v.expr, false;
    struct Input {
        const Lane* lane = nullptr;
        bool prev = false;
    };
    std::map<std::string, Input> named;
    std::vector<const Lane*> lanes;
    u32 width = 1;
    for (const std::string& n : e.names()) {
        const bool prev = n.starts_with(kPrev);
        const std::string sig = prev ? n.substr(kPrev.size()) : n;
        const i64 var = wave_resolve(w, sig, scope);
        if (var < 0) return *why = "No signal " + sig + " in the dump", false;
        const Lane& lane = w.lanes[w.vars[static_cast<size_t>(var)].lane];
        if (lane.kind() != LaneKind::kBits) return *why = sig + " is not a signal of bits (a real, a string or an event)", false;
        named[n] = {&lane, prev};
        if (std::ranges::find(lanes, &lane) == lanes.end()) lanes.push_back(&lane);
        width = std::max(width, std::min<u32>(64, lane.width()));
    }
    if (lanes.empty()) return *why = "It names no signal: " + v.expr, false;
    // When it is evaluated: at the clock's edges, else wherever an input changes.
    std::vector<u64> when;
    const Lane* clock = nullptr;
    if (!v.clock.empty()) {
        const i64 cv = wave_resolve(w, v.clock, scope);
        if (cv < 0) return *why = "No clock " + v.clock + " in the dump", false;
        clock = &w.lanes[w.vars[static_cast<size_t>(cv)].lane];
        if (clock->kind() != LaneKind::kBits) return *why = v.clock + " is not a signal of bits", false;
    }
    if (!out) return true;
    if (clock) {
        u64 before = 2;  // (not 0 or 1: the first value is no edge)
        for (u64 i = 0; i < clock->size(); ++i) {
            if (stop.stop_requested()) return *why = "stopped", false;
            const u64 b = clock->xz(i, 0, 1) ? 2 : clock->bits(i, 0, 1);
            if ((v.edge >= 0 && before == 0 && b == 1) || (v.edge <= 0 && before == 1 && b == 0)) when.push_back(clock->time(i));
            before = b;
        }
    } else {
        std::vector<u64> buf(4096);
        for (const Lane* l : lanes)
            for (u64 from = 0; from < l->size();) {
                const u64 got = l->times(from, buf);
                if (!got) break;
                when.insert(when.end(), buf.begin(), buf.begin() + static_cast<std::ptrdiff_t>(got));
                from += got;
            }
        std::ranges::sort(when);
        when.erase(std::ranges::unique(when).begin(), when.end());
    }
    // (A register samples what was there before the edge; logic, what is there at the change.)
    auto read = [&](const Lane& l, u64 t, u64* x) {
        const u64 i = clock ? (t == 0 ? ~0ull : l.at(t - 1)) : l.at(t);
        if (i == ~0ull) return false;
        const u32 bits = std::min<u32>(64, l.width());
        if (l.xz(i, 0, bits)) return false;
        *x = l.bits(i, 0, bits);
        return true;
    };
    std::vector<std::pair<u64, std::pair<u64, bool>>> values;  // (time, (value, known))
    values.reserve(when.size());
    u64 last_sample = ~0ull;
    bool all_bits = true;
    for (const u64 t : when) {
        if (stop.stop_requested()) return *why = "stopped", false;
        u64 r = 0;
        const bool known = e.eval(
            [&](const std::string& n, u64* x) {
                const Input& in = named.at(n);
                if (!in.prev) return read(*in.lane, t, x);
                return last_sample != ~0ull && read(*in.lane, last_sample, x);
            },
            &r);
        last_sample = t;
        if (known && r > 1) all_bits = false;
        values.push_back({t, {r, known}});
    }
    const u32 out_width = all_bits ? 1 : width;
    out->name = v.name;
    out->lane = Lane(LaneKind::kBits, out_width);
    out->count = 0;
    const u64 mask = out_width >= 64 ? ~0ull : (1ull << out_width) - 1;
    for (const auto& [t, vk] : values) {
        const u64 val = vk.second ? vk.first & mask : 0, xz = vk.second ? 0 : mask;
        const u64 before = out->lane.size();
        out->lane.add_bits(t, &val, &xz);
        out->count += out->lane.size() != before;
    }
    out->lane.shrink();
    return true;
}

}  // namespace blit
