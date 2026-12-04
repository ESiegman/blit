#include "timingpaths.hpp"

#include <algorithm>
#include <charconv>

#include "json.hpp"

namespace blit {

namespace {

std::string_view trim(std::string_view s) {
    const size_t a = s.find_first_not_of(" \t\r");
    if (a == std::string_view::npos) return {};
    return s.substr(a, s.find_last_not_of(" \t\r") - a + 1);
}

bool number(std::string_view s, double* out) {
    s = trim(s);
    if (s.ends_with("ns")) s.remove_suffix(2);
    if (s.starts_with('+')) s.remove_prefix(1);
    if (s.empty()) return false;
    const auto [p, ec] = std::from_chars(s.data(), s.data() + s.size(), *out);
    return ec == std::errc() && p == s.data() + s.size();
}

std::vector<std::string_view> words_of(std::string_view s) {
    std::vector<std::string_view> out;
    for (size_t at = 0; at < s.size();) {
        while (at < s.size() && (s[at] == ' ' || s[at] == '\t')) ++at;
        size_t e = at;
        while (e < s.size() && s[e] != ' ' && s[e] != '\t') ++e;
        if (e > at) out.push_back(s.substr(at, e - at));
        at = e;
    }
    return out;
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
    for (std::string_view l : lines) {
        if (l.ends_with('\r')) l.remove_suffix(1);
        const std::string_view t = trim(l);
        if (t == "Max Delay Paths") max_section = true;
        if (t == "Min Delay Paths") max_section = false;
        if (t.starts_with("Slack")) {
            const size_t colon = t.find(':');
            if (colon == std::string_view::npos) continue;
            out.push_back({});
            p = &out.back();
            p->setup = max_section;
            const std::vector<std::string_view> w = words_of(t.substr(colon + 1));
            p->has_slack = !w.empty() && number(w[0], &p->slack);
            dividers = -1;
            continue;
        }
        if (!p) continue;
        std::string_view v;
        if (field(t, "Source:", &v)) {
            p->from = std::string(words_of(v).empty() ? v : words_of(v)[0]);
        } else if (field(t, "Destination:", &v)) {
            p->to = std::string(words_of(v).empty() ? v : words_of(v)[0]);
        } else if (field(t, "Path Group:", &v)) {
            p->group = std::string(v);
        } else if (field(t, "Path Type:", &v)) {
            p->setup = !v.starts_with("Hold");
        } else if (field(t, "Requirement:", &v)) {
            if (!words_of(v).empty()) number(words_of(v)[0], &p->requirement);
        } else if (field(t, "Data Path Delay:", &v)) {
            const std::vector<std::string_view> w = words_of(v);
            if (!w.empty()) number(w[0], &p->delay);
            for (size_t i = 0; i + 1 < w.size(); ++i) {
                if (w[i] == "(logic") number(w[i + 1], &p->logic);
                if (w[i] == "route") number(w[i + 1], &p->route);
            }
        } else if (field(t, "Logic Levels:", &v)) {
            double n = 0;
            if (!words_of(v).empty() && number(words_of(v)[0], &n)) p->levels = static_cast<u32>(n);
        } else if (t.starts_with("Location") && t.find("Incr(ns)") != std::string_view::npos && t.find("Netlist Resource") != std::string_view::npos) {
            res_col = l.find("Netlist Resource");
            type_col = l.find("Delay type");
            dividers = 0;
            held_type.clear();
        } else if (dividers >= 0 && t.starts_with("-----")) {
            ++dividers;
            if (dividers >= 3) dividers = -1;
        } else if (dividers == 2 && !t.empty()) {
            // A hop: its type (on a line of its own when long), its delay and time, its resource.
            const std::string_view left = l.substr(0, std::min(res_col, l.size()));
            const std::string_view res = res_col < l.size() ? trim(l.substr(res_col)) : std::string_view();
            std::vector<double> nums;
            std::string type = held_type;
            for (const std::string_view w : words_of(type_col < left.size() ? left.substr(type_col) : std::string_view())) {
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

// ---------------------------------------------------------------- nextpnr

std::string clock_of(std::string_view s) {
    // "posedge clk$SB_IO_IN_$glb_clk" is clk
    if (const size_t sp = s.find(' '); sp != std::string_view::npos) s = s.substr(sp + 1);
    return std::string(s.substr(0, std::min(s.find('$'), s.size())));
}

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
            if (h.net && s["sources"].is_array() && s["sources"].size()) h.source = std::string(s["sources"].at(0).str());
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

}  // namespace

std::vector<TimingPath> timing_paths(std::string_view text) {
    std::vector<TimingPath> out;
    const std::string_view t = trim(text);
    if (t.starts_with('{')) {
        if (t.find("\"critical_paths\"") == std::string_view::npos) return out;
        json::Doc d;
        if (d.parse(std::string(t))) out = nextpnr(d);
    } else if (t.find("Slack") != std::string_view::npos) {
        out = vivado(text);
    }
    std::ranges::stable_sort(out, [](const TimingPath& a, const TimingPath& b) {
        if (a.setup != b.setup) return a.setup;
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
    const bool is_pin = !last.empty() && last.size() <= 8 && last[0] >= 'A' && last[0] <= 'Z' &&
                        std::ranges::all_of(last, [](char c) { return (c >= 'A' && c <= 'Z') || (c >= '0' && c <= '9') || c == '_'; });
    return std::string(is_pin ? pin.substr(0, slash) : pin);
}

}  // namespace blit
