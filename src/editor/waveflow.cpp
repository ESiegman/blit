#include "waveflow.hpp"

#include <algorithm>
#include <cctype>
#include <functional>
#include <map>
#include <set>

#include "strutil.hpp"
#include "hdlexpr.hpp"
#include "wavevirtual.hpp"

namespace blit {

namespace {

std::string trim(std::string_view s) { return std::string(str_trim(s, kIsSpace)); }

bool word_char(char c) { return std::isalnum(static_cast<unsigned char>(c)) || c == '_'; }

const Lane& lane_of(const Wave& w, u32 var) { return w.lanes[w.vars[var].lane]; }

// A variable's value just before t (as a register reads it at an edge at t): false if x, z or none.
bool before(const Lane& l, u64 t, u64* v) {
    if (!t || !l.size()) return false;
    const u64 i = l.at(t - 1);
    if (i >= l.size()) return false;
    const u32 n = std::min<u32>(64, l.width());
    if (!n || l.xz(i, 0, n)) return false;
    *v = l.bits(i, 0, n);
    return true;
}

std::string scope_of(const std::string& path) {
    const size_t d = path.rfind('.');
    return d == std::string::npos ? std::string() : path.substr(0, d);
}

}  // namespace

std::vector<u64> wave_edges(const Wave& w, u32 var, int edge) {
    std::vector<u64> out;
    if (var >= w.vars.size()) return out;
    const Lane& c = lane_of(w, var);
    if (c.kind() != LaneKind::kBits) return out;
    u64 was = 2;  // (not 0 or 1: the first value is no edge)
    for (u64 i = 0; i < c.size(); ++i) {
        const u64 b = c.xz(i, 0, 1) ? 2 : c.bits(i, 0, 1);
        if ((edge >= 0 && was == 0 && b == 1) || (edge <= 0 && was == 1 && b == 0)) out.push_back(c.time(i));
        was = b;
    }
    return out;
}

i64 wave_clock_near(const Wave& w, const std::string& scope) {
    auto is_clock = [&](u32 v) {
        const std::string n = str_lower(w.vars[v].name);
        return w.vars[v].width == 1 && (n == "clk" || n == "clock" || n == "aclk" || n == "clk_i" || n == "i_clk" || n.ends_with("_clk") || n.ends_with("aclk"));
    };
    // (from the scope up; then any)
    for (std::string at = scope;;) {
        for (u32 v = 0; v < w.vars.size(); ++v)
            if (is_clock(v) && scope_of(w.path(v)) == at) return v;
        if (at.empty()) break;
        const size_t d = at.rfind('.');
        at.resize(d == std::string::npos ? 0 : d);
    }
    for (u32 v = 0; v < w.vars.size(); ++v)
        if (is_clock(v)) return v;
    return -1;
}

// ---------------------------------------------------------------- valid/ready

std::vector<WaveHandshake> wave_handshakes(const Wave& w) {
    std::vector<WaveHandshake> out;
    std::set<u32> lanes;  // (one a channel: the same signal seen in every scope it passes through, once)
    for (u32 v = 0; v < w.vars.size(); ++v) {
        const std::string n = str_lower(w.vars[v].name);
        if (!n.ends_with("valid") || w.vars[v].width != 1) continue;
        const std::string start = w.vars[v].name.substr(0, n.size() - 5);
        for (const u32 r : w.scopes[w.vars[v].scope].vars) {
            const std::string rn = w.vars[r].name;
            if (rn.size() != start.size() + 5 || rn.compare(0, start.size(), start) != 0 || str_lower(rn.substr(start.size())) != "ready" || w.vars[r].width != 1) continue;
            if (!lanes.insert(w.vars[v].lane).second) break;
            WaveHandshake h;
            const std::string p = w.path(v);
            h.name = p.substr(0, p.size() - 5);
            while (!h.name.empty() && (h.name.back() == '_' || h.name.back() == '.')) h.name.pop_back();
            if (h.name.empty() || h.name.ends_with('.')) h.name = p;
            h.valid = v, h.ready = r;
            out.push_back(std::move(h));
            break;
        }
    }
    return out;
}

WaveFlow wave_flow(const Wave& w, const WaveHandshake& h, const std::vector<u64>& edges, u64 t0, u64 t1, std::vector<u64>* moved) {
    WaveFlow f;
    const Lane& vl = lane_of(w, h.valid);
    const Lane& rl = lane_of(w, h.ready);
    u64 run = 0, run_at = 0;
    for (const u64 e : edges) {
        if (e < t0 || e > t1) continue;
        ++f.cycles;
        u64 v = 0, r = 0;
        if (!before(vl, e, &v) || !before(rl, e, &r)) {
            ++f.unknown;
            run = 0;
            continue;
        }
        if (v && r) {
            ++f.transfers;
            if (moved) moved->push_back(e);
        } else if (v) ++f.stalls;
        else if (r) ++f.starves;
        else ++f.idles;
        if (v && !r) {
            if (!run) run_at = e;
            if (++run > f.longest) f.longest = run, f.longest_at = run_at;
        } else {
            run = 0;
        }
    }
    return f;
}

// ---------------------------------------------------------------- pipeline

bool wave_pipe_spec(const Wave& w, std::string_view text, WavePipeSpec* out, std::string* why) {
    *out = {};
    bool clock = false;
    u32 n = 0;
    for (size_t at = 0; at <= text.size();) {
        size_t e = text.find('\n', at);
        if (e == std::string_view::npos) e = text.size();
        std::string line = trim(text.substr(at, e - at));
        at = e + 1;
        ++n;
        if (const size_t h = line.find('#'); h != std::string::npos) line = trim(line.substr(0, h));
        if (line.empty()) continue;
        std::vector<std::string> f;
        for (size_t i = 0; i < line.size();) {
            while (i < line.size() && std::isspace(static_cast<unsigned char>(line[i]))) ++i;
            size_t j = i;
            while (j < line.size() && !std::isspace(static_cast<unsigned char>(line[j]))) ++j;
            if (j > i) f.push_back(line.substr(i, j - i));
            i = j;
        }
        auto find = [&](const std::string& name, u32* v) {
            const i64 x = wave_resolve(w, name, {});
            if (x < 0) return *why = "line " + std::to_string(n) + ": no " + name + " in the dump", false;
            *v = static_cast<u32>(x);
            return true;
        };
        if (f[0] == "clock" && (f.size() == 2 || f.size() == 3)) {
            if (!find(f[1], &out->clock)) return false;
            out->edge = f.size() == 3 && f[2] == "negedge" ? -1 : 1;
            clock = true;
        } else if (f[0] == "stage" && f.size() == 4) {
            WavePipeStage s;
            s.name = f[1];
            if (!find(f[2], &s.valid) || !find(f[3], &s.id)) return false;
            out->stages.push_back(std::move(s));
        } else {
            return *why = "line " + std::to_string(n) + ": \"clock PATH\" or \"stage NAME VALID ID\"", false;
        }
    }
    if (out->stages.empty()) return *why = "No stages: a line \"stage NAME VALID ID\" for each", false;
    if (!clock) {
        const i64 c = wave_clock_near(w, scope_of(w.path(out->stages[0].valid)));
        if (c < 0) return *why = "No clock: a line \"clock PATH\"", false;
        out->clock = static_cast<u32>(c);
    }
    return true;
}

WavePipe wave_pipe(const Wave& w, const WavePipeSpec& s, u64 t0, u64 t1) {
    WavePipe p;
    for (const u64 e : wave_edges(w, s.clock, s.edge))
        if (e >= t0 && e <= t1) p.times.push_back(e);
    const size_t ns = s.stages.size();
    std::vector<size_t> live;  // (the instructions in flight, by index)
    for (u64 c = 0; c < p.times.size(); ++c) {
        // Each stage's ID this cycle (or none).
        std::vector<std::pair<bool, u64>> held(ns);
        for (size_t k = 0; k < ns; ++k) {
            u64 v = 0, id = 0;
            held[k].first = before(lane_of(w, s.stages[k].valid), p.times[c], &v) && v && before(lane_of(w, s.stages[k].id), p.times[c], &id);
            held[k].second = id;
        }
        std::vector<size_t> next;
        std::set<size_t> taken;
        // (from the last stage back: an instruction is where it was or one stage on, its ID the same)
        for (size_t k = ns; k-- > 0;) {
            if (!held[k].first) continue;
            size_t found = SIZE_MAX;
            for (const size_t i : live) {
                const WavePipeInsn& in = p.insns[i];
                const i32 was = in.stage.back();
                if (in.id == held[k].second && !taken.contains(i) && was >= 0 && static_cast<size_t>(was) <= k && (found == SIZE_MAX || was > p.insns[found].stage.back())) found = i;
            }
            if (found == SIZE_MAX) {
                WavePipeInsn in;
                in.id = held[k].second, in.first = c;
                p.insns.push_back(std::move(in));
                found = p.insns.size() - 1;
            }
            taken.insert(found);
            WavePipeInsn& in = p.insns[found];
            in.stage.resize(c - in.first, -1);
            in.stage.push_back(static_cast<i32>(k));
            next.push_back(found);
        }
        for (const size_t i : live)
            if (!taken.contains(i)) p.insns[i].retired = p.insns[i].stage.back() == static_cast<i32>(ns - 1);
        std::ranges::sort(next);
        live = std::move(next);
    }
    std::ranges::sort(p.insns, [](const WavePipeInsn& a, const WavePipeInsn& b) { return a.first < b.first; });
    return p;
}

std::string wave_pipe_kanata(const WavePipe& p, const WavePipeSpec& s) {
    // Kanata 0004: I (an instruction: its id, its id in the file, its thread), L (its label),
    // S and E (a stage started and ended), R (retired: 0, or flushed: 1), C (cycles go by).
    struct Ev {
        u64 cycle;
        std::string line;
    };
    std::vector<Ev> evs;
    char buf[160];
    u64 retired = 0;
    for (size_t n = 0; n < p.insns.size(); ++n) {
        const WavePipeInsn& in = p.insns[n];
        std::snprintf(buf, sizeof buf, "I\t%zu\t%zu\t0", n, n);
        evs.push_back({in.first, buf});
        std::snprintf(buf, sizeof buf, "L\t%zu\t0\t%llx", n, static_cast<unsigned long long>(in.id));
        evs.push_back({in.first, buf});
        i32 cur = -1;
        for (size_t k = 0; k < in.stage.size(); ++k) {
            const u64 c = in.first + k;
            if (in.stage[k] == cur) continue;
            if (cur >= 0) evs.push_back({c, "E\t" + std::to_string(n) + "\t0\t" + s.stages[static_cast<size_t>(cur)].name});
            cur = in.stage[k];
            if (cur >= 0) evs.push_back({c, "S\t" + std::to_string(n) + "\t0\t" + s.stages[static_cast<size_t>(cur)].name});
        }
        const u64 end = in.first + in.stage.size();
        if (cur >= 0) evs.push_back({end, "E\t" + std::to_string(n) + "\t0\t" + s.stages[static_cast<size_t>(cur)].name});
        std::snprintf(buf, sizeof buf, "R\t%zu\t%llu\t%d", n, static_cast<unsigned long long>(in.retired ? retired++ : 0), in.retired ? 0 : 1);
        evs.push_back({end, buf});
    }
    std::ranges::stable_sort(evs, [](const Ev& a, const Ev& b) { return a.cycle < b.cycle; });
    std::string out = "Kanata\t0004\nC=\t0\n";
    u64 now = 0;
    for (const Ev& e : evs) {
        if (e.cycle > now) out += "C\t" + std::to_string(e.cycle - now) + "\n", now = e.cycle;
        out += e.line + "\n";
    }
    return out;
}

// ---------------------------------------------------------------- a counterexample explained

namespace {

// The text inside the ( at `open` (its index), and where its ) is.
std::string inside(std::string_view s, size_t open, size_t* close) {
    int depth = 0;
    for (size_t i = open; i < s.size(); ++i) {
        if (s[i] == '(') ++depth;
        else if (s[i] == ')' && --depth == 0) {
            if (close) *close = i;
            return std::string(s.substr(open + 1, i - open - 1));
        }
    }
    if (close) *close = s.size();
    return std::string(s.substr(open + 1));
}

// "@(posedge clk)" at the start of s: the clock, its edge, and s after it.
bool clocking(std::string& s, std::string* clock, int* edge) {
    s = trim(s);
    if (!s.starts_with("@")) return false;
    size_t i = 1;
    while (i < s.size() && s[i] == ' ') ++i;
    if (i >= s.size() || s[i] != '(') return false;
    size_t close = 0;
    std::string c = trim(inside(s, i, &close));
    s = trim(std::string_view(s).substr(std::min(close + 1, s.size())));
    *edge = 0;
    if (c.starts_with("posedge")) *edge = 1, c = trim(c.substr(7));
    else if (c.starts_with("negedge")) *edge = -1, c = trim(c.substr(7));
    *clock = c;
    return true;
}

// Whether an expression has an operator: one that is a word, whole (a
// signal may be named ack_within_window).
bool has_operator(std::string_view s, std::string_view op) {
    const bool word = word_char(op[0]);
    for (size_t at = s.find(op); at != std::string_view::npos; at = s.find(op, at + 1))
        if (!word || ((at == 0 || !word_char(s[at - 1])) && (at + op.size() >= s.size() || !word_char(s[at + op.size()])))) return true;
    return false;
}

}  // namespace

bool wave_property(std::string_view text_in, WaveProperty* out, std::string* why) {
    *out = {};
    std::string s = trim(text_in);
    out->text = s;
    while (!s.empty() && s.back() == ';') s = trim(std::string_view(s).substr(0, s.size() - 1));
    // (if (c) assert (x): c the antecedent)
    std::string guard;
    if (s.starts_with("if") && s.size() > 2 && !word_char(s[2])) {
        size_t o = 2;
        while (o < s.size() && s[o] == ' ') ++o;
        if (o < s.size() && s[o] == '(') {
            size_t close = 0;
            guard = trim(inside(s, o, &close));
            s = trim(std::string_view(s).substr(std::min(close + 1, s.size())));
        }
    }
    // (a label: name: assert ...)
    if (const size_t c = s.find(':'); c != std::string::npos && c + 1 < s.size() && s[c + 1] != ':') {
        const std::string head = trim(std::string_view(s).substr(0, c));
        if (!head.empty() && std::ranges::all_of(head, word_char)) s = trim(std::string_view(s).substr(c + 1));
    }
    for (const std::string_view kw : {"assert", "assume", "cover"})
        if (s.starts_with(kw) && (s.size() == kw.size() || !word_char(s[kw.size()]))) {
            s = trim(std::string_view(s).substr(kw.size()));
            if (s.starts_with("property") && (s.size() == 8 || !word_char(s[8]))) s = trim(std::string_view(s).substr(8));
            if (s.starts_with("(")) {
                size_t close = 0;
                std::string body = inside(s, 0, &close);
                s = trim(body);
            }
            break;
        }
    clocking(s, &out->clock, &out->edge);
    if (s.starts_with("disable")) {
        s = trim(std::string_view(s).substr(7));
        if (s.starts_with("iff")) s = trim(std::string_view(s).substr(3));
        if (!s.starts_with("(")) return *why = "disable iff with no (", false;
        size_t close = 0;
        out->disable = trim(inside(s, 0, &close));
        if (close >= s.size()) return *why = "disable iff ( with no ) to close it", false;
        s = trim(std::string_view(s).substr(close + 1));
    }
    if (s.empty()) return *why = "No property in: " + out->text, false;
    // (the implication: outside any parentheses)
    int depth = 0;
    size_t imp = std::string::npos;
    bool next = false;
    for (size_t i = 0; i + 2 < s.size() + 1; ++i) {
        if (s[i] == '(') ++depth;
        else if (s[i] == ')') --depth;
        else if (!depth && (s.compare(i, 3, "|->") == 0 || s.compare(i, 3, "|=>") == 0)) {
            imp = i, next = s[i + 1] == '=';
            break;
        }
    }
    std::string cons = s;
    if (imp != std::string::npos) {
        out->ante = trim(std::string_view(s).substr(0, imp));
        cons = trim(std::string_view(s).substr(imp + 3));
        out->delay = next ? 1 : 0;
    }
    if (cons.starts_with("##")) {
        size_t i = 2;
        if (i < cons.size() && cons[i] == '[') return *why = "A range of delays (##[m:n]) is not explained yet: one delay, ##N", false;
        u32 d = 0;
        while (i < cons.size() && std::isdigit(static_cast<unsigned char>(cons[i]))) d = d * 10 + static_cast<u32>(cons[i++] - '0');
        out->delay += d;
        cons = trim(std::string_view(cons).substr(i));
    }
    for (const std::string_view op : {"##", "throughout", "within", "intersect", "s_eventually", "until", "until_with", "s_until", "s_until_with", "[*", "[->", "[="})
        if (has_operator(cons, op) || has_operator(out->ante, op))
            return *why = "Only a ## delay before the consequent is explained yet, not " + std::string(op), false;
    out->cons = cons;
    if (!guard.empty()) out->ante = out->ante.empty() ? guard : "(" + guard + ") && (" + out->ante + ")";
    return true;
}

std::string wave_property_at(std::string_view src, u32 line, std::string* block_clock, bool* comb) {
    size_t at = 0;
    for (u32 l = 1; l < line && at != std::string_view::npos; ++l) {
        at = src.find('\n', at);
        if (at != std::string_view::npos) ++at;
    }
    if (at == std::string_view::npos) return {};
    // (from the line's assert, or its start, to the ; outside parentheses)
    size_t from = at;
    const size_t eol = src.find('\n', at);
    for (const std::string_view kw : {"assert", "assume", "cover"})
        if (const size_t k = src.substr(at, eol == std::string_view::npos ? std::string_view::npos : eol - at).find(kw); k != std::string_view::npos) {
            from = at + k;
            break;
        }
    int depth = 0;
    size_t e = from;
    for (; e < src.size(); ++e) {
        if (src[e] == '(') ++depth;
        else if (src[e] == ')') --depth;
        else if (src[e] == ';' && depth <= 0) break;
    }
    std::string stmt(src.substr(from, e - from));
    // (an if just before it, in its block: if (c) assert (x); its condition kept with it)
    {
        size_t b = from;
        while (b > 0 && std::isspace(static_cast<unsigned char>(src[b - 1]))) --b;
        if (b > 0 && src[b - 1] == ')') {
            int dd = 0;
            size_t o = b - 1;
            for (;; --o) {
                if (src[o] == ')') ++dd;
                else if (src[o] == '(' && --dd == 0) break;
                if (o == 0) break;
            }
            size_t k = o;
            while (k > 0 && std::isspace(static_cast<unsigned char>(src[k - 1]))) --k;
            if (k >= 2 && src.substr(k - 2, 2) == "if" && (k == 2 || !word_char(src[k - 3]))) stmt = "if " + std::string(src.substr(o, b - o)) + " " + stmt;
        }
    }
    for (char& c : stmt)
        if (c == '\n' || c == '\t') c = ' ';
    // The always block before it, its clock.
    block_clock->clear();
    *comb = false;
    constexpr std::string_view kAlways = "always";
    const size_t a = from >= kAlways.size() ? src.rfind(kAlways, from - kAlways.size()) : std::string_view::npos;  // (whole before it: not the line's own)
    if (a != std::string_view::npos) {
        std::string head(src.substr(a, std::min<size_t>(200, from - a)));
        size_t k = kAlways.size();
        while (k < head.size() && word_char(head[k])) ++k;
        std::string rest = trim(std::string_view(head).substr(k));
        std::string clk;
        int edge = 0;
        if (head.compare(0, 11, "always_comb") == 0 || rest.starts_with("@*") || rest.starts_with("@ *") || rest.starts_with("@(*)")) *comb = true;
        else if (clocking(rest, &clk, &edge) && edge) *block_clock = (edge < 0 ? "negedge " : "posedge ") + clk;
    }
    return stmt;
}

WaveExplained wave_explain(const Wave& w, const WaveProperty& p, const std::string& scope, u64 at) {
    WaveExplained out;
    // The clock, and its edges: a cycle each.
    i64 clk = p.clock.empty() ? wave_clock_near(w, scope) : wave_resolve(w, p.clock, scope);
    if (clk < 0) return out.why = p.clock.empty() ? "No clock in the dump (a signal named clk)" : "No clock " + p.clock + " in the dump", out;
    const std::vector<u64> edges = wave_edges(w, static_cast<u32>(clk), p.edge ? p.edge : 1);
    if (edges.empty()) return out.why = "The clock " + w.path(static_cast<u32>(clk)) + " never ticks", out;
    // $past(x) and $past(x, n) as names of their own: x as it was n cycles before.
    struct Ref {
        u32 var = 0;
        u32 back = 0;
    };
    std::map<std::string, Ref> refs;
    auto rewrite = [&](const std::string& src, std::string* dst, std::string* why) {
        dst->clear();
        for (size_t i = 0; i < src.size();) {
            if (src[i] == '\'' || std::isdigit(static_cast<unsigned char>(src[i]))) {  // (a literal, whole: 8'hA5, 'b1x, 0x1f)
                do *dst += src[i++];
                while (i < src.size() && (word_char(src[i]) || src[i] == '\'' || src[i] == '?'));
                continue;
            }
            const bool fn = src[i] == '$';
            if (fn || std::isalpha(static_cast<unsigned char>(src[i])) || src[i] == '_') {
                size_t j = i + 1;
                while (j < src.size() && (word_char(src[j]) || src[j] == '.' || src[j] == '$')) ++j;
                const std::string name = src.substr(i, j - i);
                u32 back = 0;
                std::string sig = name;
                if (fn) {
                    if (name != "$past" && name != "$stable" && name != "$rose" && name != "$fell" && name != "$changed") return *why = "Not explained yet: " + name, false;
                    size_t o = j;
                    while (o < src.size() && src[o] == ' ') ++o;
                    if (o >= src.size() || src[o] != '(') return *why = name + " with no (", false;
                    size_t close = 0;
                    std::string args = inside(src, o, &close);
                    std::string n = trim(args);
                    back = 1;
                    if (const size_t comma = n.find(','); comma != std::string::npos) {
                        back = static_cast<u32>(std::atoi(n.c_str() + comma + 1));
                        n = trim(std::string_view(n).substr(0, comma));
                    }
                    const i64 v = wave_resolve(w, n, scope);
                    if (v < 0) return *why = "No " + n + " in the dump", false;
                    const std::string now = "__b0__" + std::to_string(v), was = "__b" + std::to_string(back) + "__" + std::to_string(v);
                    refs[now] = {static_cast<u32>(v), 0};
                    refs[was] = {static_cast<u32>(v), back};
                    if (name == "$past") *dst += was;
                    else if (name == "$stable") *dst += "(" + now + " == " + was + ")";
                    else if (name == "$changed") *dst += "(" + now + " != " + was + ")";
                    else if (name == "$rose") *dst += "(" + now + " && !" + was + ")";
                    else *dst += "(!" + now + " && " + was + ")";
                    i = close + 1;
                    continue;
                }
                const i64 v = wave_resolve(w, sig, scope);
                if (v < 0) return *why = "No " + sig + " in the dump", false;
                const std::string key = "__b0__" + std::to_string(v);
                refs[key] = {static_cast<u32>(v), back};
                *dst += key;
                i = j;
                continue;
            }
            *dst += src[i++];
        }
        return true;
    };
    std::string ante, cons, dis;
    HdlExpr ea, ec, ed;
    if (!rewrite(p.cons, &cons, &out.why) || (!p.ante.empty() && !rewrite(p.ante, &ante, &out.why)) || (!p.disable.empty() && !rewrite(p.disable, &dis, &out.why))) return out;
    std::string err;
    if (!ec.parse(cons, &err) || (!ante.empty() && !ea.parse(ante, &err)) || (!dis.empty() && !ed.parse(dis, &err))) return out.why = "Not an expression (" + err + ")", out;
    // A signal at a cycle: before its edge (a concurrent assertion's sampled value), or in it (an always @* block's).
    using Key = std::pair<u32, i64>;  // (var, cycle)
    std::map<Key, HdlBits> flipped;  // (a flip under test: the value given instead)
    auto value = [&](u32 var, i64 c, HdlBits* v) {
        if (c < 0 || static_cast<size_t>(c) >= edges.size()) return wave_bits(w, var, ~0ull, v);
        if (const auto f = flipped.find({var, c}); f != flipped.end()) return *v = f->second, true;
        const Lane& l = lane_of(w, var);
        const u64 at_edge = edges[static_cast<size_t>(c)];
        return wave_bits(w, var, !l.size() ? ~0ull : p.comb ? l.at(at_edge) : at_edge ? l.at(at_edge - 1) : ~0ull, v);
    };
    std::set<Key> used;
    auto eval = [&](const HdlExpr& e, i64 c, HdlBits* r) {
        return e.eval_bits(
            [&](const std::string& n, HdlBits* v) {
                const auto it = refs.find(n);
                if (it == refs.end()) return false;
                used.insert({it->second.var, c - it->second.back});
                return value(it->second.var, c - it->second.back, v);
            },
            r);
    };
    // An attempt from cycle s: false if it fails (unknown values: it holds).
    auto holds = [&](i64 s) {
        HdlBits r;
        if (!dis.empty() && eval(ed, s, &r) && r.any()) return true;
        if (!ante.empty() && (!eval(ea, s, &r) || !r.any())) return true;
        const i64 e = s + p.delay;
        if (static_cast<size_t>(e) >= edges.size()) return true;
        if (!dis.empty() && eval(ed, e, &r) && r.any()) return true;
        if (!eval(ec, e, &r) || r.any()) return true;
        // (Cancelled part way: seen last, as only an attempt that would fail needs it, and not one of the values it failed for.)
        if (!dis.empty() && p.delay > 1) {
            const std::set<Key> read = used;
            bool off = false;
            for (i64 c = s + 1; c < e && !off; ++c) off = eval(ed, c, &r) && r.any();
            used = read;
            return off;
        }
        return false;
    };
    // The last attempt to fail that ends at or before `at`.
    i64 last = -1;
    for (size_t c = 0; c < edges.size() && edges[c] <= at; ++c) last = static_cast<i64>(c);
    i64 failed = -1;
    for (i64 s = last - static_cast<i64>(p.delay); s >= 0; --s) {
        used.clear();
        if (!holds(s)) {
            failed = s;
            break;
        }
    }
    if (failed < 0) return out.why = "It holds at every cycle to " + std::to_string(at) + ": no attempt fails", out;
    out.failed = true;
    out.from = static_cast<u64>(failed), out.to = static_cast<u64>(failed) + p.delay;
    out.from_time = edges[out.from], out.to_time = edges[out.to];
    used.clear();
    holds(failed);
    const std::set<Key> read = used;
    // Each value read: flipped (a bit; a bus's bits each), does the attempt then hold?
    for (const Key& k : read) {
        HdlBits v;
        value(k.first, k.second, &v);  // (unknown: as 0)
        const u32 width = std::min<u32>(4096, v.width);
        bool cause = false;
        for (u32 b = 0; b < width && !cause; ++b) {
            HdlBits& f = flipped[k] = v;
            f.set_word(b / 64, f.word(b / 64) ^ (u64{1} << (b % 64)));
            cause = holds(failed);
            flipped.erase(k);
        }
        if (!cause) continue;
        WaveCause c;
        c.path = w.path(k.first), c.cycle = static_cast<u64>(k.second), c.time = edges[static_cast<size_t>(k.second)];
        const Lane& l = lane_of(w, k.first);
        const u64 i = p.comb ? l.at(c.time) : (c.time ? l.at(c.time - 1) : ~0ull);
        if (i < l.size()) l.format(i, &c.value);
        out.causes.push_back(std::move(c));
    }
    std::ranges::sort(out.causes, [](const WaveCause& a, const WaveCause& b) { return a.cycle != b.cycle ? a.cycle < b.cycle : a.path < b.path; });
    if (out.causes.empty()) out.why = "No single value's flip makes it pass: it fails for more than one reason at once";
    return out;
}

}  // namespace blit
