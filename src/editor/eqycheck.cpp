#include "eqycheck.hpp"

#include <algorithm>
#include <cctype>
#include <charconv>
#include <map>
#include <set>
#include <utility>
#include <vector>

#include "strutil.hpp"
#include "wave.hpp"
#include "waveview.hpp"

namespace blit {

namespace {

constexpr u64 kMostDesign = u64{256} << 20;  // a design's RTLIL read for its places
constexpr size_t kMostParts = 50;            // partitions that failed, looked into
constexpr size_t kMostInside = 24;           // signals inside, and inputs, shown

template <typename F>
void each_line(std::string_view text, F&& f) {
    for (size_t at = 0; at < text.size();) {
        const size_t nl = std::min(text.find('\n', at), text.size());
        std::string_view line = text.substr(at, nl - at);
        if (line.ends_with('\r')) line.remove_suffix(1);
        f(line);
        at = nl + 1;
    }
}

std::string_view word(std::string_view* s) {
    while (!s->empty() && (s->front() == ' ' || s->front() == '\t')) s->remove_prefix(1);
    const size_t e = std::min(s->find_first_of(" \t"), s->size());
    const std::string_view w = s->substr(0, e);
    s->remove_prefix(e);
    return w;
}

std::string_view last_word(std::string_view s) { return s.substr(s.find_last_of(' ') + 1); }

// What is between the quotes after `before` in a line ("... partition 'pwm.out' using ..."), or "".
std::string quoted(std::string_view line, std::string_view before) {
    const size_t at = line.find(before);
    if (at == std::string_view::npos) return {};
    const size_t from = at + before.size(), end = line.find('\'', from);
    return end == std::string_view::npos ? std::string() : std::string(line.substr(from, end - from));
}

// "out[3:0]", "\out" as RTLIL names the wire: "out".
std::string_view net_name(std::string_view net) {
    if (net.starts_with('\\')) net.remove_prefix(1);
    if (net.ends_with(']')) {
        const size_t open = net.rfind('[');
        if (open != std::string_view::npos && open > 0 && net.find_first_not_of("0123456789:", open + 1) == net.size() - 1) net = net.substr(0, open);
    }
    return net;
}

// RTLIL's cells that keep a value, by their type ("$dff", "$_SDFFE_PP0P_").
bool register_cell(std::string_view type) {
    for (const std::string_view t : {"$ff", "$dff", "$sdff", "$adff", "$aldff", "$dlatch", "$adlatch", "$_FF", "$_DFF", "$_SDFF", "$_ALDFF", "$_DLATCH"})
        if (type.starts_with(t)) return true;
    return false;
}

struct Part {
    std::vector<std::string> tried;  // its strategies, in the order they were
    std::string proved_by;
    bool failed = false;
};

// "rtl/pwm.v:5.16-5.19" put in `p`.
bool place_of(std::string_view src, SbyProperty* p) {
    const size_t colon = src.rfind(':');
    if (colon == std::string_view::npos || colon == 0) return false;
    const char* const end = src.data() + src.size();
    const auto [at, bad] = std::from_chars(src.data() + colon + 1, end, p->line);
    if (bad != std::errc() || p->line == 0) return false;
    if (at < end && *at == '.') std::from_chars(at + 1, end, p->col);
    p->file = std::string(src.substr(0, colon));
    return true;
}

// Two lanes' values at a time (one with a value and one without: not the same).
bool same_at(const Lane& a, const Lane& b, u64 t) {
    const u64 i = a.at(t), j = b.at(t);
    if (i == ~u64{0} || j == ~u64{0}) return i == j;
    if (a.kind() != LaneKind::kBits || b.kind() != LaneKind::kBits) return true;
    const u32 width = std::max(a.width(), b.width());
    for (u32 from = 0; from < width; from += 64) {
        auto part = [&](const Lane& l, u64 k, bool xz) -> u64 {
            const u32 n = from < l.width() ? std::min(64u, l.width() - from) : 0;
            return n == 0 ? 0 : xz ? l.xz(k, from, n) : l.bits(k, from, n);
        };
        if (part(a, i, false) != part(b, j, false) || part(a, i, true) != part(b, j, true)) return false;
    }
    return true;
}

}  // namespace

std::string eqy_workdir(std::string_view file, std::string_view) {
    std::string_view base = file.substr(file.find_last_of('/') + 1);
    base = base.substr(0, base.rfind('.'));
    std::string out;
    for (const char c : base)
        if (static_cast<unsigned char>(c) >= 0x80 || std::isalnum(static_cast<unsigned char>(c)) || c == '_') out += c;
    return out;
}

std::string rtlil_net_place(std::string_view il, std::string_view module, std::string_view net) {
    net = net_name(net);
    bool inside = false, over = false;
    std::string_view src, found, of_module;
    each_line(il, [&](std::string_view line) {
        if (over) return;
        std::string_view rest = line;
        const std::string_view w = word(&rest);
        if (w == "attribute") {
            if (word(&rest) == "\\src") src = str_trim(rest, " \"");
            return;
        }
        const std::string_view was = std::exchange(src, std::string_view());
        if (w == "module") {
            const std::string_view name = last_word(line);
            inside = name.starts_with('\\') && name.substr(1) == module;
            if (inside) of_module = was;
        } else if (inside && w == "wire") {
            const std::string_view name = last_word(line);
            if (name.starts_with('\\') && name.substr(1) == net) found = was, over = true;
        } else if (inside && line == "end") {
            over = true;
        }
    });
    if (found.empty()) found = of_module;  // (a net flattened into it: the module is as near as it says)
    return std::string(found.substr(0, found.find('|')));
}

std::string eqy_sat_unsound(std::string_view gold_il) {
    // ("# Generated by Yosys 0.66 (git sha1 ...)", "0.66+12")
    constexpr std::string_view kBy = "# Generated by Yosys ";
    if (!gold_il.starts_with(kBy)) return {};
    std::string_view v = gold_il.substr(kBy.size());
    v = v.substr(0, v.find_first_not_of("0123456789."));
    u32 minor = 0;
    if (!v.starts_with("0.") || std::from_chars(v.data() + 2, v.data() + v.size(), minor).ec != std::errc() || minor >= 72) return {};
    // (A module's wires with a whole initial value, what its registers give,
    // and its wires joined to another.)
    std::set<std::string_view> starts;
    std::vector<std::string_view> kept;
    std::vector<std::pair<std::string_view, std::string_view>> joined;
    bool init = false, cell = false, reg = false, undefined = false;
    each_line(gold_il, [&](std::string_view line) {
        if (undefined) return;
        std::string_view rest = line;
        const std::string_view w = word(&rest);
        if (w == "attribute") {
            if (word(&rest) == "\\init") init = rest.find('x') == std::string_view::npos;
            return;
        }
        if (w == "module") {
            starts.clear(), kept.clear(), joined.clear();
        } else if (w == "wire" && init) {
            starts.insert(last_word(line));
        } else if (w == "cell") {
            cell = true, reg = register_cell(word(&rest));
        } else if (w == "end" && cell) {
            cell = reg = false;
        } else if (w == "end" && line == "end") {
            for (const auto& [x, y] : joined)
                if (starts.contains(x) || starts.contains(y)) starts.insert(x), starts.insert(y);
            undefined = std::ranges::any_of(kept, [&](std::string_view q) { return !starts.contains(q); });
        } else if (w == "connect" && !cell) {
            const std::string_view x = word(&rest), y = word(&rest);
            joined.emplace_back(x, y);
        } else if (w == "connect" && reg && word(&rest) == "\\Q") {
            // ("\count", "{ \a \b [2:0] }")
            for (std::string_view q = word(&rest); !q.empty(); q = word(&rest))
                if (q.front() == '\\' || q.front() == '$') kept.push_back(q);
        }
        init = false;
    });
    return undefined ? std::string(v) : std::string();
}

SbyOutcome eqy_outcome(const std::string& work, const FormalRead& read) {
    SbyOutcome o;
    std::map<std::string, Part> parts;
    std::vector<std::string> failed;
    std::string error;
    each_line(read(work + "/logfile.txt", u64{64} << 20), [&](std::string_view line) {
        // ("EQY 12:47:49 [pwm] run: Running strategy 'sby' on 'pwm.out'..")
        if (line.starts_with("EQY "))
            if (const size_t close = line.find("] "); close != std::string_view::npos) line = line.substr(close + 2);
        if (line.starts_with("DONE (")) o.status = std::string(line.substr(6, line.find_first_of(",)", 6) - 6));
        else if (line.starts_with("Failed to prove equivalence of partition ")) failed.emplace_back(last_word(line));
        else if (const std::string on = quoted(line, "Running strategy '"); !on.empty()) parts[quoted(line, "' on '")].tried.push_back(on);
        else if (const std::string p = quoted(line, "Proved equivalence of partition '"); !p.empty()) parts[p].proved_by = quoted(line, "using strategy '");
        else if (const std::string e = quoted(line, "Execution of strategy '"); !e.empty() && error.empty()) error = "the strategy " + e + " stopped with an error on " + quoted(line, "on partition '");
        else if (const size_t at = line.find("ERROR: "); at != std::string_view::npos && error.empty()) error = std::string(line.substr(at + 7));
    });
    o.result = TestCase::kFailed;
    if (o.status.empty() || (o.status != "PASS" && o.status != "FAIL")) {
        // (One stopped by an error in a design says no more than that.)
        if (o.status.empty() && !error.empty()) o.status = "ERROR";
        o.message = error.empty() ? o.status.empty() ? "" : "eqy stopped with an error" : error;
        return o;
    }
    auto by_sby = [&](const std::string& part, const std::string& strategy) {
        return !read(work + "/strategies/" + part + "/" + strategy + "/" + part + ".sby", 1u << 20).empty();
    };
    // Whether what the `sat` strategy proved can be believed (a strategy is one kind for every partition).
    std::map<std::string, bool> sat;
    std::string yosys;
    for (const auto& [name, p] : parts)
        if (!p.proved_by.empty() && !sat.contains(p.proved_by)) sat[p.proved_by] = !by_sby(name, p.proved_by);
    if (std::ranges::any_of(sat, [](const auto& s) { return s.second; })) yosys = eqy_sat_unsound(read(work + "/gold.il", kMostDesign));
    const std::string doubt = yosys.empty() ? "" : "yosys " + yosys + "'s sat finds any two designs equal where a register has no initial value (0.72 mends it): use the sby strategy";
    if (o.status == "PASS") {
        o.result = TestCase::kPassed;
        if (!doubt.empty()) o.status = "UNKNOWN", o.result = TestCase::kFailed, o.message = "Not proved: " + doubt;
        return o;
    }
    std::vector<std::string> unknown, differ;
    std::string list, gate, gold;
    if (!failed.empty()) list = read(work + "/partition.list", u64{16} << 20), gate = read(work + "/gate.il", kMostDesign), gold = read(work + "/gold.il", kMostDesign);
    for (const std::string& name : failed) {
        const Part& p = parts[name];
        std::string by;
        if (differ.size() + unknown.size() < kMostParts)
            for (const std::string& s : p.tried)
                if (by.empty() && read(work + "/strategies/" + name + "/" + s + "/status", 4096).starts_with("FAIL")) by = s;
        (by.empty() ? unknown : differ).push_back(name);
        if (by.empty()) continue;
        const std::string dir = work + "/strategies/" + name + "/" + by;
        o.traces.push_back(by_sby(name, by) ? dir + "/" + name + "/engine_0/trace.vcd" : dir + "/trace.vcd");
        o.trace_names.push_back(name);
        // ("pwm pwm.out xbits : out[0]": its module, and the bits it gives.)
        std::string module, net;
        each_line(list, [&](std::string_view line) {
            std::string_view rest = line;
            const std::string_view m = word(&rest);
            if (!module.empty() || word(&rest) != name) return;
            module = std::string(m);
            if (const size_t colon = rest.find(" : "); colon != std::string_view::npos) rest = rest.substr(colon + 3), net = std::string(word(&rest));
        });
        SbyProperty prop;
        prop.name = name;
        prop.said = "Not equal: " + name;
        const std::string was = rtlil_net_place(gold, module, net);
        if (place_of(rtlil_net_place(gate, module, net), &prop)) {
            if (SbyProperty g; place_of(was, &g) && (g.file != prop.file || g.line != prop.line)) prop.said += ", gold's at " + g.file + ":" + std::to_string(g.line);
        } else if (!place_of(was, &prop)) {
            continue;
        }
        o.failed.push_back(std::move(prop));
    }
    auto names = [](const std::vector<std::string>& v) { return v.front() + (v.size() > 1 ? " (and " + std::to_string(v.size() - 1) + " more)" : ""); };
    if (!differ.empty()) o.message = "Not equal: " + names(differ);
    if (!unknown.empty()) o.message += (o.message.empty() ? "Neither proved equal nor found to differ: " : "; neither proved nor disproved: ") + names(unknown);
    if (o.message.empty()) o.message = "Not proved equal";
    if (!doubt.empty()) o.message += "; the others are not proved: " + doubt;
    return o;
}

WaveFirst eqy_difference(const Wave& w) {
    WaveFirst f;
    f.at = w.end;
    // (Each variable by its path in the miter. smtbmc's dumps have a scope for
    // each design, yosys's sat one flat list of names with dots in them.)
    std::map<std::string, u32> by;
    for (u32 i = 0; i < w.vars.size(); ++i) {
        std::string p = w.path(i);
        std::erase(p, '\\');
        if (p.starts_with("miter.")) p.erase(0, 6);
        by.emplace(std::move(p), i);
    }
    const auto lane = [&](u32 v) -> const Lane& { return w.lanes[w.vars[v].lane]; };
    bool found = false;
    for (const auto& [name, v] : by) {
        if (!name.starts_with("__po_") || !name.ends_with("__assert.okay")) continue;
        const Lane& l = lane(v);
        for (u64 i = 0; i < l.size(); ++i)
            if (l.bit(i, 0) == Bit::k0) {
                f.at = found ? std::min(f.at, l.time(i)) : l.time(i);
                found = true;
                break;
            }
    }
    auto pair = [&](u32 gold, u32 gate) {
        if (same_at(lane(gold), lane(gate), f.at)) return false;
        f.vars.push_back(gold);
        f.vars.push_back(gate);
        return true;
    };
    // (An output's two by the names the designs have, "gold.out" and
    // "gate.out", where those say the same as the miter's "__po_out__gold".)
    std::set<std::string> done;
    for (const auto& [name, v] : by) {
        if (!name.starts_with("__po_") || !name.ends_with("__gold")) continue;
        const std::string out = name.substr(5, name.size() - 11);
        const auto g = by.find("__po_" + out + "__gate"), x = by.find("gold." + out), y = by.find("gate." + out);
        if (g == by.end()) continue;
        const bool own = x != by.end() && y != by.end() && same_at(lane(x->second), lane(v), f.at) && same_at(lane(y->second), lane(g->second), f.at);
        if (own ? pair(x->second, y->second) : pair(v, g->second)) done.insert(out);
    }
    const size_t outputs = f.vars.size();
    for (const auto& [name, v] : by) {
        if (f.vars.size() >= outputs + kMostInside) break;
        if (!name.starts_with("gold.") || name.starts_with("gold.__p") || done.contains(name.substr(5))) continue;
        if (const auto g = by.find("gate." + name.substr(5)); g != by.end()) pair(v, g->second);
    }
    size_t inputs = 0;
    for (const auto& [name, v] : by)
        if (name.starts_with("__pi_") && name.find('.') == std::string::npos && !name.ends_with("_x") && !name.ends_with("_d") && inputs++ < kMostInside) f.vars.push_back(v);
    return f;
}

}  // namespace blit
