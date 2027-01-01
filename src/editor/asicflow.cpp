#include "asicflow.hpp"

#include <algorithm>
#include <charconv>
#include <cmath>
#include <cstdio>
#include <cstdlib>

#include "build.hpp"
#include "floorplan.hpp"
#include "fpgaresults.hpp"
#include "fsio.hpp"
#include "json.hpp"
#include "remote.hpp"
#include "shell.hpp"
#include "strutil.hpp"
#include "timingpaths.hpp"

namespace blit {

namespace {

constexpr u64 kMostText = u64{64} << 20;   // (a report or a log)
constexpr size_t kMostFirst = 256 << 10;  // (of each file read with the list)

bool word_char(char c) { return (c >= 'a' && c <= 'z') || (c >= 'A' && c <= 'Z') || (c >= '0' && c <= '9') || c == '_' || c == '$'; }
bool digit(char c) { return c >= '0' && c <= '9'; }

// Where a word is in a text, whole, from `at` on.
size_t find_word(std::string_view text, std::string_view word, size_t at = 0) {
    for (at = text.find(word, at); at != std::string_view::npos; at = text.find(word, at + 1))
        if ((at == 0 || !word_char(text[at - 1])) && (at + word.size() >= text.size() || !word_char(text[at + word.size()]))) return at;
    return at;
}

// "1.25 W": so many places, then the unit.
std::string number(double v, int places, std::string_view unit = {}, bool plus = false) {
    char b[48];
    if (plus) std::snprintf(b, sizeof b, "%+.*f", places, v);
    else std::snprintf(b, sizeof b, "%.*f", places, v);
    return b + std::string(unit);
}

// 1234567 as "1,234,567".
std::string count(double v) {
    std::string s = number(std::round(v), 0);
    for (size_t at = s.size(); at > 3 && s[at - 4] != '-';) s.insert(at -= 3, ",");
    return s;
}

}  // namespace

// ---------------------------------------------------------------- a run's files

FlowFiles::FlowFiles(std::string dir, bool (*first)(std::string_view path)) : dir_(std::move(dir)) {
    if (!is_remote(dir_)) {
        files_ = files_written_here(dir_, 0, [](std::string_view) { return true; });
    } else {
        std::string out;
        if (fs_run(dir_, files_written_command(-1, {"*"}), &out, 30'000)) files_ = sim_find_read(out, -1);
        // (Those its reader reads of every stage, all in one answer: each after a line with its length and its name.)
        std::string names;
        for (const SimDump& f : files_)
            if (first(f.path)) names += " " + sh_quote(f.path);
        out.clear();
        const std::string most = std::to_string(kMostFirst);
        if (!names.empty() &&
            fs_run(dir_, "sh -c " + sh_quote("for f in" + names + "; do n=$(head -c " + most + " \"$f\" | wc -c); printf '%s %s\\n' $n \"$f\"; head -c " + most + " \"$f\"; done"), &out, 60'000)) {
            for (size_t at = 0; at < out.size();) {
                const size_t nl = out.find('\n', at);
                if (nl == std::string::npos) break;
                size_t n = 0;
                const auto [p, ec] = std::from_chars(out.data() + at, out.data() + nl, n);
                if (ec != std::errc() || p == out.data() + nl || nl + 1 + n > out.size()) break;
                read_[std::string(p + 1, static_cast<size_t>(out.data() + nl - p - 1))] = out.substr(nl + 1, n);
                at = nl + 1 + n;
            }
        }
    }
    std::ranges::sort(files_, {}, &SimDump::path);
}

i64 FlowFiles::when(std::string_view path) const {
    const auto it = std::ranges::lower_bound(files_, path, {}, [](const SimDump& f) { return std::string_view(f.path); });
    return it != files_.end() && it->path == path ? it->when : -1;
}

std::string FlowFiles::text(std::string_view path) const {
    if (const auto it = read_.find(path); it != read_.end()) return it->second;
    std::string out;
    if (has(path)) fs_read(whole(path), &out, kMostText);
    return out;
}

// ---------------------------------------------------------------- the programs

const std::vector<AsicFlow>& asic_flows() {
    static const std::vector<AsicFlow> all = {librelane_flow(), orfs_flow(), siliconcompiler_flow()};
    return all;
}

std::string asic_flow_names() {
    std::string out;
    for (size_t i = 0; i < asic_flows().size(); ++i) out += (i == 0 ? "" : i + 1 == asic_flows().size() ? " or " : ", ") + std::string(asic_flows()[i].name);
    return out;
}

std::string_view asic_flow_tool(std::string_view cmd) {
    const std::vector<std::string> words = sh_words(cmd);
    for (const AsicFlow& f : asic_flows())
        if (f.runs(words)) return f.name;
    return {};
}

bool find_asic(const std::string& root, const std::vector<FsEntry>& files, std::vector<BuildTask>& out) {
    const size_t had = out.size();
    for (const AsicFlow& f : asic_flows()) f.tasks(root, files, &out);
    if (had == 0 && !out.empty()) out.front().def = true;  // (nothing else builds the folder: the Run button's is the whole flow)
    return out.size() > had;
}

BuildTask& flow_task(std::string_view system, std::string name, std::string cmd, const std::string& missing, std::vector<BuildTask>* out) {
    BuildTask t;
    t.system = system, t.name = std::move(name), t.cmd = std::move(cmd), t.missing = missing;
    t.lasting = true, t.kind = "synthesis";
    out->push_back(std::move(t));
    return out->back();
}

namespace {

// (as find's -name has it, for ? and one *)
bool is_like(std::string_view name, std::string_view m) {
    const size_t star = m.find('*');
    const std::string_view head = m.substr(0, star), tail = star == std::string_view::npos ? std::string_view() : m.substr(star + 1);
    if (star == std::string_view::npos ? name.size() != m.size() : name.size() < head.size() + tail.size()) return false;
    for (size_t i = 0; i < head.size(); ++i)
        if (head[i] != '?' && head[i] != name[i]) return false;
    return name.ends_with(tail);
}

// (Every program's marks: files_written_here takes a function that knows nothing of what is asked.)
bool is_mark(std::string_view name) {
    return std::ranges::any_of(asic_flows(), [&](const AsicFlow& f) { return std::ranges::any_of(f.marks, [&](std::string_view m) { return is_like(name, m); }); });
}

const AsicFlow* flow_of(const FlowRun& r) {
    const auto it = std::ranges::find(asic_flows(), r.flow, &AsicFlow::name);
    return it == asic_flows().end() ? nullptr : &*it;
}

}  // namespace

bool asic_config_name(const AsicFlow& f, std::string_view name) {
    return std::ranges::any_of(f.config, [&](std::string_view m) { return is_like(name, m); });
}

std::vector<FlowPlace> asic_runs(const std::string& root) {
    std::vector<SimDump> found;
    if (is_remote(root)) {
        std::string out;
        std::vector<std::string_view> marks;
        for (const AsicFlow& f : asic_flows()) marks.insert(marks.end(), f.marks.begin(), f.marks.end());
        if (fs_run(root, files_written_command(-1, marks), &out, 20'000)) found = sim_find_read(out, -1);
    } else {
        found = files_written_here(root, 0, is_mark);
    }
    return asic_runs_in(root, found);
}

std::vector<FlowPlace> asic_runs_in(const std::string& root, const std::vector<SimDump>& found) {
    std::vector<FlowPlace> out;
    for (const SimDump& f : found) {  // (the newest first: each run's first is its newest)
        if (!is_mark(path_base(f.path))) continue;
        FlowPlace p = asic_run_of(root + "/" + f.path);
        p.when = f.when;
        if (p.flow >= 0 && std::ranges::find(out, p) == out.end()) out.push_back(std::move(p));
    }
    return out;
}

FlowPlace asic_run_of(const std::string& file) {
    FlowPlace p;
    for (size_t i = 0; i < asic_flows().size(); ++i)
        if (asic_flows()[i].run_of(file, &p.dir, &p.id)) return p.flow = static_cast<int>(i), p;
    return {};
}

FlowRun asic_run_read(const FlowPlace& place, const std::string& root) {
    FlowRun r;
    if (place.flow < 0 || static_cast<size_t>(place.flow) >= asic_flows().size()) return r;
    const AsicFlow& f = asic_flows()[static_cast<size_t>(place.flow)];
    if (fs_kind(place.dir + "/" + std::string(f.proof)) == 0) return r;  // (a folder named as a run's are, and none)
    r.flow = f.name, r.id = place.id, r.dir = place.dir, r.root = root, r.when = place.when;
    f.read(FlowFiles(place.dir, f.first), &r);
    for (const FlowStage& s : r.stages) {
        r.failed = r.failed || s.state == FlowState::kFailed;
        for (const auto& [name, v] : s.metrics) r.metrics[name] = v;
    }
    return r;
}

int FlowRun::failed_stage() const {
    // (the last: what a run was stopped by comes after what it carried on from, unless its cause names the stage)
    for (size_t i = stages.size(); i-- > 0;)
        if (stages[i].state == FlowState::kFailed) return static_cast<int>(i);
    return -1;
}

// ---------------------------------------------------------------- what was measured

std::string flow_json(std::string text) {
    for (const std::string_view word : {"-Infinity", "Infinity", "NaN"})
        for (size_t at = find_word(text, word); at != std::string::npos; at = find_word(text, word, at + 4)) text.replace(at, word.size(), "null");
    return text;
}

void flow_metrics(std::string_view text, bool stage, FlowMetrics* out) {
    json::Doc doc;
    if (!doc.parse(flow_json(std::string(text)))) return;
    for (const json::Value v : doc.root()) {
        if (!v.is_number()) continue;
        std::string_view k = v.key();
        if (const size_t at = k.find("__"); stage && at != std::string_view::npos) k.remove_prefix(at + 2);
        if (std::abs(v.number()) < 1e20) (*out)[std::string(k)] = v.number();  // (more: OpenSTA's slack of a design with no paths)
    }
}

namespace {

enum class Unit : u8 { kCount, kShare, kSlack, kLength, kPower };

struct Measure {
    std::string_view metric;
    Unit unit;
    std::string_view words;  // (a count's: of one, the s goes)
    bool wrong = false;      // any is
    bool nothing = false;    // none is worth saying
};

// What is said of a stage, in this order.
constexpr Measure kMeasures[] = {
    {"design__instance__count", Unit::kCount, "cells"},
    {"design__instance__utilization", Unit::kShare, "used"},
    {"timing__setup__ws", Unit::kSlack, "setup"},
    {"timing__hold__ws", Unit::kSlack, "hold"},
    {"power__total", Unit::kPower, ""},
    {"route__wirelength", Unit::kLength, "of wire"},
    {"route__drc_errors", Unit::kCount, "routing errors", true, true},
    {"design__lint_error__count", Unit::kCount, "lint errors", true},
    {"design__lint_warning__count", Unit::kCount, "lint warnings"},
    {"design__lint_timing_construct__count", Unit::kCount, "delays in the sources", true},
    {"synthesis__check_error__count", Unit::kCount, "check errors", true},
    {"design__instance_unmapped__count", Unit::kCount, "unmapped cells", true},
    {"design__violations", Unit::kCount, "placement errors", true},
    {"design__power_grid_violation__count", Unit::kCount, "power grid errors", true},
    {"design__critical_disconnected_pin__count", Unit::kCount, "disconnected pins", true},
    {"route__antenna_violation__count", Unit::kCount, "antenna violations", true},
    {"design__max_slew_violation__count", Unit::kCount, "slew violations", true},
    {"design__max_cap_violation__count", Unit::kCount, "capacitance violations", true},
    {"timing__drv__max_slew", Unit::kCount, "slew violations", true},
    {"timing__drv__max_cap", Unit::kCount, "capacitance violations", true},
    {"magic__drc_error__count", Unit::kCount, "DRC errors", true, true},
    {"klayout__drc_error__count", Unit::kCount, "DRC errors", true, true},
    {"magic__illegal_overlap__count", Unit::kCount, "illegal overlaps", true},
    {"design__xor_difference__count", Unit::kCount, "layout differences", true, true},
    {"design__lvs_error__count", Unit::kCount, "LVS errors", true, true},
    {"design__luts", Unit::kCount, "LUTs"},
    {"design__registers", Unit::kCount, "registers"},
    {"run__errors", Unit::kCount, "errors", true},
    {"run__warnings", Unit::kCount, "warnings"},
};
constexpr size_t kMostWords = 4;

}  // namespace

static bool measures_bad(const FlowStage& s, const Measure& m) {
    const auto it = s.metrics.find(m.metric);
    return it != s.metrics.end() && (m.unit == Unit::kSlack ? it->second < 0 : m.wrong && it->second > 0);
}

std::string flow_stage_words(const FlowStage& s, double to_ns) {
    std::string out;
    size_t n = 0;
    size_t bad = static_cast<size_t>(std::ranges::count_if(kMeasures, [&](const Measure& m) { return measures_bad(s, m); }));
    for (const Measure& m : kMeasures) {
        const auto it = s.metrics.find(m.metric);
        if (it == s.metrics.end()) continue;
        // (Room is kept for what is wrong.)
        if (measures_bad(s, m)) --bad;
        else if (n + bad >= kMostWords) continue;
        const double v = it->second;
        std::string one;
        if (m.unit == Unit::kCount) {
            if (v == 0 && !m.nothing) continue;
            std::string_view what = m.words;
            one = (v == 0 ? "no" : count(v)) + " ";
            if (v == 1 && what.ends_with('s')) what.remove_suffix(1);
            one += what;
        } else if (m.unit == Unit::kShare) {
            one = number(v * 100, 0, "% ") + std::string(m.words);
        } else if (m.unit == Unit::kSlack) {
            one = std::string(m.words) + " " + number(v * to_ns, 3, " ns", true);
        } else if (m.unit == Unit::kLength) {
            one = (v >= 1000 ? number(v / 1000, 1, " mm ") : number(v, 0, " \xC2\xB5m ")) + std::string(m.words);
        } else {
            one = v >= 1 ? number(v, 2, " W") : v >= 1e-3 ? number(v * 1e3, 2, " mW") : number(v * 1e6, 1, " \xC2\xB5W");
        }
        out += (n++ ? " \xC2\xB7 " : "") + one;
    }
    return n ? out : s.said;
}

bool flow_stage_bad(const FlowStage& s) {
    return std::ranges::any_of(kMeasures, [&](const Measure& m) { return measures_bad(s, m); });
}

std::string flow_seconds(double s) {
    if (s < 0) return {};
    if (s < 60) return number(s, s < 9.95 ? 1 : 0, " s");
    const i64 all = std::llround(s);
    if (all < 3600) return std::to_string(all / 60) + " min " + std::to_string(all % 60) + " s";
    return std::to_string(all / 3600) + " h " + std::to_string(all / 60 % 60) + " min";
}

std::string flow_run_words(const FlowRun& r) {
    if (r.failed) {
        const int at = r.failed_stage();
        const FlowStage& s = r.stages[static_cast<size_t>(at)];
        return "failed at " + s.number + " " + s.name + (r.cause.text.empty() ? "" : ": " + r.cause.text);
    }
    if (!r.over)  // (the last that runs, else the last that was over: one skipped can be so before the flow comes to it)
        for (const bool open : {true, false})
            for (size_t i = r.stages.size(); i-- > 0;)
                if (const FlowStage& s = r.stages[i]; open ? s.state == FlowState::kOpen : s.state != FlowState::kNotRun && s.said != "skipped") return "at " + s.number + " " + s.name;
    double all = 0;
    for (const FlowStage& s : r.stages) all += std::max(0.0, s.seconds);
    return "done" + (all > 0 ? " in " + flow_seconds(all) : std::string());
}

std::string flow_design(const FlowRun& r, int stage) {
    // (DEF before OpenROAD's own database, which it takes OpenROAD to read)
    std::string odb;
    for (size_t i = stage >= 0 ? static_cast<size_t>(stage) + 1 : r.stages.size(); i-- > 0;) {
        const std::string& d = r.stages[i].design;
        if (d.empty()) continue;
        if (!d.ends_with(".odb")) return d;
        if (odb.empty()) odb = d;
    }
    if (stage < 0) return odb;
    const std::string last = flow_design(r);
    return odb.empty() || !last.ends_with(".odb") ? last : odb;
}

// "inputs/mac.v:9.29-9.32" as the source's own ("/p/mac.v:12.29").
static void hop_place(const FlowRun& r, const FlowStage& s, const AsicFlow& f, TimingHop* h) {
    const size_t colon = h->source.find(':');
    if (colon == std::string::npos) return;
    std::string file = h->source.substr(0, colon);
    u32 line = 0;
    const char* const end = h->source.data() + h->source.size();
    const auto [p, ec] = std::from_chars(h->source.data() + colon + 1, end, line);
    if (ec != std::errc() || !f.place(r, s, &file, &line)) return;
    const std::string_view rest(p, static_cast<size_t>(end - p));  // (its columns, less the line it ends on)
    h->source = file + ":" + std::to_string(line) + std::string(rest.substr(0, rest.find('-')));
}

std::vector<TimingPath> flow_paths(const FlowRun& r, int stage) {
    for (size_t i = r.stages.size(); i-- > 0;) {
        if (stage >= 0 && static_cast<int>(i) != stage) continue;
        std::vector<TimingPath> out;
        std::vector<std::string> read;
        for (const FlowTiming& t : r.stages[i].timing) {
            // (One report may have both setup's paths and hold's; one that is in two rows, for its two corners, is read for each.)
            std::string text;
            const bool both = !std::ranges::any_of(r.stages[i].timing, [&](const FlowTiming& o) { return o.setup != t.setup; });
            if (!fs_read(t.file, &text, kMostText)) continue;
            for (TimingPath& p : timing_paths(text)) {
                if (!both && p.setup != t.setup) continue;
                if (!t.corner.empty()) p.group += (p.group.empty() ? "" : " \xC2\xB7 ") + t.corner;
                for (double* v : {&p.slack, &p.requirement, &p.delay, &p.logic, &p.route}) *v *= r.to_ns;
                for (TimingHop& h : p.hops) h.incr *= r.to_ns, h.at *= r.to_ns;
                if (const AsicFlow* f = flow_of(r); f && f->place)
                    for (TimingHop& h : p.hops) hop_place(r, r.stages[i], *f, &h);
                out.push_back(std::move(p));
            }
        }
        if (out.empty()) continue;
        std::ranges::stable_sort(out, timing_before);
        // (Which signals its cells are of, by the layout that was timed: the stage's, or the last before it.)
        std::string design, text, why;
        for (size_t s = i + 1; s-- > 0 && design.empty();)
            if (!r.stages[s].design.ends_with(".odb")) design = r.stages[s].design;
        Floorplan plan;
        const bool there = !design.empty() && fs_read(design, &text, u64{256} << 20) && floorplan_read(text, &plan, &why);
        flow_signals(there ? &plan : nullptr, &out);
        return out;
    }
    return {};
}

void flow_signals(const Floorplan* plan, std::vector<TimingPath>* paths) {
    const auto signal = [&](const std::string& pin) -> std::string {
        const std::string cell = timing_cell(pin);
        // (yosys's name for a register: the signal, $_, and the kind of flip-flop)
        if (const size_t at = cell.find("$_"); at != std::string::npos && at > 0) return cell.substr(0, at);
        if (!plan) return {};
        const auto it = plan->by_name.find(cell);
        return it == plan->by_name.end() ? std::string() : floorplan_signal(*plan, it->second);
    };
    for (TimingPath& p : *paths) {
        p.from_signal = signal(p.from), p.to_signal = signal(p.to);
        for (TimingHop& h : p.hops)
            if (!h.net) h.signal = signal(h.name);
    }
}

void flow_results(const FlowRun& r, FpgaResults* out) {
    out->tool = r.flow, out->device = r.process, out->when = r.when;
    const auto get = [&](std::string_view name, double* v, double by = 1) {
        const auto it = r.metrics.find(name);
        return it != r.metrics.end() && (*v = it->second * by, true);
    };
    out->wns = out->tns = out->whs = out->ths = std::nan("");  // (those the run does not say stay unknown)
    const bool setup = get("timing__setup__ws", &out->wns, r.to_ns), hold = get("timing__hold__ws", &out->whs, r.to_ns);
    out->timing = setup || hold;
    (void)get("timing__setup__tns", &out->tns, r.to_ns), (void)get("timing__hold__tns", &out->ths, r.to_ns);
    if (double n = 0; get("timing__setup_vio__count", &n) || get("timing__drv__setup_violation_count", &n)) out->failing = static_cast<u32>(n);
    out->use.clear();
    const auto use = [&](const char* name, std::string_view metric) {
        if (double v = 0; get(metric, &v)) out->use.push_back({name, "", std::round(v), 0});
    };
    if (r.fpga) {
        for (const FlowStage& s : r.stages) {
            std::vector<std::string> said = s.reports;
            if (s.state != FlowState::kNotRun && !s.log.empty()) said.push_back(s.log);
            for (const std::string& f : said)
                if (std::string text; fs_read(f, &text, kMostText)) (void)fpga_results_take(f.starts_with(r.dir + "/") ? f.substr(r.dir.size() + 1) : f, text, out);
        }
        out->tool = r.flow, out->device = r.process;
        if (!out->clocks.empty()) out->timing = false;  // (each clock's own, rather than the worst of them)
        for (const auto& [name, metric] : std::initializer_list<std::pair<const char*, const char*>>{{"LUTs", "design__luts"}, {"Registers", "design__registers"}, {"BRAMs", "design__brams"}, {"DSPs", "design__dsps"}})
            if (double v = 0; out->use_rank == 0 && get(metric, &v) && v > 0) out->use.push_back({name, fpga_use_kind(name), v, 0});
        return;
    }
    use("Cells", "design__instance__count__stdcell"), use("Macros", "design__instance__count__macros");
    use("Cell area (\xC2\xB5m\xC2\xB2)", "design__instance__area__stdcell"), use("Core area (\xC2\xB5m\xC2\xB2)", "design__core__area");
    out->power = get("power__total", &out->watts);
    if (out->power) {
        double inside = 0, switching = 0;
        (void)get("power__internal__total", &inside), (void)get("power__switching__total", &switching), (void)get("power__leakage__total", &out->device_static);
        out->dynamic = inside + switching;
    }
    for (const Measure& m : kMeasures)
        if (double v = 0; m.nothing && get(m.metric, &v)) {
            out->has_drc = true;
            if (v > 0) out->drc.push_back({std::string(m.metric.substr(0, m.metric.find("__"))), "Error", std::string(m.words), static_cast<u32>(v)});
        }
}

// ---------------------------------------------------------------- where a file is, and a failure's cause

std::string flow_file(const FlowRun& r, std::string_view named) {
    if (named.empty()) return {};
    std::string host, there;
    const std::string at = split_remote(r.dir, &host, &there) ? r.dir.substr(0, r.dir.size() - there.size()) : std::string();  // ("ssh://host", else "")
    if (named.front() == '/' && fs_kind(at + std::string(named)) == 1) return at + std::string(named);
    std::vector<std::string> roots = {r.root, r.config.empty() ? std::string() : parent_of(r.config), r.dir};
    if (at.empty())
        for (const char* v : {"PDK_ROOT", "FLOW_HOME"})
            if (const char* e = std::getenv(v); e && *e) roots.emplace_back(e);
    // (as much of its end as is there: /work/rtl/mac.v is rtl/mac.v)
    while (named.starts_with("./")) named.remove_prefix(2);
    while (named.starts_with('/')) named.remove_prefix(1);
    for (std::string_view end = named; !end.empty();) {
        for (const std::string& root : roots)
            if (!root.empty() && fs_kind(root + "/" + std::string(end)) == 1) return root + "/" + std::string(end);
        const size_t slash = end.find('/');
        if (slash == std::string_view::npos) break;
        end.remove_prefix(slash + 1);
    }
    return {};
}

namespace {

// "F:12:3: rest" or "F:12: rest", at a line's start.
bool placed(std::string_view s, FlowError* out, std::string_view* rest) {
    for (size_t c = s.find(':'); c != std::string_view::npos; c = s.find(':', c + 1)) {
        size_t i = c + 1;
        u32 line = 0, col = 0;
        const auto num = [&](u32* v) {
            const auto [p, ec] = std::from_chars(s.data() + i, s.data() + s.size(), *v);
            if (ec != std::errc()) return false;
            i = static_cast<size_t>(p - s.data());
            return i < s.size() && s[i] == ':' && (++i, true);
        };
        if (c == 0 || !num(&line)) continue;
        (void)num(&col);
        out->file = s.substr(0, c), out->line = line, out->col = col;
        *rest = str_trim(s.substr(i));
        return true;
    }
    return false;
}

bool take(std::string_view* s, std::string_view head) { return s->starts_with(head) && (s->remove_prefix(head.size()), true); }

// "FILE line 12, rest", as OpenSTA says it of a constraint.
void sta_place(std::string_view s, FlowError* out) {
    const size_t at = s.find(" line "), comma = at == std::string_view::npos ? at : s.find(", ", at);
    if (comma == std::string_view::npos || s.substr(0, at).find(' ') != std::string_view::npos) return;
    u32 line = 0;
    const auto [p, ec] = std::from_chars(s.data() + at + 6, s.data() + comma, line);
    if (ec != std::errc() || p != s.data() + comma) return;
    out->file = s.substr(0, at), out->line = line;
    out->text = s.substr(comma + 2);
}

bool line_error(std::string_view line, FlowError* out) {
    const std::string_view s = str_trim(line);
    std::string_view rest = s;
    // Verilator's: "%Error: mac.v:3:36: ...", "%Error-PINNOTFOUND: mac.v:3:36: ..."
    if (take(&rest, "%Error")) {
        const size_t colon = rest.find(": ");
        if (colon == std::string_view::npos) return false;
        if (rest.front() == '-') out->code = rest.substr(1, colon - 1);
        rest = str_trim(rest.substr(colon + 2));
        std::string_view said;
        out->text = placed(rest, out, &said) ? said : rest;
        return true;
    }
    // OpenROAD's: "[ERROR GPL-0301] ..."; KLayout's scripts' and others' "[ERROR] ..."
    if (take(&rest, "[ERROR")) {
        const size_t end = rest.find(']');
        if (end == std::string_view::npos) return false;
        out->code = str_trim(rest.substr(0, end));
        out->text = str_trim(rest.substr(end + 1));
        sta_place(std::string(out->text), out);
        return true;
    }
    // Tcl's and OpenSTA's: "Error: ...", yosys's "ERROR: ..."
    if (take(&rest, "ERROR: ") || take(&rest, "Error: ")) {
        out->text = str_trim(rest);
        sta_place(std::string(out->text), out);
        return true;
    }
    // "mac.v:3: ERROR: ...", "mac.v:3:5: error: ..."
    FlowError at;
    if ((s.find("ERROR: ") != std::string_view::npos || s.find("error: ") != std::string_view::npos) && placed(s, &at, &rest) &&
        (take(&rest, "ERROR: ") || take(&rest, "error: ") || take(&rest, "fatal error: "))) {
        at.text = rest;
        *out = std::move(at);
        return true;
    }
    return false;
}

}  // namespace

bool flow_log_error(std::string_view log, FlowError* out) {
    u32 n = 0;
    bool traced = false, last = false;
    FlowError trace;
    for (size_t at = 0; at < log.size();) {
        const size_t nl = std::min(log.find('\n', at), log.size());
        std::string_view line = log.substr(at, nl - at);
        at = nl + 1, ++n;
        if (line.ends_with('\r')) line.remove_suffix(1);
        FlowError e;
        if (line_error(line, &e)) return e.log_line = n, *out = std::move(e), true;
        // A Python script's: what it raised, where the innermost of its files was.
        if (line.starts_with("Traceback (")) traced = last = true, trace = {};
        else if (last && line.starts_with("  File \"")) {
            const std::string_view s = line.substr(8);
            const size_t q = s.find("\", line ");
            if (q == std::string_view::npos) continue;
            trace.file = s.substr(0, q);
            (void)std::from_chars(s.data() + q + 8, s.data() + s.size(), trace.line);
        } else if (last && !line.empty() && line.front() != ' ') {
            trace.text = line, trace.log_line = n;
            last = false;
        }
    }
    if (!traced || trace.text.empty()) return false;
    *out = std::move(trace);
    return true;
}

namespace {

// A tool's error that a setting of the flow's is about: the settings, the likeliest first.
struct About {
    std::string_view code;
    std::vector<std::string_view> settings;
};
const std::vector<About>& abouts() {
    static const std::vector<std::string_view> kSize = {"FP_CORE_UTIL", "CORE_UTILIZATION", "DIE_AREA", "CORE_AREA", "set_density", "set_diearea_rectangle", "set_corearea_rectangle", "set_diearea", "set_corearea"};
    static const std::vector<About> all = {
        {"GPL-0301", kSize},                                                                              // more cells than the core holds
        {"GPL-0302", {"PL_TARGET_DENSITY_PCT", "PL_TARGET_DENSITY", "PLACE_DENSITY", "PLACE_DENSITY_LB_ADDON"}},  // the density asked for is too low
        {"IFP-", kSize},                                                                                  // the core's size and its rows
        {"DPL-0036", {"PL_TARGET_DENSITY_PCT", "PLACE_DENSITY", "FP_CORE_UTIL", "CORE_UTILIZATION", "DIE_AREA"}},  // no room to put a cell in a row
        {"PPL-0024", kSize},                                                                              // more pins than the edges hold
        {"PDN-", {"PDN_VPITCH", "FP_PDN_VPITCH", "PDN_CFG", "FP_PDN_CFG", "PDN_TCL", "FP_CORE_UTIL", "CORE_UTILIZATION", "DIE_AREA", "CORE_AREA"}},
        {"MPL-", {"MACROS", "MACRO_PLACEMENT_CFG", "MACRO_PLACEMENT_TCL", "MACRO_PLACE_HALO", "FP_CORE_UTIL", "CORE_UTILIZATION", "DIE_AREA"}},
    };
    return all;
}
// The global router's "congestion too high".
constexpr std::string_view kNoRoom[] = {"GRT-0116", "GRT-0118", "GRT-0119", "GRT-0232"};

// A setting's line in the settings' file (0: not there), leaving out what is commented.
u32 setting_line(std::string_view text, std::string_view name) {
    u32 n = 0;
    for (size_t at = 0; at < text.size();) {
        const size_t nl = std::min(text.find('\n', at), text.size());
        const std::string_view line = text.substr(at, nl - at);
        at = nl + 1, ++n;
        const size_t w = find_word(line, name);
        if (w != std::string_view::npos && line.substr(0, w).find('#') == std::string_view::npos && !str_trim(line).starts_with("//")) return n;
    }
    return 0;
}

// yosys's "Module `\mult9' referenced in module `\mac' in cell `\u_mult' is
// not part of the design": the line that makes the instance.
bool instance_line(const FlowRun& r, std::string_view text, FlowCause* c) {
    std::string_view names[3];
    size_t n = 0;
    for (size_t at = text.find("`\\"); at != std::string_view::npos && n < 3; at = text.find("`\\", at + 1)) {
        const size_t end = text.find('\'', at);
        if (end == std::string_view::npos) break;
        names[n++] = text.substr(at + 2, end - at - 2);
    }
    if (n < 3 || text.find("not part of the design") == std::string_view::npos) return false;
    for (const std::string& s : r.sources) {
        const std::string file = flow_file(r, s);
        std::string src;
        if (file.empty() || !fs_read(file, &src, kMostText)) continue;
        for (size_t m = find_word(src, names[0]); m != std::string::npos; m = find_word(src, names[0], m + 1)) {
            const size_t end = src.find(';', m), cell = find_word(src, names[2], m);
            if (cell == std::string::npos || cell > end) continue;
            c->show = FlowShow::kFile, c->file = file;
            c->line = static_cast<u32>(std::count(src.begin(), src.begin() + static_cast<std::ptrdiff_t>(m), '\n')) + 1;
            const size_t line = src.rfind('\n', m);
            c->col = static_cast<u32>(m - (line == std::string::npos ? 0 : line + 1)) + 1;
            return true;
        }
    }
    return false;
}

}  // namespace

FlowCause flow_cause(const FlowRun& r, int stage, std::string_view log) {
    FlowCause c;
    c.stage = stage;
    const FlowStage& s = r.stages[static_cast<size_t>(stage)];
    FlowError e;
    if (!flow_log_error(log, &e)) {
        c.show = s.log.empty() ? FlowShow::kNothing : FlowShow::kFile;
        c.file = s.log;
        c.line = static_cast<u32>(std::ranges::count(str_trim(log), '\n')) + (log.empty() ? 0 : 1);
        c.text = "it stopped without an error in its log";
        return c;
    }
    c.text = e.text;
    if (std::ranges::find(kNoRoom, e.code) != std::end(kNoRoom) && !s.design.empty() && !(s.congestion.empty() && s.guides.empty())) return c.show = FlowShow::kCongestion, c;
    if (const AsicFlow* f = flow_of(r); f && f->place && f->place(r, s, &e.file, &e.line)) return c.show = FlowShow::kFile, c.file = e.file, c.line = e.line, c;
    if (!e.file.empty())
        if (c.file = flow_file(r, e.file); !c.file.empty()) return c.show = FlowShow::kFile, c.line = e.line, c.col = e.col, c;
    if (instance_line(r, e.text, &c)) return c;
    if (std::string config; !r.config.empty() && fs_read(r.config, &config, 1u << 20)) {
        std::vector<std::string_view> names;
        // (A setting it names itself: capitals and a _ .)
        for (size_t i = 0; i < e.text.size();) {
            size_t end = i;
            while (end < e.text.size() && word_char(e.text[end])) ++end;
            const std::string_view w = std::string_view(e.text).substr(i, end - i);
            if (w.size() > 4 && w.find('_') != std::string_view::npos && std::ranges::none_of(w, [](char ch) { return ch >= 'a' && ch <= 'z'; }) && !digit(w[0])) names.push_back(w);
            i = std::max(end, i + 1);
        }
        for (const About& a : abouts())
            if (e.code.starts_with(a.code)) names.insert(names.end(), a.settings.begin(), a.settings.end());
        for (const std::string_view name : names)
            if (const u32 line = setting_line(config, name)) return c.show = FlowShow::kFile, c.file = r.config, c.line = line, c;
    }
    c.show = FlowShow::kFile, c.file = s.log, c.line = e.log_line;
    return c;
}

// ---------------------------------------------------------------- a layout, and what is beside it

void flow_beside(const std::string& design, FloorplanBeside* out) {
    const FlowPlace place = asic_run_of(design);
    if (place.flow < 0) return;
    const FlowRun r = asic_run_read(place, parent_of(place.dir));
    if (r.empty()) return;
    out->tool = r.flow, out->process = r.process;
    for (const std::string& lef : r.lefs)
        if (std::string text; fs_read(flow_file(r, lef), &text, kMostText)) floorplan_lef_read(text, out);
    // (the router's plan as it was when the layout was written: its own stage's, or the last before it)
    size_t at = 0;
    while (at < r.stages.size() && r.stages[at].design != design) ++at;
    if (at == r.stages.size()) return;
    for (size_t i = at + 1; i-- > 0;) {
        const FlowStage& s = r.stages[i];
        if (s.guides.empty() && s.congestion.empty()) continue;
        if (!s.guides.empty()) fs_read(s.guides, &out->guides, kMostText);
        if (!s.congestion.empty()) fs_read(s.congestion, &out->congestion, kMostText);
        break;
    }
}

bool flow_source(const std::string& design, std::string* file, u32* line) {
    const FlowPlace place = asic_run_of(design);
    if (place.flow < 0) return false;
    const FlowRun r = asic_run_read(place, parent_of(place.dir));
    const AsicFlow* f = flow_of(r);
    const auto s = std::ranges::find(r.stages, design, &FlowStage::design);
    return f && f->place && s != r.stages.end() && f->place(r, *s, file, line);
}

std::string odb_to_def_command(std::string_view odb) {
    // (What it says goes to the errors, so that what is printed is the layout alone.)
    return "sh -c " + sh_quote("o=; for p in \"$OPENROAD_EXE\" openroad \"$FLOW_HOME/../tools/install/OpenROAD/bin/openroad\"; do "
           "[ -n \"$p\" ] && command -v \"$p\" >/dev/null 2>&1 && { o=$p; break; }; done; "
           "[ -n \"$o\" ] || { echo 'openroad: not found'; exit 127; }; "
           "d=$(mktemp -d) || exit 1; BLIT_ODB=" + sh_quote(odb) + " BLIT_DEF=$d/layout.def; export BLIT_ODB BLIT_DEF; "
           "printf 'read_db $::env(BLIT_ODB)\\nwrite_def $::env(BLIT_DEF)\\nexit\\n' > \"$d/layout.tcl\"; "
           "\"$o\" -exit -no_splash \"$d/layout.tcl\" >\"$d/said\" 2>&1; "
           "if [ -s \"$d/layout.def\" ]; then cat \"$d/layout.def\"; r=0; else tail -n 3 \"$d/said\"; r=1; fi; rm -rf \"$d\"; exit $r");
}

}  // namespace blit
