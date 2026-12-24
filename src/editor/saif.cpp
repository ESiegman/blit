#include "saif.hpp"

#include <algorithm>
#include <array>
#include <cctype>
#include <memory>
#include <optional>

#include "wave.hpp"

namespace blit {

namespace {

constexpr int kDeepest = 256;  // instances inside instances

// How long a net was in each state, and how often it went between 0 and 1.
struct Activity {
    std::array<u64, 4> in{};  // (by Bit)
    u64 changes = 0;
};

// A lane's bits' activity over [from, to).
std::vector<Activity> activity_of(const Lane& l, u64 from, u64 to) {
    const u32 width = l.width();
    std::vector<Activity> out(width);
    std::vector<Bit> now(width, Bit::kX);
    std::vector<u8> known(width, 2);  // (the last 0 or 1 it had; 2: none yet)
    std::vector<u64> since(width, from);
    auto take = [&](u64 change, u64 t) {
        for (u32 at = 0; at < width; at += 64) {
            const u32 n = std::min(64u, width - at);
            const u64 v = l.bits(change, at, n), x = l.xz(change, at, n);
            for (u32 b = 0; b < n; ++b) {
                const Bit to_bit = static_cast<Bit>((v >> b & 1) | (x >> b & 1) << 1);
                const u32 k = at + b;
                if (to_bit == now[k]) continue;
                out[k].in[static_cast<size_t>(now[k])] += t - since[k];
                since[k] = t;
                now[k] = to_bit;
                if (to_bit != Bit::k0 && to_bit != Bit::k1) continue;
                const u8 is = to_bit == Bit::k1;
                out[k].changes += known[k] != 2 && known[k] != is;
                known[k] = is;
            }
        }
    };
    const u64 first = l.count_through(from), last = l.count_before(to);
    if (first > 0) take(first - 1, from);
    std::array<u64, 1024> times;
    for (u64 i = first; i < last;) {
        const u64 got = l.times(i, std::span(times).first(std::min<u64>(times.size(), last - i)));
        if (got == 0) break;
        for (u64 k = 0; k < got; ++k) take(i + k, times[k]);
        i += got;
    }
    for (u32 k = 0; k < width; ++k) out[k].in[static_cast<size_t>(now[k])] += to - since[k];
    return out;
}

bool letter(char c) { return std::isalpha(static_cast<unsigned char>(c)) || c == '_'; }
bool plain(char c) { return letter(c) || std::isdigit(static_cast<unsigned char>(c)); }

// A name as SAIF writes it, what is neither a letter, a digit nor a _
// escaped with a backslash; "" if it cannot be written.
std::string saif_name(std::string_view name, bool plain_names) {
    if (name.starts_with('\\')) name.remove_prefix(1);  // (Verilog's escaped identifier)
    while (name.ends_with(' ')) name.remove_suffix(1);
    if (name.empty() || (plain_names && !letter(name.front()))) return {};
    std::string out;
    for (const char c : name) {
        if (static_cast<unsigned char>(c) <= ' ' || c == 0x7f || c == '\\') return {};
        if (!plain(c)) {
            if (plain_names && std::string_view("$[].").find(c) == std::string_view::npos) return {};
            out += '\\';
        }
        out += c;
    }
    // (SAIF's own words, which a reader would take for themselves.)
    for (const std::string_view w : {"T0", "T1", "TX", "TZ", "TB", "TC", "IG", "NET", "PORT", "INSTANCE", "DATE", "DESIGN", "VENDOR", "VERSION", "DIVIDER", "DURATION", "TIMESCALE", "DIRECTION", "SAIFILE", "SAIFVERSION", "PROGRAM_NAME"})
        if (out == w) return out.insert(out.size() - 1, 1, '\\');
    return out;
}

// "count\[3\]", "count[3]": count.
std::string_view without_bit(std::string_view name) {
    if (!name.ends_with(']')) return name;
    const size_t b = name.rfind('[');
    return b == std::string_view::npos || b == 0 ? name : name.substr(0, b - (name[b - 1] == '\\'));
}

bool net_kind(const WaveVar& v) {
    switch (v.kind) {
        case VarKind::kParameter:
        case VarKind::kReal:
        case VarKind::kRealTime:
        case VarKind::kShortReal:
        case VarKind::kString:
        case VarKind::kEvent: return false;
        default: return true;
    }
}

struct Writer {
    const Wave& w;
    const SaifAsk& ask;
    SaifText& out;
    u64 scale;              // (a unit of the dump's time in the file's)
    std::vector<u32> uses;  // (each lane's variables still to write: its activity let go of after the last)
    std::vector<std::unique_ptr<std::vector<Activity>>> of;

