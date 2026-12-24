// (countergroups.hpp)
#include "countergroups.hpp"

#include <algorithm>
#include <cmath>
#include <cstdlib>
#include <format>
#include <limits>

#include "json.hpp"
#include "shell.hpp"

namespace blit {

namespace {

constexpr double kNone = std::numeric_limits<double>::quiet_NaN();
constexpr size_t kCpusApart = 16;  // more CPUs than these are not shown one by one

template <class Fn>
void each_line(std::string_view text, const Fn& fn) {
    for (size_t at = 0; at < text.size();) {
        const size_t nl = std::min(text.find('\n', at), text.size());
        std::string_view l = text.substr(at, nl - at);
        if (l.ends_with('\r')) l.remove_suffix(1);
        fn(l);
        at = nl + 1;
    }
}

std::string_view trimmed(std::string_view s) {
    while (!s.empty() && (s.front() == ' ' || s.front() == '\t')) s.remove_prefix(1);
    while (!s.empty() && (s.back() == ' ' || s.back() == '\t')) s.remove_suffix(1);
    return s;
}

// A number as a tool prints it; NaN for "nan", "-", "<not counted>", "".
double number(std::string_view s) {
    const std::string t(trimmed(s));
    char* end = nullptr;
    const double v = std::strtod(t.c_str(), &end);
    return t.empty() || end == t.c_str() || !std::isfinite(v) ? kNone : v;
}

// "Memory bandwidth [MBytes/s]" parted into its name and unit.
void split_unit(std::string_view whole, std::string* name, std::string* unit) {
    whole = trimmed(whole);
    const size_t open = whole.rfind('[');
    if (open == std::string_view::npos || !whole.ends_with(']')) {
        *name = whole;
        return;
    }
    *name = trimmed(whole.substr(0, open));
    *unit = whole.substr(open + 1, whole.size() - open - 2);
}

// What the tool said itself, as the scripts print it.
std::string said_of(std::string_view text) {
    std::string out;
    each_line(text, [&](std::string_view l) {
        if (!l.starts_with("blit: err ")) return;
        l = trimmed(l.substr(10));
        if (l.empty() || l == "Error:" || l.find_first_not_of("-=*") == std::string_view::npos) return;
        if (out.size() < 400) out += (out.empty() ? "" : " ") + std::string(l);
    });
    return out;
}

// ---------------------------------------------------------------- LIKWID

// `likwid-perfctr -a`: "  MEM_DP\tOverview of ..." under a line of dashes. A
// list of a GPU's groups may follow, under a heading of its own: left out.
std::vector<CounterGroup> likwid_groups(std::string_view text) {
    std::vector<CounterGroup> out;
    bool in = false, over = false;
    each_line(text, [&](std::string_view l) {
        if (over) return;
        if (l.starts_with("----")) return void(in = true);
        const size_t tab = l.find('\t');
        if (!in) return;
        if (tab == std::string_view::npos) return void(over = !out.empty());
        const std::string_view name = trimmed(l.substr(0, tab));
        if (!name.empty() && name.find(' ') == std::string_view::npos) out.push_back({std::string(name), std::string(trimmed(l.substr(tab + 1))), 0});
    });
    return out;
}

std::string likwid_run(const std::string& group, const std::string& program, const std::string& args) {
    // (Every CPU counted and the program left where the system runs it: -c, not -C, which pins it.)
    return "d=$(mktemp -d) && n=$(getconf _NPROCESSORS_ONLN) && c=0 && if [ \"$n\" -gt 1 ]; then c=0-$((n-1)); fi; likwid-perfctr -c $c -g " + sh_word(group) + " -O -o \"$d/out.csv\" " + program +
           (args.empty() ? "" : " " + args) + " >\"$d/said\" 2>\"$d/err\"; echo \"blit: status $?\"; cat \"$d/out.csv\" 2>/dev/null; cat \"$d/err\" \"$d/said\" | grep -iE 'error|cannot|permission|not found|not supported|unsupported' | head -n 5 | sed 's/^/blit: err /'; rm -rf \"$d\"";
}

// Its CSV: "TABLE,Group 1 Metric,MEM_DP,22,,", a heading ("Metric,HWThread
// 0,HWThread 1"), a row each. The tables of totals ("... STAT") are left out:
// what adds up is known here.
CounterReading likwid_read(std::string_view text) {
    CounterReading r;
    enum { kNothing, kEvents, kMetrics } in = kNothing;
    bool heading = false;
    each_line(text, [&](std::string_view l) {
        if (l.starts_with("blit: ")) return void(in = kNothing);
        std::vector<std::string_view> cells;
        for (size_t at = 0; at <= l.size();) {
            const size_t comma = std::min(l.find(',', at), l.size());
            cells.push_back(trimmed(l.substr(at, comma - at)));
            at = comma + 1;
        }
        while (!cells.empty() && cells.back().empty()) cells.pop_back();
        if (cells.empty()) return;
        if (cells[0] == "STRUCT") return void(in = kNothing);
        if (cells[0] == "CPU type:" && cells.size() > 1) return void(r.cpu = cells[1]);
        if (cells[0] == "TABLE") {
            const bool stat = cells.size() > 1 && cells[1].ends_with("STAT");
            in = stat || cells.size() < 3 ? kNothing : cells[1].ends_with("Raw") ? kEvents : cells[1].ends_with("Metric") ? kMetrics : kNothing;
            if (in != kNothing) r.group = cells[2];
            heading = true;
            return;
        }
        if (in == kNothing) return;
        const size_t first = in == kEvents ? 2 : 1;
        if (heading) {
            heading = false;
            r.cpus.assign(cells.begin() + static_cast<std::ptrdiff_t>(std::min(first, cells.size())), cells.end());
            return;
        }
        CounterValue v;
        if (in == kEvents) v.name = cells[0];
        else split_unit(cells[0], &v.name, &v.unit);
        for (size_t k = 0; k < r.cpus.size(); ++k) v.each.push_back(first + k < cells.size() ? number(cells[first + k]) : kNone);
        if (std::isnan(v.total())) {
            if (in == kEvents) r.missing.push_back(v.name);
        } else if (in == kMetrics && v.name == "Runtime (RDTSC)") {
            r.seconds = v.most();
        }
        (in == kEvents ? r.events : r.metrics).push_back(std::move(v));
    });
    if (!r.metrics.empty() || !r.events.empty()) return r;
    r.error = said_of(text);
    if (r.error.find("MSR") != std::string::npos || r.error.find("ermission") != std::string::npos || r.error.find("ermitted") != std::string::npos)
        r.error = "LIKWID may not read the counters as you: it needs its access daemon (likwid-accessD, with the msr module loaded), or a LIKWID built to count through perf_event. It said: " + r.error;
    else if (r.error.empty()) r.error = "LIKWID counted nothing";
    return r;
}

// ---------------------------------------------------------------- perf

// `perf list --raw-dump metricgroup` is one line of names; `perf list
// metricgroups` a line each: "Backend [Grouping from ...]".
std::vector<CounterGroup> perf_groups(std::string_view text) {
    std::vector<CounterGroup> out;
    each_line(text, [&](std::string_view l) {
        l = trimmed(l);
        if (l.empty() || l.ends_with(':') || l.starts_with("List of")) return;
        const size_t space = l.find(' ');
        std::string_view name = l.substr(0, space), about = space == std::string_view::npos ? std::string_view() : trimmed(l.substr(space));
        if (about.starts_with('[') && about.ends_with(']')) about = about.substr(1, about.size() - 2);
        else if (!about.empty()) return;  // (a sentence, not a group)
        if (about.starts_with("Grouping from")) about = {};
        out.push_back({std::string(name), std::string(about), 0});
    });
    return out;
}

std::string perf_run(const std::string& group, const std::string& program, const std::string& args) {
    return "f=$(mktemp) && e=$(mktemp) && perf stat -j -M " + sh_word(group) + " -e duration_time -o \"$f\" -- " + program + (args.empty() ? "" : " " + args) +
           " >/dev/null 2>\"$e\"; echo \"blit: status $?\"; cat \"$f\"; head -n 5 \"$e\" | sed 's/^/blit: err /'; rm -f \"$f\" \"$e\"";
}

CounterReading perf_read(std::string_view text) {
    CounterReading r = perf_stat_read(text);
    const bool any = std::ranges::any_of(r.events, [](const CounterValue& v) { return !std::isnan(v.total()); }) || !r.metrics.empty();
    if (any) return r;
    r.error = said_of(text);
    if (r.error.find("aranoid") != std::string::npos || r.error.find("ermission") != std::string::npos)
        r.error = "perf may not count as you: sudo sysctl kernel.perf_event_paranoid=1. It said: " + r.error;
    else if (r.error.starts_with("event syntax error")) r.error = "this machine does not have the group's events (a virtual machine often has no counters)";
    else if (!r.missing.empty()) r.error = "this machine counts none of the group's events (a virtual machine often has no counters)";
    else if (r.error.empty()) r.error = "perf counted nothing";
    return r;
}

std::string cell(std::string_view s) {
    std::string out;
    for (const char c : s) {
        if (c == '|') out += '\\';
        out += c;
    }
    return out;
}

// Three figures or four, plainly where that is short.
std::string figure(double v) {
    if (std::isnan(v)) return "\xE2\x80\x94";
    const double a = std::fabs(v);
    if (a == 0) return "0";
    if (a >= 1e6 || a < 1e-3) return std::format("{:.3g}", v);
    return a >= 1000 ? std::format("{:.0f}", v) : std::format("{:.4g}", v);
}

}  // namespace

// ---------------------------------------------------------------- values

double CounterValue::total() const {
    double sum = 0;
    bool any = false;
    for (const double v : each)
        if (!std::isnan(v)) sum += v, any = true;
    return any ? sum : kNone;
}
double CounterValue::mean() const {
    const auto n = std::ranges::count_if(each, [](double v) { return !std::isnan(v); });
    return n ? total() / static_cast<double>(n) : kNone;
}
double CounterValue::least() const {
    double out = kNone;
    for (const double v : each)
        if (!std::isnan(v) && !(v >= out)) out = v;
    return out;
}
double CounterValue::most() const {
    double out = kNone;
    for (const double v : each)
        if (!std::isnan(v) && !(v <= out)) out = v;
    return out;
}
bool CounterValue::adds() const {
    if (unit.empty()) return name.find(' ') == std::string::npos && name != "CPI" && name != "IPC";  // (an event's count)
    return unit.ends_with("/s") || unit.ends_with("Bytes") || unit.ends_with("B") || unit == "J" || unit == "Joules" || unit == "W";
}

const CounterValue* CounterReading::metric(std::string_view name, std::string_view unit) const {
    for (const CounterValue& v : metrics)
        if (v.name == name && v.unit == unit) return &v;
    return nullptr;
}

std::string counter_amount(double v) {
    const double a = std::fabs(v);
    for (const auto& [least, one, letter] : {std::tuple(1e12, 1e12, " T"), std::tuple(1e9, 1e9, " G"), std::tuple(1e6, 1e6, " M"), std::tuple(1e4, 1e3, " k")})
        if (a >= least) return std::format("{:.3g}{}", v / one, letter);
    return std::format("{:.4g}", v);
}

CounterReading perf_stat_read(std::string_view text) {
    CounterReading r;
    each_line(text, [&](std::string_view l) {
        l = trimmed(l);
        if (!l.starts_with('{')) return;
        json::Doc doc;
        if (!doc.parse(std::string(l))) return;
        const json::Value j = doc.root();
        const auto value = [&](const char* key) { return j[key].is_number() ? j[key].number() : number(j[key].str()); };
        if (const std::string event(j["event"].str()); !event.empty()) {
            CounterValue v;
            v.name = event, v.unit = j["unit"].str();
            v.each.push_back(value("counter-value"));
            if (const double share = value("pcnt-running"); !std::isnan(share)) v.running = share;
            if (event == "duration_time") {
                if (!std::isnan(v.each[0])) r.seconds = v.each[0] / 1e9;
            } else {
                // (An event of several metrics is said once for each group it was counted in: once is kept.)
                const auto had = std::ranges::find(r.events, v.name, &CounterValue::name);
                if (had == r.events.end()) r.events.push_back(std::move(v));
                else if (std::isnan(had->each[0])) *had = std::move(v);
            }
        }
        // ("metric-unit" : "%  tma_core_bound": the unit, then the metric's name.)
        const std::string_view said = trimmed(j["metric-unit"].str());
        if (said.empty() || said == "(null)") return;
        CounterValue m;
        const size_t gap = said.find("  ");
        if (gap != std::string_view::npos) {
            m.unit = trimmed(said.substr(0, gap)), m.name = trimmed(said.substr(gap));
        } else if (said.starts_with('%') || said.find(' ') == std::string_view::npos) {
            const size_t sp = said.rfind(' ');
            if (sp != std::string_view::npos) m.unit = trimmed(said.substr(0, sp));
            m.name = said.substr(sp == std::string_view::npos ? 0 : sp + 1);
        } else {
            return;  // (perf's own words beside an event: "of all branches", "GHz")
        }
        m.each.push_back(value("metric-value"));
        if (m.name.empty() || std::isnan(m.each[0]) || r.metric(m.name, m.unit)) return;
        r.metrics.push_back(std::move(m));
    });
    for (const CounterValue& v : r.events)
        if (std::isnan(v.total())) r.missing.push_back(v.name);
    return r;
}

const std::vector<CounterTool>& counter_tools() {
    static const std::vector<CounterTool> tools = {
        {"LIKWID", "likwid-perfctr", "likwid-perfctr -a 2>/dev/null", likwid_groups, likwid_run, likwid_read},
        {"perf", "perf", "perf list metricgroups 2>/dev/null", perf_groups, perf_run, perf_read},
    };
    return tools;
}

std::string counter_list_script() {
    std::string s;
    for (const CounterTool& t : counter_tools())
        s += "if command -v " + std::string(t.program) + " >/dev/null 2>&1; then echo 'blit: groups " + t.name + "'; " + t.list + "; else echo 'blit: none " + t.name + "'; fi; ";
    return s;
}

std::vector<CounterGroup> counter_list(std::string_view text, std::vector<std::string>* none) {
    std::vector<CounterGroup> out;
    const std::vector<CounterTool>& tools = counter_tools();
    for (size_t t = 0; t < tools.size(); ++t) {
        const std::string head = "blit: groups " + std::string(tools[t].name) + "\n";
        const size_t at = text.find(head);
        if (at == std::string_view::npos) {
            if (none) none->push_back(tools[t].name);
            continue;
        }
        const std::string_view its = text.substr(at + head.size());
        for (CounterGroup& g : tools[t].groups(its.substr(0, its.find("blit: ")))) {
            g.tool = t;
            out.push_back(std::move(g));
        }
    }
    return out;
}

std::string counter_markdown(const CounterReading& r, const CounterTool& tool, const std::string& program) {
    std::string md = "# " + r.group + ": " + program + "\n\n";
    if (!r.error.empty()) return md + "Not counted: " + r.error + ".\n" + (r.missing.empty() ? "" : "\nMissing here: " + [&] {
        std::string s;
        for (const std::string& m : r.missing) s += (s.empty() ? "`" : ", `") + m + "`";
        return s;
    }() + ".\n");
    md += "Counted by " + std::string(tool.name) + (r.cpu.empty() ? "" : " on " + r.cpu) + (r.seconds > 0 ? std::format(", over {:.3g} s", r.seconds) : "") + ".\n\n";
    const bool several = r.cpus.size() > 1;
    if (several) md += "Its counters are the CPUs', whatever ran on them: another program running at the same time counts too.\n\n";
    if (!r.metrics.empty()) {
        md += several ? "| Metric | Unit | Together | Mean | Least | Most |\n|---|---|---:|---:|---:|---:|\n" : "| Metric | Unit | |\n|---|---|---:|\n";
        for (const CounterValue& v : r.metrics) {
            md += "| " + cell(v.name) + " | " + cell(v.unit) + " | ";
            if (several) md += (v.adds() ? figure(v.total()) : "") + " | " + figure(v.mean()) + " | " + figure(v.least()) + " | " + figure(v.most()) + " |\n";
            else md += figure(v.total()) + " |\n";
        }
        md += "\n";
    }
    if (several && r.cpus.size() <= kCpusApart && !r.metrics.empty()) {
        md += "## Each CPU\n\n| Metric |";
        for (const std::string& c : r.cpus) md += " " + cell(c.starts_with("HWThread ") ? "CPU " + c.substr(9) : c) + " |";
        md += "\n|---|";
        for (size_t k = 0; k < r.cpus.size(); ++k) md += "---:|";
        md += "\n";
        for (const CounterValue& v : r.metrics) {
            md += "| " + cell(v.name) + (v.unit.empty() ? "" : " (" + cell(v.unit) + ")") + " |";
            for (const double x : v.each) md += " " + figure(x) + " |";
            md += "\n";
        }
        md += "\n";
    }
    if (!r.events.empty()) {
        const bool turns = std::ranges::any_of(r.events, [](const CounterValue& v) { return v.running < 99.5; });
        md += turns ? "## Events\n\n| Event | Count | Counted for |\n|---|---:|---:|\n" : "## Events\n\n| Event | Count |\n|---|---:|\n";
        for (const CounterValue& v : r.events) {
            if (std::isnan(v.total())) continue;
            md += "| `" + cell(v.name) + "` | " + counter_amount(v.total()) + (v.unit.empty() ? "" : " " + cell(v.unit)) + " |" + (turns ? std::format(" {:.0f}% |", v.running) : "") + "\n";
        }
        if (turns) md += "\nThe CPU has fewer counters than events were asked of it: they took turns, and each count is worked out from the share of the run it was counted for.\n";
        md += "\n";
    }
    if (!r.missing.empty()) {
        md += "## Missing here\n\nAsked for, and not counted by this CPU or this machine:";
        for (const std::string& m : r.missing) md += " `" + m + "`" + (&m == &r.missing.back() ? "." : ",");
        md += " What is worked out from them is left out or wrong.\n";
    }
    return md;
}

}  // namespace blit
