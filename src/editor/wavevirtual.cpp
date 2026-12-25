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

// The text with each escaped name (\ to the next space) as so many letters: what
// is looked for in an expression (=, @, a bracket, a name) is none of theirs.
std::string escaped_out(std::string_view s) {
    std::string out(s);
    for (size_t i = 0; i < out.size(); ++i)
        if (out[i] == '\\')
            while (i < out.size() && !std::isspace(static_cast<unsigned char>(out[i]))) out[i++] = '_';
    return out;
}

bool plain_name(std::string_view s) { return !s.empty() && std::ranges::all_of(s, name_char); }
bool escaped_name(std::string_view s) { return s.size() > 1 && s[0] == '\\' && std::ranges::none_of(s, [](char c) { return std::isspace(static_cast<unsigned char>(c)); }); }

// A signal's path as an expression reads it back: as it is, or escaped, its
// space after it (tb.g[0].q, in a generate block); "" if neither can say it.
std::string written_name(const std::string& path) {
    if (plain_name(path) && !std::isdigit(static_cast<unsigned char>(path[0]))) return path;
    return escaped_name("\\" + path) ? "\\" + path + " " : std::string();
}

}  // namespace

bool wave_virtual_parse(std::string_view text, WaveVirtual* out, std::string* why) {
    *out = {};
    const size_t eq = escaped_out(text).find('=');
    if (eq == std::string_view::npos || (eq + 1 < text.size() && text[eq + 1] == '=')) return *why = "name = expression (and @ posedge clk to sample at a clock)", false;
    out->name = trim(text.substr(0, eq));
    if (out->name.empty() || !std::all_of(out->name.begin(), out->name.end(), [](char c) { return std::isalnum(static_cast<unsigned char>(c)) || c == '_'; }) ||
        std::isdigit(static_cast<unsigned char>(out->name[0])))
        return *why = "Not a name for the signal: \"" + out->name + "\" (letters, digits and _)", false;
    std::string rest = trim(text.substr(eq + 1));
    if (const size_t at = escaped_out(rest).rfind('@'); at != std::string::npos) {
        std::string clk = trim(rest.substr(at + 1));
        rest = trim(rest.substr(0, at));
        if (clk.starts_with("(") && clk.ends_with(")")) clk = trim(clk.substr(1, clk.size() - 2));
        if (clk.starts_with("posedge ")) out->edge = 1, clk = trim(clk.substr(8));
        else if (clk.starts_with("negedge ")) out->edge = -1, clk = trim(clk.substr(8));
        else out->edge = 0;
        if (!plain_name(clk) && !escaped_name(clk)) return *why = "Not a clock: \"" + clk + "\" (@ posedge clk)", false;
        out->clock = clk;
    }
    out->expr = rest;
    if (out->expr.empty()) return *why = "No expression after =", false;
    if (escaped_out(out->expr).find("prev(") != std::string::npos && out->clock.empty()) return *why = "prev() is the value a sample before: give a clock to sample at (@ posedge clk)", false;
    return true;
}

std::string wave_virtual_text(const WaveVirtual& v) {
    std::string s = v.name + " = " + v.expr;
    if (!v.clock.empty()) s += std::string(" @ ") + (v.edge > 0 ? "posedge " : v.edge < 0 ? "negedge " : "") + v.clock;
    return s;
}

bool wave_bits(const Wave& w, u32 var, u64 i, HdlBits* out) {
    const WaveVar& v = w.vars[var];
    const Lane& l = w.lanes[v.lane];
    *out = {};
    out->width = l.width(), out->ranged = v.ranged, out->left = v.msb, out->right = v.lsb;
    if (!out->width || i >= l.size()) return false;
    for (u32 at = 0; at < out->width; at += 64) {
        const u32 n = std::min<u32>(64, out->width - at);
        if (l.xz(i, at, n)) return false;
        if (const u64 word = l.bits(i, at, n)) out->set_word(at / 64, word);
    }
    return true;
}

i64 wave_resolve(const Wave& w, const std::string& n, const std::string& scope) {
    if (escaped_name(n))  // (an escaped name: without its \, unless the dump has it so)
        if (const i64 var = wave_resolve(w, n.substr(1), scope); var >= 0) return var;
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
        if (c == '\\') {
            size_t j = i;
            while (j < e.size() && !std::isspace(static_cast<unsigned char>(e[j]))) ++j;
            const std::string n = e.substr(i, j - i);
            const i64 var = wave_resolve(w, n, scope);
            const std::string whole = var >= 0 ? written_name(w.path(static_cast<u32>(var))) : std::string();
            out += whole.empty() ? n : whole;
            i = whole.ends_with(' ') && j < e.size() ? j + 1 : j;  // (its space is the one there)
            continue;
        }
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
        const std::string whole = var >= 0 ? written_name(w.path(static_cast<u32>(var))) : std::string();
        out += whole.empty() ? n : whole;
        i = j;
    }
    v->expr = trim(out);
    if (!v->clock.empty())
        if (const i64 var = wave_resolve(w, v->clock, scope); var >= 0)
            if (const std::string whole = trim(written_name(w.path(static_cast<u32>(var)))); !whole.empty()) v->clock = whole;
}