    void net(const std::string& name, const Activity& a, const std::string& in) {
        std::string& t = out.text;
        t += in + "  (" + name + " (T0 " + std::to_string(a.in[0] * scale) + ") (T1 " + std::to_string(a.in[1] * scale) + ") (TX " + std::to_string(a.in[3] * scale) + ")";
        if (a.in[2]) t += " (TZ " + std::to_string(a.in[2] * scale) + ")";
        t += " (TC " + std::to_string(a.changes) + ") (IG 0))\n";
        ++out.nets;
    }

    void scope(u32 s, const std::string& path, int depth) {
        const WaveScope& sc = w.scopes[s];
        const std::string in(static_cast<size_t>(depth) * 2, ' ');
        SaifScope is{path, {}};
        std::string& t = out.text;
        const size_t start = t.size();
        t += in + "(NET\n";
        const u64 before = out.nets;
        for (const u32 v : sc.vars) {
            const WaveVar& var = w.vars[v];
            const Lane& l = w.lanes[var.lane];
            if (!net_kind(var) || l.kind() != LaneKind::kBits) continue;
            std::unique_ptr<std::vector<Activity>>& a = of[var.lane];
            const std::string name = saif_name(var.name, ask.plain_names);
            if (name.empty()) {
                out.left_out += l.width();
            } else {
                if (!a) a = std::make_unique<std::vector<Activity>>(activity_of(l, ask.from, ask.to));
                if (const std::string_view bus = without_bit(name); is.nets.empty() || is.nets.back() != bus) is.nets.emplace_back(bus);
                if (l.width() == 1 && !var.ranged) {
                    net(name, a->front(), in);
                } else {
                    const i32 lsb = var.ranged ? var.lsb : 0, step = var.ranged && var.msb < var.lsb ? -1 : 1;
                    for (u32 b = 0; b < l.width(); ++b) net(name + "\\[" + std::to_string(lsb + static_cast<i32>(b) * step) + "\\]", (*a)[b], in);
                }
            }
            if (--uses[var.lane] == 0) a.reset();
        }
        if (out.nets == before) t.resize(start);  // (an empty list is no SAIF)
        else t += in + ")\n";
        if (!path.empty()) out.scopes.push_back(std::move(is));
        for (const u32 c : sc.scopes) instance(c, path, depth);
    }

