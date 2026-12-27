#include "timingpaths.hpp"

#include <algorithm>
#include <charconv>
#include <cmath>
#include <utility>

#include "strutil.hpp"
#include "json.hpp"

namespace blit {

namespace {

std::string_view trim(std::string_view s) { return str_trim(s, " \t\r"); }

bool number(std::string_view s, double* out) {
    s = trim(s);
    if (s.ends_with("ns")) s.remove_suffix(2);
    if (s.starts_with('+')) s.remove_prefix(1);
    if (s.empty()) return false;
    const auto [p, ec] = std::from_chars(s.data(), s.data() + s.size(), *out);
    return ec == std::errc() && p == s.data() + s.size();
}

// "Key:   value" after `key` (the first word of the value, or all of it).
bool field(std::string_view t, std::string_view key, std::string_view* value) {
    if (!t.starts_with(key)) return false;
    *value = trim(t.substr(key.size()));
    return true;
}

// ---------------------------------------------------------------- Vivado

std::vector<TimingPath> vivado(std::string_view text) {
    std::vector<TimingPath> out;
    std::vector<std::string_view> lines;
    for (size_t at = 0; at < text.size();) {
        const size_t nl = std::min(text.find('\n', at), text.size());
        lines.push_back(text.substr(at, nl - at));
        at = nl + 1;
    }
    bool max_section = true;  // (Max Delay Paths: setup; Min Delay Paths: hold)
    TimingPath* p = nullptr;
    size_t res_col = 0, type_col = 0;
    int dividers = -1;  // (after the table's header: 1 the source clock's, 2 the data path, 3 after it)
    std::string held_type;
    std::vector<TimingHop> first;  // (the table's first part, the source clock's; the data path itself in one that starts at no clock: "sw[8] (IN)")
    for (std::string_view l : lines) {
        if (l.ends_with('\r')) l.remove_suffix(1);
        const std::string_view t = trim(l);
        if (t == "Max Delay Paths") max_section = true;
        if (t == "Min Delay Paths") max_section = false;
        // (A section's own heading, at the line's start, is no field of the path before it.)
        if (l == "Max Delay Paths" || l == "Min Delay Paths" || l == "Pulse Width Checks" || l.starts_with("Path Group:") || l.starts_with("From Clock:")) p = nullptr;
        if (t.starts_with("Slack")) {
            const size_t colon = t.find(':');
            if (colon == std::string_view::npos) continue;
            out.push_back({});
            p = &out.back();
            p->setup = max_section;
            const std::vector<std::string_view> w = str_words(t.substr(colon + 1));
            p->timed = w.empty() || w[0] != "inf";
            p->has_slack = p->timed && !w.empty() && number(w[0], &p->slack);
            dividers = -1;
            continue;
        }
        if (!p) continue;
        std::string_view v;
        if (field(t, "Source:", &v)) {
            p->from = std::string(str_words(v).empty() ? v : str_words(v)[0]);
        } else if (field(t, "Destination:", &v)) {
            p->to = std::string(str_words(v).empty() ? v : str_words(v)[0]);
        } else if (field(t, "Path Group:", &v)) {
            p->group = std::string(v);
        } else if (field(t, "Path Type:", &v)) {
            // ("Setup (Max at Slow Process Corner)", "Removal (Min at ...)"; with no clock "Max at ...")
            p->setup = !v.starts_with("Hold") && !v.starts_with("Removal") && !v.starts_with("Min");
        } else if (field(t, "Requirement:", &v)) {
            if (!str_words(v).empty()) number(str_words(v)[0], &p->requirement);
        } else if (field(t, "Data Path Delay:", &v)) {
            const std::vector<std::string_view> w = str_words(v);
            if (!w.empty()) number(w[0], &p->delay);
            for (size_t i = 0; i + 1 < w.size(); ++i) {
                if (w[i] == "(logic") number(w[i + 1], &p->logic);
                if (w[i] == "route") number(w[i + 1], &p->route);
            }
        } else if (field(t, "Logic Levels:", &v)) {
            double n = 0;
            if (!str_words(v).empty() && number(str_words(v)[0], &n)) p->levels = static_cast<u32>(n);
        } else if (t.starts_with("Location") && t.find("Incr(ns)") != std::string_view::npos && t.find("Netlist Resource") != std::string_view::npos) {
            res_col = l.find("Netlist Resource");
            type_col = l.find("Delay type");
            dividers = 0;
            held_type.clear(), first.clear();
        } else if (dividers >= 0 && t.starts_with("-----")) {
            if (++dividers == 2) first = std::exchange(p->hops, {}), held_type.clear();
            if (dividers >= 3) dividers = -1;
        } else if (dividers == 2 && t.empty()) {
            if (p->hops.empty()) p->hops = std::move(first);
            dividers = -1;
        } else if (dividers >= 1 && !t.empty()) {
            // A hop: its type (on a line of its own when long), its delay and time, its resource.
            const std::string_view left = l.substr(0, std::min(res_col, l.size()));
            const std::string_view res = res_col < l.size() ? trim(l.substr(res_col)) : std::string_view();
            std::vector<double> nums;
            std::string type = held_type;
            for (const std::string_view w : str_words(type_col < left.size() ? left.substr(type_col) : std::string_view())) {
                double n = 0;
                if (number(w, &n)) nums.push_back(n);
                else if (w != "r" && w != "f" && nums.empty()) type += (type.empty() ? "" : " ") + std::string(w);
            }
            if (nums.empty() && res.empty()) {  // (the type alone: its figures on the next line)
                held_type = type;
                continue;
            }
            held_type.clear();
            TimingHop h;
            h.type = type;
            h.name = std::string(res);
            h.net = type.starts_with("net");
            if (nums.size() >= 2) h.incr = nums[nums.size() - 2], h.at = nums.back();
            else if (!p->hops.empty()) h.at = p->hops.back().at;
            p->hops.push_back(std::move(h));
        }
    }
    return out;
}

// ---------------------------------------------------------------- OpenSTA

// A line a pin: [fanout] [cap] [slew] delay time [^|v] CELL/PIN (TYPE), a
// net's its name alone, "net16 (net)". The delay of the wire to a pin is on
// the pin's own line. The clock's way to the start point comes first where
// it was asked for, and its way to the end point's after the arrival.
std::vector<TimingPath> opensta(std::string_view text) {
    std::vector<TimingPath> out;
    TimingPath* p = nullptr;
    enum { kHead, kData, kRequired } at = kHead;
    bool wire = false;    // (the line before was a net's: this pin's delay is its)
    bool started = false; // (past the start point's own pin)
    std::string start;
    double launch = 0, begun = 0;
    for (std::string_view l : str_split(text, '\n')) {
        const std::string_view t = trim(l);
        std::string_view v;
        if (field(t, "Startpoint:", &v)) {
            out.emplace_back();
            p = &out.back();
            const std::vector<std::string_view> w = str_words(v);
            start = w.empty() ? std::string() : std::string(w[0]);
            p->from = start;
            at = kHead, wire = started = false, launch = begun = 0;
            continue;
        }
        if (!p) continue;
        if (field(t, "Endpoint:", &v)) {
            const std::vector<std::string_view> w = str_words(v);
            if (!w.empty()) p->to = std::string(w[0]);
        } else if (field(t, "Path Group:", &v)) {
            p->group = std::string(v);
        } else if (field(t, "Path Type:", &v)) {
            p->setup = !v.starts_with("min");
        } else if (t.starts_with("-----") && at == kHead) {
            at = kData;
        } else if (const size_t s = t.find("slack ("); s != std::string_view::npos) {
            const std::vector<std::string_view> w = str_words(t.substr(0, s));
            p->has_slack = !w.empty() && number(w.back(), &p->slack);
            p = nullptr;
        } else if (at != kHead) {
            std::vector<std::string_view> w = str_words(t);
            std::vector<double> nums;
            size_t i = 0;
            for (double n = 0; i < w.size() && number(w[i], &n); ++i) nums.push_back(n);
            if (i < w.size() && (w[i] == "^" || w[i] == "v")) ++i;
            if (i >= w.size()) continue;
            const double when = nums.empty() ? 0 : nums.back(), delay = nums.size() < 2 ? 0 : nums[nums.size() - 2];
            const std::string_view what = t.substr(static_cast<size_t>(w[i].data() - t.data()));
            if (at == kRequired) {
                if (what.starts_with("clock ") && what.ends_with("edge)") && p->requirement == 0) p->requirement = when - launch;
                continue;
            }
            const auto ends_at = [&](const std::string& pin) { return pin.starts_with(p->to) && pin.size() > p->to.size() && pin[p->to.size()] == '/'; };
            if (what.starts_with("data arrival time")) {
                p->delay = when - begun;
                at = kRequired;
                continue;
            }
            if (what.starts_with("clock ") && what.ends_with("edge)")) {
                launch = begun = when;
                continue;
            }
            if (!what.ends_with(')') || what.starts_with("clock ") || what.find(" delay") != std::string_view::npos) {  // (the clock's latency, an input's delay)
                if (!nums.empty() && !started) begun = when;
                continue;
            }
            const std::string name(w[i]);
            const std::string_view type = what.size() > name.size() ? trim(what.substr(name.size())) : std::string_view();
            if (type == "(net)") {
                if (!started) continue;  // (the clock's)
                TimingHop h;
                h.type = "net", h.name = name, h.net = true;
                h.at = p->hops.empty() ? when : p->hops.back().at;
                p->hops.push_back(std::move(h));
                wire = true;
                continue;
            }
            // (The start point: its clock's pin, or the chip's own input; what led there is the clock's.)
            if (!started) {
                const bool here = name == start || (name.starts_with(start) && name.size() > start.size() && name[start.size()] == '/');
                if (!here) continue;
                started = true;
                if (name != start) {  // (its clock pin: the path is from there)
                    p->from = name, begun = when;
                    continue;
                }
            }
            if (wire && !p->hops.empty()) {
                p->hops.back().incr = delay, p->hops.back().at = when;
                p->route += delay;
                wire = false;
                if (ends_at(name)) p->to = name;
                continue;
            }
            if (ends_at(name) && !p->hops.empty()) {  // (no nets listed: the end point's pin, with the last wire's delay)
                p->to = name, p->route += delay;
                continue;
            }
            TimingHop h;
            h.type = std::string(type.size() > 2 ? type.substr(1, type.size() - 2) : type), h.name = name;
            h.incr = delay, h.at = when;
            p->logic += delay;
            p->hops.push_back(std::move(h));
        }
    }
    // (The same path in two of a report's sections; one with nothing in it.)
    std::vector<TimingPath> kept;
    for (TimingPath& q : out) {
        if (!q.has_slack) continue;
        for (const TimingHop& h : q.hops)
            if (!h.net && h.type != "in" && h.type != "out") q.levels += timing_cell(h.name) != timing_cell(q.from) && timing_cell(h.name) != timing_cell(q.to);
        const auto same = std::ranges::find_if(kept, [&](const TimingPath& k) { return k.setup == q.setup && k.from == q.from && k.to == q.to && std::abs(k.slack - q.slack) < 0.0006; });
        if (same == kept.end()) kept.push_back(std::move(q));
        else if (same->hops.size() < q.hops.size()) *same = std::move(q);
    }
    return kept;
}

// ---------------------------------------------------------------- nextpnr

std::string clock_of(std::string_view s) {
    // "posedge clk$SB_IO_IN_$glb_clk" is clk
    if (const size_t sp = s.find(' '); sp != std::string_view::npos) s = s.substr(sp + 1);
    return std::string(s.substr(0, std::min(s.find('$'), s.size())));
}

// A place in yosys's own cell maps (".../share/yosys/xilinx/lut_map.v:30.21-30.22"), not in the design.
bool yosys_own(std::string_view source) { return source.find("/share/yosys/") != std::string_view::npos; }

std::vector<TimingPath> nextpnr(const json::Doc& d) {
    std::vector<TimingPath> out;
    const json::Value fmax = d.root()["fmax"];
    for (const json::Value cp : d.root()["critical_paths"]) {
        TimingPath p;
        const std::string from_clock = clock_of(cp["from"].str()), to_clock = clock_of(cp["to"].str());
        p.group = from_clock == to_clock ? from_clock : from_clock + " \xE2\x86\x92 " + to_clock;
        double at = 0;
        for (const json::Value s : cp["path"]) {
            TimingHop h;
            h.type = std::string(s["type"].str());
            h.incr = s["delay"].number();
            at += h.incr;
            h.at = at;
            h.net = h.type == "routing";
            const json::Value to = s["to"];
            h.name = h.net && !s["net"].str().empty() ? std::string(s["net"].str()) : std::string(to["cell"].str()) + (to["port"].str().empty() ? "" : "/" + std::string(to["port"].str()));
            if (h.net)
                for (const json::Value from : s["sources"])
                    if (h.source.empty() && !yosys_own(from.str())) h.source = std::string(from.str());
            if (h.net) p.route += h.incr;
            else p.logic += h.incr;
            if (h.type == "logic") ++p.levels;
            if (p.hops.empty()) {
                const json::Value from = s["from"];
                p.from = std::string(from["cell"].str()) + (from["port"].str().empty() ? "" : "/" + std::string(from["port"].str()));
            }
            p.to = std::string(to["cell"].str()) + (to["port"].str().empty() ? "" : "/" + std::string(to["port"].str()));
            p.hops.push_back(std::move(h));
        }
        p.delay = at;
        // (the slack: the period the clock was asked for, less the path's delay)
        for (const json::Value f : fmax)
            if (clock_of(std::string("x ") + std::string(f.key())) == to_clock && f["constraint"].number() > 0) {
                p.requirement = 1000.0 / f["constraint"].number();
                p.slack = p.requirement - p.delay;
                p.has_slack = true;
            }
        out.push_back(std::move(p));
    }
    return out;
}

// Its log's own, which it always writes: "Critical path report for clock 'C'
// (posedge -> posedge):" or "for cross-domain path 'A' -> 'B':", then a line
// a segment, "clk-to-q  1.39  1.39 Source CELL.PORT" or "routing  1.76  3.15
// Net NAME (x,y) -> (x,y)", a net's with its sink and where it is defined
// after it. (Before 0.8 a segment has no type.) A log with several rounds
// has a pair's report in each: the last is the routed design's.
std::vector<TimingPath> nextpnr_log(std::string_view text) {
    std::vector<TimingPath> out;
    std::vector<std::pair<std::string, double>> wanted;  // (each clock's frequency asked for, MHz)
    std::vector<std::string> ends;                       // (each path's clock at its end)
    TimingPath* p = nullptr;
    bool defined = false;
    const auto quoted = [](std::string_view s, size_t* at) {
        const size_t a = s.find('\'', *at), b = a == std::string_view::npos ? a : s.find('\'', a + 1);
        if (b == std::string_view::npos) return std::string_view();
        *at = b + 1;
        return s.substr(a + 1, b - a - 1);
    };
    const auto pin = [](std::string_view s) {  // CELL.PORT as CELL/PORT
        std::string name(s);
        if (const size_t dot = name.rfind('.'); dot != std::string::npos) name[dot] = '/';
        return name;
    };
    for (std::string_view l : str_split(text, '\n')) {
        for (const std::string_view head : {"Info: ", "ERROR: ", "Warning: "})
            if (l.starts_with(head)) {
                l.remove_prefix(head.size());
                break;
            }
        const std::string_view t = trim(l);
        if (t.starts_with("Max frequency for clock '")) {
            size_t at = 0;
            const std::string clock = clock_of("x " + std::string(quoted(t, &at)));
            double mhz = 0;
            if (const size_t a = t.find(" at ", at); a != std::string_view::npos && number(t.substr(a + 4, t.find(' ', a + 4) - a - 4), &mhz)) wanted.emplace_back(clock, mhz);
            continue;
        }
        if (t.starts_with("Critical path report for ")) {
            size_t at = 0;
            const bool one = t.find("for clock '") != std::string_view::npos;
            const std::string from = std::string(quoted(t, &at)), to = one ? from : std::string(quoted(t, &at));
            const std::string a = clock_of(one ? "x " + from : from), b = clock_of(one ? "x " + to : to);
            const std::string group = a == b ? a : a + " \xE2\x86\x92 " + b;
            auto had = std::ranges::find(out, group, &TimingPath::group);
            if (had == out.end()) out.emplace_back(), ends.emplace_back(), had = out.end() - 1;
            *had = {};
            p = &*had;
            p->group = group, ends[static_cast<size_t>(had - out.begin())] = b;
            defined = false;
            continue;
        }
        if (!p) continue;
        const std::vector<std::string_view> w = str_words(t);
        if (w.empty() || t.find(" ns logic, ") != std::string_view::npos) {
            p = nullptr;
            continue;
        }
        if (w[0] == "Sink" && w.size() > 1) {
            p->to = pin(w[1]);
        } else if (t == "Defined in:") {
            defined = true;
        } else if (const auto kind = std::ranges::find_if(w, [](std::string_view x) { return x == "Source" || x == "Net"; }); kind != w.end() && kind + 1 != w.end() && kind - w.begin() >= 2) {
            TimingHop h;
            h.net = *kind == "Net";
            if (!number(*(kind - 2), &h.incr) || !number(*(kind - 1), &h.at)) continue;
            h.type = kind - w.begin() > 2 ? std::string(w[0]) : h.net ? "routing" : "logic";
            h.name = h.net ? std::string(kind[1]) : pin(kind[1]);
            if (p->hops.empty()) p->from = h.name;
            if (!h.net) p->to = h.name;
            (h.net ? p->route : p->logic) += h.incr;
            if (h.type == "logic") ++p->levels;
            p->delay = h.at;
            p->hops.push_back(std::move(h));
            defined = false;
        } else if (defined && !p->hops.empty() && p->hops.back().source.empty() && !yosys_own(w[0])) {
            p->hops.back().source = std::string(w[0]);  // (the design's own, not yosys's cell maps)
        }
    }
    for (size_t i = 0; i < out.size(); ++i)
        for (const auto& [clock, mhz] : wanted)
            if (clock == ends[i] && mhz > 0) out[i].requirement = 1000.0 / mhz, out[i].slack = out[i].requirement - out[i].delay, out[i].has_slack = true;
    std::erase_if(out, [](const TimingPath& q) { return q.hops.empty(); });
    return out;
}

}  // namespace

std::vector<TimingPath> timing_paths(std::string_view text) {
    std::vector<TimingPath> out;
    const std::string_view t = trim(text);
    if (t.starts_with('{')) {
        if (t.find("\"critical_paths\"") == std::string_view::npos) return out;
        json::Doc d;
        if (d.parse(std::string(t))) out = nextpnr(d);
    } else if (t.find("Critical path report for ") != std::string_view::npos) {
        out = nextpnr_log(text);
    } else if (t.find("Startpoint:") != std::string_view::npos) {
        out = opensta(text);
    } else if (t.find("Slack") != std::string_view::npos) {
        out = vivado(text);
    }
    std::ranges::stable_sort(out, [](const TimingPath& a, const TimingPath& b) {
        if (a.timed != b.timed) return a.timed;
        if (a.setup != b.setup) return a.setup;
        if (!a.timed) return a.delay > b.delay;
        return a.has_slack && (!b.has_slack || a.slack < b.slack);
    });
    return out;
}

std::string timing_cell(std::string_view pin) {
    // (a pin's name: upper case letters and digits, maybe a bit's index: C, Q, D, CO[3], O[1], I0)
    const size_t slash = pin.rfind('/');
    if (slash == std::string_view::npos) return std::string(pin);
    std::string_view last = pin.substr(slash + 1);
    if (const size_t b = last.find('['); b != std::string_view::npos && last.ends_with(']')) last = last.substr(0, b);
    const bool is_pin = !last.empty() && last[0] >= 'A' && last[0] <= 'Z' &&
                        std::ranges::all_of(last, [](char c) { return (c >= 'A' && c <= 'Z') || (c >= '0' && c <= '9') || c == '_'; });
    return std::string(is_pin ? pin.substr(0, slash) : pin);
}

}  // namespace blit