bool wave_virtual_run(const Wave& w, const WaveVirtual& v, const std::string& scope, WaveDecoded* out, std::string* why, const std::stop_token& stop) {
    // prev(x) read as a name of its own, __prev__x (an escaped one's \ before it).
    std::string text;
    const std::string looked = escaped_out(v.expr);
    for (size_t i = 0; i < v.expr.size();) {
        if (looked.compare(i, 5, "prev(") == 0 && (i == 0 || !name_char(looked[i - 1]))) {
            const size_t close = looked.find(')', i);
            if (close == std::string::npos) return *why = "prev( has no )", false;
            const std::string inner = trim(std::string_view(v.expr).substr(i + 5, close - i - 5));
            const bool escaped = escaped_name(inner);
            if (!escaped && !plain_name(inner)) return *why = "prev() takes a signal's name: prev(" + inner + ")", false;
            text += escaped ? "\\" + std::string(kPrev) + inner.substr(1) + " " : std::string(kPrev) + inner;
            i = close + 1;
            continue;
        }
        text += v.expr[i++];
    }
    HdlExpr e;
    std::string err;
    if (!e.parse(text, &err)) return *why = "Not an expression (" + err + "): " + v.expr, false;
    struct Input {
        u32 var = 0;
        bool prev = false;
    };
    std::map<std::string, Input> named;
    std::vector<const Lane*> lanes;
    u32 width = 1;
    for (const std::string& n : e.names()) {
        const bool escaped = n.starts_with('\\'), prev = n.substr(escaped ? 1 : 0).starts_with(kPrev);
        const std::string sig = !prev ? n : escaped ? "\\" + n.substr(1 + kPrev.size()) : n.substr(kPrev.size());
        const i64 var = wave_resolve(w, sig, scope);
        if (var < 0) return *why = "No signal " + sig + " in the dump", false;
        const Lane& lane = w.lanes[w.vars[static_cast<size_t>(var)].lane];
        if (lane.kind() != LaneKind::kBits) return *why = sig + " is not a signal of bits (a real, a string or an event)", false;
        named[n] = {static_cast<u32>(var), prev};
        if (std::ranges::find(lanes, &lane) == lanes.end()) lanes.push_back(&lane);
        width = std::max(width, lane.width());
    }
    if (lanes.empty()) return *why = "It names no signal: " + v.expr, false;
    if (!e.selects_there([&](const std::string& n, HdlBits* x) { return wave_bits(w, named.at(n).var, ~0ull, x); }, why)) {
        if (const size_t at = why->find(kPrev); at != std::string::npos) why->erase(at, kPrev.size());
        return false;
    }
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
    auto read = [&](u32 var, u64 t, HdlBits* x) {
        const Lane& l = w.lanes[w.vars[var].lane];
        return wave_bits(w, var, !clock ? l.at(t) : t == 0 ? ~0ull : l.at(t - 1), x);
    };
    u64 last_sample = ~0ull;
    auto value = [&](u64 t, HdlBits* r) {
        return e.eval_bits(
            [&](const std::string& n, HdlBits* x) {
                const Input& in = named.at(n);
                return read(in.var, in.prev && last_sample == ~0ull ? 0 : in.prev ? last_sample : t, x) && (!in.prev || last_sample != ~0ull);
            },
            r);
    };
    if (HdlBits first; !when.empty()) {  // (how wide it is: the same at each time)
        value(when.front(), &first);
        if (first.width) width = first.width;
    }
    // Each sample's time and whether it is known, and all their words.
    const size_t each = (width + 63) / 64;
    std::vector<std::pair<u64, bool>> samples;
    std::vector<u64> words;
    samples.reserve(when.size()), words.reserve(when.size() * each);
    bool all_bits = true;
    for (const u64 t : when) {
        if (stop.stop_requested()) return *why = "stopped", false;
        HdlBits r;
        const bool known = value(t, &r);
        last_sample = t;
        if (known && (r.low > 1 || !r.more.empty())) all_bits = false;
        samples.push_back({t, known});
        for (size_t k = 0; k < each; ++k) words.push_back(known ? r.word(k) : 0);
    }
    const u32 out_width = all_bits ? 1 : width;
    out->name = v.name;
    out->lane = Lane(LaneKind::kBits, out_width);
    out->count = 0;
    const size_t used = (out_width + 63) / 64;
    const std::vector<u64> none(used, 0);
    std::vector<u64> all(used, ~0ull);
    if (out_width % 64) all.back() = (u64{1} << (out_width % 64)) - 1;
    for (size_t i = 0; i < samples.size(); ++i) {
        u64* val = words.data() + i * each;
        for (size_t k = 0; k < used; ++k) val[k] &= all[k];
        const u64 before = out->lane.size();
        out->lane.add_bits(samples[i].first, val, samples[i].second ? none.data() : all.data());
        out->count += out->lane.size() != before;
    }
    out->lane.shrink();
    return true;
}

}  // namespace blit