    void instance(u32 s, const std::string& path, int depth) {
        const WaveScope& sc = w.scopes[s];
        if (sc.kind == ScopeKind::kTask || sc.kind == ScopeKind::kFunction || sc.kind == ScopeKind::kClass || sc.kind == ScopeKind::kPackage || depth > kDeepest) return;
        const std::string name = saif_name(sc.name, ask.plain_names);
        if (name.empty()) return;
        const std::string in(static_cast<size_t>(depth) * 2, ' ');
        out.text += in + "(INSTANCE " + name + "\n";
        scope(s, path.empty() ? name : path + "/" + name, depth + 1);
        out.text += in + ")\n";
    }
};

}  // namespace

bool saif_write(const Wave& w, const SaifAsk& ask, SaifText* out, std::string* why) {
    *out = {};
    if (w.samples) return *why = "a logic analyser's capture says how samples follow each other, not how long they took", false;
    if (ask.to <= ask.from) return *why = "no time passes in it", false;
    // (The unit as 1, 10 or 100 of one SAIF has a name for.)
    int exp = w.unit_exp, mult = static_cast<int>(w.unit_mult);
    while (mult >= 10) mult /= 10, ++exp;
    static constexpr const char* kUnits[] = {"fs", "ps", "ns", "us"};
    u64 scale = 1;  // (a unit larger than SAIF has a name for, in us)
    while (exp > -4) scale *= 10, --exp;
    if (exp < -15 || ask.to - ask.from > ~u64{0} / scale) return *why = "its unit of time is one SAIF cannot say", false;
    const int unit = (exp + 15) / 3, tens = (exp + 15) % 3;
    const std::string head = "(SAIFILE\n(SAIFVERSION \"2.0\")\n(DIRECTION \"backward\")\n(DESIGN )\n(VENDOR \"blit\")\n(PROGRAM_NAME \"blit\")\n(VERSION \"1\")\n(DIVIDER / )\n(TIMESCALE " +
                std::string(tens == 0 ? "1" : tens == 1 ? "10" : "100") + " " + kUnits[unit] + ")\n(DURATION " + std::to_string((ask.to - ask.from) * scale) + ")\n";
    std::vector<u32> uses(w.lanes.size(), 0);
    for (const WaveVar& v : w.vars) ++uses[v.lane];
    // (One top is all a SAIF file has: a dump with several, a package
    // beside the testbench, has the one with the most in it.)
    std::optional<SaifText> best;
    for (const u32 top : w.scopes[0].scopes) {
        SaifText one;
        one.text = head;
        Writer wr{w, ask, one, scale, uses, {}};
        wr.of.resize(w.lanes.size());
        wr.instance(top, {}, 0);
        if (!best || one.nets > best->nets) best = std::move(one);
    }
    if (!best || best->nets == 0) return *why = "no signals in it", false;
    *out = std::move(*best);
    out->text += ")\n";
    return true;
}

std::vector<SaifScope> saif_scopes(std::string_view s) {
    std::vector<SaifScope> out;
    std::vector<std::pair<size_t, int>> open;  // (the instances the text is in: which, and the brackets around it)
    int depth = 0, nets = -1;                  // (nets: the brackets around the list of nets being read)
    std::string_view word;                     // the last bracket's first word
    size_t at = 0;
    auto skip = [&] {
        while (at < s.size() && std::isspace(static_cast<unsigned char>(s[at]))) ++at;
    };
    auto next = [&]() -> std::string_view {
        skip();
        const size_t from = at;
        while (at < s.size() && !std::isspace(static_cast<unsigned char>(s[at])) && s[at] != '(' && s[at] != ')' && s[at] != '"') at += s[at] == '\\' && at + 1 < s.size() ? 2 : 1;
        at = std::min(at, s.size());
        return s.substr(from, at - from);
    };
    auto text = [&] {
        for (++at; at < s.size() && s[at] != '"'; ++at)
            if (s[at] == '\\') ++at;
        at = std::min(at + 1, s.size());
    };
    while (at < s.size()) {
        const char c = s[at];
        if (c == '(') {
            ++at, ++depth;
            word = next();
            if (word == "INSTANCE") {
                skip();
                if (at < s.size() && s[at] == '"') text();  // (the module's name first, in quotes)
                const std::string_view name = next();
                out.push_back({(open.empty() ? std::string() : out[open.back().first].path + "/") + std::string(name), {}});
                open.emplace_back(out.size() - 1, depth);
            } else if ((word == "NET" || word == "PORT") && nets < 0) {
                nets = depth;
            } else if (nets >= 0 && depth == nets + 1 && !open.empty() && !word.empty()) {
                const std::string_view name = without_bit(word);
                std::vector<std::string>& in = out[open.back().first].nets;
                if (!name.empty() && (in.empty() || in.back() != name)) in.emplace_back(name);
            }
        } else if (c == ')') {
            ++at;
            if (nets == depth) nets = -1;
            if (!open.empty() && open.back().second == depth) open.pop_back();
            --depth;
        } else if (c == '"') {
            text();
        } else {
            ++at;
        }
    }
    return out;
}

}  // namespace blit
