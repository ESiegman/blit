// SiliconCompiler's runs (asicflow.hpp), of a chip or of an FPGA: a flow is a
// graph of steps a Python script puts together, each run by the tool it
// names. A run is a folder, BUILD/DESIGN/JOB, with job.log, the manifest
// (DESIGN.pkg.json: every setting, the graph, and what each step came to) and
// a folder a step, STEP/INDEX (an index for each of several tries at once):
// its log (STEP.log, and sc_STEP_INDEX.log with SiliconCompiler's own words
// around it), inputs/, outputs/ (its own manifest among them, written as it
// ends) and reports/. The run's manifest is written as it begins and as it
// ends: between the two, the steps' own say how far it is.
#include <algorithm>
#include <array>
#include <charconv>
#include <cmath>
#include <map>
#include <memory>
#include <mutex>
#include <optional>
#include <set>

#include "asicflow.hpp"
#include "build.hpp"
#include "engine.hpp"
#include "fpgaresults.hpp"
#include "fsio.hpp"
#include "json.hpp"
#include "missing.hpp"
#include "remote.hpp"
#include "shell.hpp"
#include "strutil.hpp"

namespace blit {

namespace {

constexpr u64 kMostScript = 1u << 20;

bool number(std::string_view s) { return !s.empty() && s.size() < 5 && std::ranges::all_of(s, [](char c) { return c >= '0' && c <= '9'; }); }

// ---------------------------------------------------------------- a run

// JOB/job.log, or a file of a step's: JOB/STEP/INDEX/sc_STEP_INDEX.log, or
// anything in its outputs/ or reports/.
bool run_of(std::string_view path, std::string* dir, std::string* id) {
    const std::vector<std::string_view> parts = str_split(path, '/');
    const auto take = [&](size_t job) {
        *dir = path.substr(0, static_cast<size_t>(parts[job].data() - path.data()) + parts[job].size());
        *id = parts[job];
        return !id->empty();
    };
    if (parts.size() < 3) return false;
    if (parts.back() == "job.log") return take(parts.size() - 2);
    for (size_t i = parts.size() - 1; i-- > 2;) {
        if (!number(parts[i])) continue;
        const std::string_view next = parts[i + 1];
        if (next == "outputs" || next == "reports" || (i + 2 == parts.size() && next.starts_with("sc_") && next.ends_with("_" + std::string(parts[i]) + ".log"))) return take(i - 2);
    }
    return false;
}

bool first(std::string_view path) { return path.ends_with("/reports/metrics.json"); }

// A parameter's value: set for the whole run ("*", "global" before 0.3), for one step, or as it comes ("default").
json::Value value_of(json::Value param, std::string_view step = {}, std::string_view index = {}) {
    const json::Value node = param["node"];
    if (!step.empty()) {
        const json::Value at = node[step];
        for (const std::string_view i : {index, std::string_view("*"), std::string_view("global")})
            if (const json::Value v = at[i]["value"]) return v;
    }
    for (const std::string_view k : {"*", "global", "default"})
        if (const json::Value v = node[k][k]["value"]) return v;
    return {};
}

struct Node {
    std::string step, index, tool;
    std::vector<std::pair<std::string, std::string>> from;
    std::string name() const { return step + "/" + index; }
    std::string dir() const { return step + "/" + index + "/"; }
};

// The graph's steps in an order they can run in, those that can run at once as the graph lists them.
std::vector<Node> nodes_of(json::Value root) {
    const json::Value flow = root["flowgraph"][value_of(root["option"]["flow"]).str()];
    std::vector<Node> all, out;
    for (const json::Value step : flow) {
        if (step.key() == "default" || step.key() == "__meta__" || !step.is_object()) continue;
        for (const json::Value index : step) {
            if (!number(index.key())) continue;
            Node n;
            n.step = step.key(), n.index = index.key();
            n.tool = value_of(index["tool"]).str();
            for (const json::Value in : value_of(index["input"])) n.from.emplace_back(in.at(0).str(), in.at(1).str());
            all.push_back(std::move(n));
        }
    }
    std::vector<bool> put(all.size());
    const auto there = [](const std::vector<Node>& in, const std::pair<std::string, std::string>& n) {
        return std::ranges::any_of(in, [&](const Node& o) { return o.step == n.first && o.index == n.second; });
    };
    while (out.size() < all.size()) {
        std::vector<Node> ready;
        for (size_t i = 0; i < all.size(); ++i)
            // (One that comes from a step the graph has not is not held up by it.)
            if (!put[i] && std::ranges::all_of(all[i].from, [&](const auto& n) { return there(out, n) || !there(all, n); })) ready.push_back(all[i]), put[i] = true;
        if (ready.empty())  // (a loop, which no flow has)
            for (size_t i = 0; i < all.size(); ++i)
                if (!put[i]) ready.push_back(all[i]), put[i] = true;
        out.insert(out.end(), std::make_move_iterator(ready.begin()), std::make_move_iterator(ready.end()));
    }
    return out;
}

// Which of them the run has: a script can have it start or end at a step,
// or leave some out with what comes of them alone.
std::vector<bool> asked_for(const std::vector<Node>& nodes, json::Value option) {
    const auto listed = [&](const char* key, const Node& n) {
        for (const json::Value v : value_of(option[key]))
            if (v.is_array() ? v.at(0).str() == n.step && v.at(1).str() == n.index : v.str() == n.step) return true;
        return false;
    };
    const auto after = [](const Node& n, const Node& of) { return std::ranges::find(n.from, std::pair(of.step, of.index)) != n.from.end(); };
    const size_t count = nodes.size();
    std::vector<bool> from(count), to(count), in(count);
    const bool starts = value_of(option["from"]).size() > 0, ends = value_of(option["to"]).size() > 0;
    for (size_t i = 0; i < count; ++i) {
        size_t before = 0, left = 0;
        from[i] = !starts || listed("from", nodes[i]);
        for (size_t k = 0; k < i; ++k)
            if (after(nodes[i], nodes[k])) from[i] = from[i] || from[k], ++before, left += in[k];
        in[i] = !listed("prune", nodes[i]) && (before == 0 || left > 0);
    }
    for (size_t i = count; i-- > 0;) {
        to[i] = !ends || listed("to", nodes[i]);
        for (size_t k = i + 1; k < count && !to[i]; ++k) to[i] = to[k] && after(nodes[k], nodes[i]);
        in[i] = in[i] && from[i] && to[i];
    }
    return in;
}

std::string tool_name(std::string_view tool) {
    static constexpr std::pair<std::string_view, std::string_view> kNames[] = {
        {"openroad", "OpenROAD"}, {"opensta", "OpenSTA"},     {"klayout", "KLayout"}, {"vivado", "Vivado"},   {"vpr", "VPR"},
        {"magic", "Magic"},       {"verilator", "Verilator"}, {"surelog", "Surelog"}, {"builtin", "built in"}, {"bambu", "Bambu"},
    };
    const auto it = std::ranges::find(kNames, tool, &std::pair<std::string_view, std::string_view>::first);
    return std::string(it == std::end(kNames) ? tool : it->second);
}

// Its metrics' names as the other flows have them (METRICS2.1), and what
// one of its is in theirs. The rest keep the names it gives them.
struct Metric {
    std::string_view name, as;
    double by = 1;
    bool time = false;  // ns
};
constexpr Metric kMetrics[] = {
    {"cells", "design__instance__count"},
    {"utilization", "design__instance__utilization", 0.01},
    {"macros", "design__instance__count__macros"},
    {"stdcellarea", "design__instance__area__stdcell"},
    {"macroarea", "design__instance__area__macros"},
    {"cellarea", "design__instance__area"},
    {"totalarea", "design__die__area"},
    {"setupslack", "timing__setup__ws", 1, true},
    {"holdslack", "timing__hold__ws", 1, true},
    {"setuptns", "timing__setup__tns", 1, true},
    {"holdtns", "timing__hold__tns", 1, true},
    {"setuppaths", "timing__drv__setup_violation_count"},
    {"holdpaths", "timing__drv__hold_violation_count"},
    {"fmax", "timing__fmax"},
    {"logicdepth", "design__logic__depth"},
    {"nets", "design__nets"},
    {"pins", "design__io"},
    {"peakpower", "power__total", 1e-3},
    {"leakagepower", "power__leakage__total", 1e-3},
    {"wirelength", "route__wirelength"},
    {"vias", "route__vias"},
    {"luts", "design__luts"},
    {"registers", "design__registers"},
    {"brams", "design__brams"},
    {"dsps", "design__dsps"},
    {"errors", "run__errors"},
    {"warnings", "run__warnings"},
};
// What its "drcs" counts, by the tool that did.
std::string_view drcs_as(std::string_view tool) {
    return tool == "magic" ? "magic__drc_error__count" : tool == "klayout" ? "klayout__drc_error__count" : tool == "netgen" ? "design__lvs_error__count" : "route__drc_errors";
}

void manifest_metrics(json::Value metrics, const Node& n, double to_ns, FlowMetrics* out) {
    for (const json::Value m : metrics) {
        const std::string_view k = m.key();
        const json::Value v = m["node"][n.step][n.index]["value"];
        if (!v.is_number() || k == "memory" || k.ends_with("time") || k == "setupwns" || k == "holdwns") continue;  // (wns: the slack, or 0)
        const auto as = std::ranges::find(kMetrics, k, &Metric::name);
        const bool known = as != std::end(kMetrics);
        const std::string name(k == "drcs" ? drcs_as(n.tool) : known ? as->as : k);
        out->try_emplace(name, v.number() * (known ? as->by / (as->time ? to_ns : 1) : 1));  // (a report's own, with all its digits, before it)
    }
}

// SiliconCompiler's words around a line of a step's log gone
// ("| ERROR    | job0 | elaborate | 0 | mac.v:3:5: error: ..."), a line for a line.
std::string bare(std::string_view log) {
    std::string out;
    for (const std::string_view line : str_split(log, '\n')) {
        std::string_view s = line;
        if (s.starts_with("| "))
            for (int n = 0; n < 4; ++n) {
                const size_t bar = s.find('|', 1);
                if (bar == std::string_view::npos) break;
                s.remove_prefix(bar);
            }
        if (s.starts_with("| ")) s.remove_prefix(2);
        out.append(s) += '\n';
    }
    if (!out.empty()) out.pop_back();
    return out;
}

// The sources and the constraints of the run's design, and of what it uses (whole paths; those of a kind).
std::vector<std::string> files_of(json::Value root, std::initializer_list<std::string_view> kinds) {
    std::vector<std::string> out;
    for (const json::Value lib : root["library"]) {
        for (const json::Value set : lib["fileset"])
            for (const std::string_view kind : kinds) {
                const json::Value param = set["file"][kind];
                const json::Value names = value_of(param);
                const json::Value whole = param["node"]["*"]["*"];
                for (size_t i = 0; i < names.size(); ++i) {
                    std::string f(names.at(i).str());
                    if (const std::string_view in = value_of(lib["dataroot"][whole["dataroot"].at(i).str()]["path"]).str(); !f.starts_with('/') && in.starts_with('/')) f = std::string(in) + "/" + f;
                    if (!f.empty() && std::ranges::find(out, f) == out.end()) out.push_back(std::move(f));
                }
            }
    }
    return out;
}

// The script a design is built by: the one that names it, else the only one.
std::string script_of(const FlowRun& r) {
    std::string only;
    size_t n = 0;
    for (const std::string& dir : {parent_of(parent_of(parent_of(r.dir))), r.root}) {  // (BUILD/DESIGN/JOB: the folder it ran in)
        for (const FsEntry& e : fs_list(dir)) {
            std::string text;
            if (e.dir || !e.name.ends_with(".py") || ++n > 64 || !fs_read(dir + "/" + e.name, &text, kMostScript) || !siliconcompiler_flow().settings(text)) continue;
            if (text.find("\"" + r.design + "\"") != std::string::npos || text.find("'" + r.design + "'") != std::string::npos) return dir + "/" + e.name;
            only = only.empty() ? dir + "/" + e.name : only;
        }
        if (!only.empty() || dir == r.root) break;
    }
    return only;
}

// A step reads the sources as the first one put them together: one file,
// inputs/DESIGN.v, with each source between "//   File: PATH" lines. So a
// place in it is one in that source, the same line of the same text.
bool place(const FlowRun& r, const FlowStage& s, std::string* file, u32* line) {
    if (!file->starts_with("inputs/") || s.log.empty()) return false;
    // (Its own, or that of the step before it that read the sources, whose names its netlist handed on.)
    std::string there, text;
    for (size_t i = r.stages.size(), own = i; i-- > 0 && text.empty();) {
        if (r.stages[i].log == s.log) own = i;
        if (i > own || own == r.stages.size() || r.stages[i].log.empty()) continue;
        there = parent_of(r.stages[i].log) + "/" + *file;
        if (!fs_read(there, &text, 64u << 20)) text.clear();
    }
    if (text.empty()) return false;
    *file = there;  // (at worst, that file itself)
    const std::vector<std::string_view> lines = str_split(text, '\n');
    if (*line == 0 || *line > lines.size()) return true;
    const std::string_view wanted = str_trim(lines[*line - 1]);
    size_t begin = *line - 1, same = 0;
    constexpr std::string_view kFile = "//   File: ";
    while (begin > 0 && !lines[begin].starts_with(kFile)) same += str_trim(lines[begin--]) == wanted;
    std::string source;
    if (!lines[begin].starts_with(kFile) || wanted.empty()) return true;
    const std::string found = flow_file(r, str_trim(lines[begin].substr(kFile.size())));
    if (found.empty() || !fs_read(found, &source, 64u << 20)) return true;
    // (Its blank lines may be gone: the line with that text, the same one of those that have it.)
    u32 n = 0;
    for (const std::string_view l : str_split(source, '\n'))
        if (++n; str_trim(l) == wanted && --same == 0) return *file = found, *line = n, true;
    return true;
}

// nextpnr's results are in its log alone: how fast, and how full.
void nextpnr_metrics(std::string_view log, FlowMetrics* m) {
    FpgaResults r;
    if (!fpga_results_take({}, log, &r)) return;
    std::optional<double> worst;
    bool all = true;  // (each constrained clock's slack is known)
    for (const FpgaClock& c : r.clocks)
        if (const std::optional<double> slack = fpga_clock_slack(c)) worst = std::min(worst.value_or(*slack), *slack);
        else all = all && !(c.wanted > 0);
    if (worst && (all || *worst < 0)) {  // (else the worst may be the one not known)
        const auto [it, fresh] = m->try_emplace("timing__setup__ws", *worst);
        if (!fresh) it->second = std::min(it->second, *worst);
    }
    // (Its cells of logic: the one kind there are most of, as ICESTORM_LC, TRELLIS_COMB.)
    const FpgaUse* most = nullptr;
    for (const FpgaUse& u : r.use)
        if (u.available > 0 && (!most || u.available > most->available)) most = &u;
    if (most) (*m)["design__instance__utilization"] = most->used / most->available, (*m)["design__instance__count"] = most->used;
}

// Why a step failed.
FlowCause cause_of(const FlowRun& r, int at, const std::string& log, const std::vector<std::string>& constraints) {
    const FlowStage& s = r.stages[static_cast<size_t>(at)];
    FlowCause c = flow_cause(r, at, log);
    // nextpnr: slower than was asked for is an error of its, and a pin with no place is the constraints'.
    if (c.text.starts_with("Max frequency for clock ") && !s.timing.empty()) c.show = FlowShow::kSetup, c.file.clear(), c.line = 0;
    if (c.text.find("unconstrained in PCF") != std::string::npos)
        for (const std::string& f : constraints)
            if (const std::string found = f.ends_with(".pcf") ? flow_file(r, f) : std::string(); !found.empty()) c.show = FlowShow::kFile, c.file = found, c.line = 1, c.col = 0;
    return c;
}

void read(const FlowFiles& files, FlowRun* r) {
    r->design = path_base(parent_of(r->dir));
    const std::string manifest = r->design + ".pkg.json";
    // (Of what each step came to, the newest that says: its own manifest, or that of one after it, else the run's.)
    std::vector<std::unique_ptr<json::Doc>> docs;
    const auto parsed = [&](const std::string& path) -> json::Value {
        docs.push_back(std::make_unique<json::Doc>());
        return files.has(path) && docs.back()->parse(flow_json(files.text(path))) ? docs.back()->root() : json::Value();
    };
    json::Value root = parsed(manifest);
    const auto newest_step = [&] {
        const SimDump* out = nullptr;
        for (const SimDump& f : files.files())
            if (f.path.ends_with("/outputs/" + manifest) && (!out || f.when > out->when)) out = &f;
        return out;
    };
    i64 begun = files.when(manifest);
    if (!root.exists())  // (being written as it is read: what was written with the newest step's own is this run's too)
        if (const SimDump* f = newest_step()) root = parsed(f->path), begun = std::min(begun, f->when);
    if (!root.exists()) return;
    const std::vector<Node> nodes = nodes_of(root);
    r->process = value_of(root["fpga"]["device"]).str();
    r->fpga = !r->process.empty();
    if (!r->fpga) r->process = value_of(root["asic"]["pdk"]).str();
    r->sources = files_of(root, {"verilog", "systemverilog", "vhdl"});
    r->config = script_of(*r);

    const auto status_in = [](json::Value doc, const Node& n) { return doc["record"]["status"]["node"][n.step][n.index]["value"].str(); };
    const auto is_over = [](std::string_view s) { return s == "success" || s == "error" || s == "timeout" || s == "skipped"; };
    std::vector<json::Value> said(nodes.size(), root);
    for (size_t i = nodes.size(); i-- > 0;) {
        const std::string own = nodes[i].dir() + "outputs/" + manifest;
        if (files.when(own) < begun || is_over(status_in(said[i], nodes[i]))) continue;
        const json::Value doc = parsed(own);
        if (!doc.exists()) continue;
        for (size_t k = 0; k <= i; ++k)
            if (is_over(status_in(doc, nodes[k])) && !is_over(status_in(said[k], nodes[k]))) said[k] = doc;
    }

    // (The unit of time its tools were given, which its own reports are in.)
    for (const Node& n : nodes)
        if (files.text(n.dir() + "reports/metrics.json").find("time_units\": \"1ps") != std::string::npos) r->to_ns = 1e-3;

    const std::vector<bool> asked = asked_for(nodes, root["option"]);
    bool open = false, waits = false, any = false;
    int failed = -1;
    std::string failed_log;
    std::map<std::string, FlowMetrics> all;  // (what each step measured, for what the next has the same)
    for (size_t i = 0; i < nodes.size(); ++i) {
        const Node& n = nodes[i];
        FlowStage s;
        s.number = std::to_string(i + 1);
        s.name = n.index == "0" && std::ranges::count(nodes, n.step, &Node::step) == 1 ? n.step : n.name();
        s.tool = tool_name(n.tool);
        const std::string_view status = status_in(said[i], n);
        const std::string own = n.dir() + "sc_" + n.step + "_" + n.index + ".log";
        r->when = std::max(r->when, files.when(own));
        if (status == "skipped") s.said = "skipped";
        else if (status == "error" || status == "timeout") s.state = FlowState::kFailed;
        else if (status != "success") s.state = files.when(own) >= begun ? FlowState::kOpen : FlowState::kNotRun;
        any = any || files.has(own);
        open = open || s.state == FlowState::kOpen;
        if (s.state == FlowState::kNotRun && !asked[i]) s.said = "not asked for";
        else waits = waits || s.state == FlowState::kNotRun;
        if (s.state == FlowState::kNotRun || !files.has(own)) {
            r->stages.push_back(std::move(s));
            continue;
        }
        const json::Value record = said[i]["record"];
        if (const json::Value t = said[i]["metric"]["tasktime"]["node"][n.step][n.index]["value"]; t.is_number()) s.seconds = t.number();
        // Its tool's own log, or, where the step is SiliconCompiler's Python alone, that of the step.
        const std::string tools = n.dir() + n.step + ".log";
        const bool program = files.has(tools) && !record["toolpath"]["node"][n.step][n.index]["value"].str().empty();
        s.log = files.whole(program || (s.state == FlowState::kOpen && files.has(tools)) ? tools : own);

        FlowMetrics now, reported;
        flow_metrics(files.text(n.dir() + "reports/metrics.json"), false, &reported);
        constexpr std::string_view kMetric = "sc__metric__";  // (its other numbers are how long each part of a step took)
        for (const auto& [k, v] : reported)
            if (k.starts_with(kMetric)) now[k.substr(kMetric.size())] = v;
        manifest_metrics(said[i]["metric"], n, r->to_ns, &now);

        const std::string outputs = n.dir() + "outputs/", reports = n.dir() + "reports/";
        for (const char* end : {".def.gz", ".def", ".odb"})
            if (s.design.empty() && files.has(outputs + r->design + end)) s.design = files.whole(outputs + r->design + end);
        for (const char* which : {"setup", "hold"}) {
            // (Those with the most paths; its worst corner's come first.)
            for (const char* end : {".topN.rpt", ".rpt"}) {
                const std::string f = reports + "timing/" + which + end;
                if (!files.has(f)) continue;
                s.timing.push_back({files.whole(f), "", which == std::string_view("setup")}), s.reports.push_back(files.whole(f));
                break;
            }
        }
        if (n.tool == "nextpnr" && program) {
            const std::string log = files.text(tools);
            nextpnr_metrics(log, &now);
            if (log.find("Critical path report for ") != std::string::npos) s.timing.push_back({s.log, "", true});
            // (Its placed design, where the script has it --write one: the last such of its command, which the step's log has.)
            const std::string ran = files.text(own);
            if (const size_t at = ran.rfind(" --write "); at != std::string::npos) {
                const size_t name = at + 9;
                const std::string to = ran.substr(name, ran.find_first_of(" \n", name) - name);
                if (to.starts_with('/')) s.design = to;
                else if (files.has(n.dir() + to)) s.design = files.whole(n.dir() + to);
            }
        }
        if (const std::string full = reports + "route/" + r->design + ".congestion.rpt"; files.has(full) && !files.text(full).empty()) s.congestion = files.whole(full), s.reports.push_back(s.congestion);
        for (const SimDump& f : files.files()) {
            if (!f.path.starts_with(reports)) continue;
            const std::string_view sub = std::string_view(f.path).substr(reports.size());
            // (Not each corner's again, nor how it was set up, nor pictures' numbers.)
            if (sub.find("/scenarios/") != std::string_view::npos || sub.starts_with("setup/") || sub.starts_with("constraints/") || sub.find("histogram") != std::string_view::npos || sub == "metrics.json") continue;
            const std::string path = files.whole(f.path);
            if (!(sub.ends_with(".rpt") || sub.ends_with(".json") || sub.ends_with(".lyrdb") || sub.ends_with(".drc")) || std::ranges::find(s.reports, path) != s.reports.end()) continue;
            if (sub.starts_with("timing/")) continue;  // (the same paths told in other ways)
            if (path != s.design) s.reports.push_back(path);
        }
        if (n.tool == "openroad" && r->lefs.empty() && program) {
            const std::string log = files.text(tools);
            for (const std::string_view l : str_split(log, '\n'))
                if (const size_t at = l.find("LEF file: "), end = l.find(", created", at); at != std::string_view::npos && end != std::string_view::npos) r->lefs.emplace_back(l.substr(at + 10, end - at - 10));
        }

        // What it measured, where the steps it follows did not measure the same.
        for (const auto& [k, v] : now)
            if (!std::ranges::any_of(n.from, [&](const auto& f) {
                    const FlowMetrics& was = all[f.first + "/" + f.second];
                    const auto it = was.find(k);
                    return it != was.end() && it->second == v && !k.starts_with("run__");
                }))
                s.metrics[k] = v;
        for (const auto& f : n.from)  // (one that measures nothing hands on what was)
            for (const auto& [k, v] : all[f.first + "/" + f.second]) now.try_emplace(k, v);
        all[n.name()] = std::move(now);
        if (s.state == FlowState::kFailed) {
            failed = static_cast<int>(i);
            failed_log = program ? files.text(tools) : std::string();
            FlowError e;
            // (What SiliconCompiler itself has against it is in the step's: a tool that stopped with no word, an output not made.)
            if (!program || !flow_log_error(failed_log, &e)) failed_log = bare(files.text(own)), s.log = files.whole(own);
            if (status == "timeout") s.said = "out of time";
        }
        r->stages.push_back(std::move(s));
    }
    // One that no step of has begun: what stopped it (a tool that is not there, a file) is in the run's log, with the step it is about.
    if (!any && !r->stages.empty()) {
        const std::string log = files.text("job.log");
        u32 line = 0;
        for (const std::string_view l : str_split(log, '\n')) {
            ++line;
            if (!l.starts_with("| ERROR ")) continue;
            const std::string text(str_trim(l.substr(std::min(l.find('|', 1), l.size() - 1) + 1)));
            if (failed < 0) failed = 0, r->cause = {FlowShow::kFile, text, files.whole("job.log"), line, 0, 0};
            for (size_t i = 0; i < nodes.size(); ++i)
                if (text.find(" " + nodes[i].name() + " ") != std::string::npos && (r->cause.stage == 0 || static_cast<int>(i) < r->cause.stage)) failed = static_cast<int>(i), r->cause = {FlowShow::kFile, text, files.whole("job.log"), line, 0, failed};
        }
        if (failed >= 0) r->stages[static_cast<size_t>(failed)].state = FlowState::kFailed, r->stages[static_cast<size_t>(failed)].log = files.whole("job.log");
        r->over = failed >= 0;
        return;
    }
    r->over = !open && (failed >= 0 || !waits);
    if (failed >= 0) r->cause = cause_of(*r, failed, failed_log, files_of(root, {"pcf"}));
}

// ---------------------------------------------------------------- its scripts

bool settings(std::string_view text) {
    // (one that builds: siliconcompiler's names, and a project of its run)
    return (text.find("from siliconcompiler") != std::string_view::npos || text.find("import siliconcompiler") != std::string_view::npos) && text.find(".run(") != std::string_view::npos;
}

// The scripts seen, by name: a command that runs one is SiliconCompiler's.
struct Scripts {
    std::mutex mu;
    std::set<std::string, std::less<>> names;
};
Scripts& scripts() {
    static Scripts s;
    return s;
}

bool runs(const std::vector<std::string>& words) {
    if (std::ranges::any_of(words, [](const std::string& w) { return path_base(w) == "smake"; })) return true;
    Scripts& s = scripts();
    std::lock_guard lock(s.mu);
    return std::ranges::any_of(words, [&](const std::string& w) { return w.ends_with(".py") && s.names.contains(path_base(w)); });
}

// A script's functions that build, which smake runs by name: those at its
// top level that take nothing they must be given, and run a project or call
// one that does.
struct Function {
    std::string name;
    std::string_view body;
};
std::vector<Function> functions_of(std::string_view text) {
    std::vector<Function> all;
    for (size_t at = text.starts_with("def ") ? 0 : text.find("\ndef "); at != std::string_view::npos; at = text.find("\ndef ", at + 1)) {
        const size_t name = at + (text[at] == '\n' ? 5 : 4), open = text.find('(', name);
        if (open == std::string_view::npos) break;
        size_t close = open, end = open;
        for (int deep = 0; close < text.size(); ++close)
            if (text[close] == '(') ++deep;
            else if (text[close] == ')' && --deep == 0) break;
        // (to the next line that starts at the margin)
        for (end = text.find('\n', close); end != std::string_view::npos; end = text.find('\n', end + 1))
            if (end + 1 >= text.size() || (text[end + 1] != ' ' && text[end + 1] != '\t' && text[end + 1] != '\n' && text[end + 1] != '#')) break;
        const std::string_view takes = text.substr(open + 1, std::min(close, text.size()) - open - 1);
        int deep = 0;
        bool must = false, given = false, some = false;
        for (const char c : takes) {
            if (c == '(' || c == '[' || c == '{') ++deep;
            else if (c == ')' || c == ']' || c == '}') --deep;
            else if (c == '=' && deep == 0) given = true;
            else if (c == ',' && deep == 0) must = must || (some && !given), given = some = false;
            else if (c != ' ' && c != '\n') some = true;
        }
        if (must || (some && !given) || text[name] == '_') continue;
        all.push_back({std::string(str_trim(text.substr(name, open - name))), text.substr(close, end == std::string_view::npos ? end : end - close)});
    }
    std::vector<Function> out;
    for (bool more = true; more;) {
        more = false;
        for (Function& f : all) {
            const bool builds = f.body.find(".run(") != std::string_view::npos || std::ranges::any_of(out, [&](const Function& o) { return o.name != f.name && f.body.find(o.name + "(") != std::string_view::npos; });
            if (f.name.empty() || !builds) continue;
            out.push_back(std::exchange(f, {}));
            more = true;
        }
    }
    std::ranges::sort(out, {}, [](const Function& f) { return f.body.data(); });
    return out;
}

std::string_view kind_of(std::string_view text) {
    const bool chip = text.find("ASIC(") != std::string_view::npos || text.find("ASIC)") != std::string_view::npos, fpga = text.find("FPGA(") != std::string_view::npos || text.find("FPGA)") != std::string_view::npos;
    return chip == fpga ? "Flow" : chip ? "ASIC flow" : "FPGA flow";
}

void tasks(const std::string& root, const std::vector<FsEntry>& files, std::vector<BuildTask>* out) {
    constexpr int kMost = 64;  // (scripts looked at, as Python's own are)
    int looked = 0;
    std::optional<std::string> missing;
    std::string install;  // (what would put it right: missing.hpp's key)
    std::string bin;  // (its programs' folder, in the project's environment)
    const bool uv = std::ranges::any_of(files, [](const FsEntry& e) { return !e.dir && e.name == "uv.lock"; });
    for (const FsEntry& e : files) {
        std::string text;
        if (e.dir || !e.name.ends_with(".py") || ++looked > kMost || !fs_read(root + "/" + e.name, &text, kMostScript) || !settings(text)) continue;
        if (!missing) {
            missing.emplace();
            for (const char* venv : {".venv", "venv"})
                if (bin.empty() && std::ranges::any_of(files, [&](const FsEntry& d) { return d.dir && d.name == venv; })) bin = std::string(venv) + "/bin/";
            std::string host, there;
            (void)split_remote(root, &host, &there);
            if (!uv && !bin.empty() ? fs_kind(root + "/" + bin + "smake") != 1 : !uv && Engine::which(host, "smake").empty())
                *missing = "SiliconCompiler is not installed on " + machine_name(host) + (bin.empty() ? " (no smake on the PATH)" : " in " + bin.substr(0, bin.size() - 5));
            if (!missing->empty()) install = python_need("siliconcompiler", bin.empty() ? std::string() : (host.empty() ? root : there) + "/" + bin + "python");
        }
        {
            Scripts& s = scripts();
            std::lock_guard lock(s.mu);
            s.names.insert(e.name);
        }
        const std::string with = uv ? "uv run " : bin;
        const bool own = text.find("# /// script") != std::string::npos;  // (one that says what it needs: uv has it for it)
        const bool main = text.find("__name__") != std::string::npos;
        const std::vector<Function> all = functions_of(text);
        // (smake first: it has its own Python, which need not be the PATH's.)
        for (const Function& f : own ? std::vector<Function>() : all) {
            const std::string_view what = kind_of(f.body);
            flow_task("SiliconCompiler", std::string(what == "Flow" ? kind_of(text) : what) + ": " + e.name + ", " + f.name, with + "smake" + (e.name == "make.py" ? "" : " --file " + sh_word(e.name)) + " " + f.name, *missing, out).install = install;
        }
        if (main || all.empty())
            flow_task("SiliconCompiler", std::string(kind_of(text)) + ": " + e.name, own ? "uv run --script " + sh_word(e.name) : with + (uv ? "python " : bin.empty() ? "python3 " : "python ") + sh_word(e.name), own ? std::string() : *missing, out).install = own ? std::string() : install;
    }
}

}  // namespace

const AsicFlow& siliconcompiler_flow() {
    static const AsicFlow f = {"SiliconCompiler", {"job.log", "sc_*.log"}, run_of, "job.log", first, read, runs, {"*.py"}, settings, tasks, place};
    return f;
}

}  // namespace blit
