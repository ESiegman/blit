// LibreLane's runs, and OpenLane 2's, which it goes on from (asicflow.hpp).
// A run is a folder, runs/TAG, with flow.log, error.log and resolved.json
// (every setting as it was used), and a folder for each step it began,
// NN-tool-step: its config.json (meta.step: "OpenROAD.Floorplan"), its logs,
// what it made, and once it is over state_out.json with every metric so far.
// A step that failed has none; one that only checks (Checker.*) may fail and
// the flow go on to its end, to fail there.
#include <algorithm>
#include <charconv>
#include <cmath>

#include "asicflow.hpp"
#include "build.hpp"
#include "engine.hpp"
#include "fsio.hpp"
#include "json.hpp"
#include "missing.hpp"
#include "remote.hpp"
#include "shell.hpp"
#include "strutil.hpp"

namespace blit {

namespace {

// "13-openroad-floorplan".
bool is_step(std::string_view name) { return name.size() > 3 && name[0] >= '0' && name[0] <= '9' && name[1] >= '0' && name[1] <= '9' && (name[2] == '-' || (name.size() > 4 && name[3] == '-')); }

bool run_of(std::string_view path, std::string* dir, std::string* id) {
    // (The run's own folder: the one flow.log is in, or that has the step the file is in, or final/.)
    const std::vector<std::string_view> parts = str_split(path, '/');
    for (size_t i = parts.size(); i-- > 1;) {
        const bool last = i + 1 == parts.size();
        if (!(last ? parts[i] == "flow.log" || parts[i] == "resolved.json" : is_step(parts[i]) || parts[i] == "final")) continue;
        *dir = path.substr(0, static_cast<size_t>(parts[i].data() - path.data()) - 1);
        *id = path_base(*dir);
        return !id->empty();
    }
    return false;
}

bool first(std::string_view path) {
    const std::string_view name = path_base(path);
    return name == "state_out.json" || name == "runtime.txt" || path == "flow.log" || path == "error.log" || path == "resolved.json";
}

// What a check failed on is where the step that measured it found it: that
// step by the metric, its report by the end of its name ("": its log's error).
struct Check {
    std::string_view name, metric;
    FlowShow show;
    std::string_view report;
};
constexpr Check kChecks[] = {
    {"SetupViolations", "timing__setup_vio__count", FlowShow::kSetup, ""},
    {"HoldViolations", "timing__hold_vio__count", FlowShow::kHold, ""},
    {"MaxSlewViolations", "design__max_slew_violation__count", FlowShow::kFile, "checks.rpt"},
    {"MaxCapViolations", "design__max_cap_violation__count", FlowShow::kFile, "checks.rpt"},
    {"LintErrors", "design__lint_error__count", FlowShow::kFile, ""},
    {"LintWarnings", "design__lint_warning__count", FlowShow::kFile, ""},
    {"LintTimingConstructs", "design__lint_timing_construct__count", FlowShow::kFile, ""},
    {"YosysUnmappedCells", "design__instance_unmapped__count", FlowShow::kFile, "stat.rpt"},
    {"YosysSynthChecks", "synthesis__check_error__count", FlowShow::kFile, "chk.rpt"},
    {"PowerGridViolations", "design__power_grid_violation__count", FlowShow::kFile, ".rpt"},
    {"DisconnectedPins", "design__critical_disconnected_pin__count", FlowShow::kFile, ".rpt"},
    {"WireLength", "route__wirelength__max", FlowShow::kFile, ".csv"},
    {"TrDRC", "route__drc_errors", FlowShow::kFile, ".drc"},
    {"MagicDRC", "magic__drc_error__count", FlowShow::kFile, "drc.magic.rpt"},
    {"KLayoutDRC", "klayout__drc_error__count", FlowShow::kFile, ".json"},
    {"IllegalOverlap", "magic__illegal_overlap__count", FlowShow::kFile, ""},
    {"XOR", "design__xor_difference__count", FlowShow::kFile, "xor.xml"},
    {"LVS", "design__lvs_error__count", FlowShow::kFile, "lvs.netgen.rpt"},
};

double seconds(std::string_view s) {  // "00:02:57.872"
    double out = 0;
    s = str_trim(s);
    if (s.empty()) return -1;
    for (const std::string_view part : str_split(s, ':')) {
        double v = 0;
        if (std::from_chars(part.data(), part.data() + part.size(), v).ec != std::errc()) return -1;
        out = out * 60 + v;
    }
    return out;
}

void lefs(json::Value v, std::vector<std::string>* out) {
    if (v.is_string()) out->emplace_back(v.str());
    if (v.is_array())
        for (const json::Value x : v) lefs(x, out);
    if (v.is_object() && v.size() > 0) {  // (by corner: any one, the cells are of one size)
        for (const json::Value x : v) {
            lefs(x, out);
            break;
        }
    }
}

// The corner with the worst slack ("": the run has one).
std::string worst_corner(const FlowMetrics& m, std::string_view metric) {
    const std::string head = std::string(metric) + "__corner:";
    std::string out;
    double worst = 0;
    for (auto it = m.lower_bound(head); it != m.end() && it->first.starts_with(head); ++it)
        if (out.empty() || it->second < worst) out = it->first.substr(head.size()), worst = it->second;
    return out;
}

void read(const FlowFiles& files, FlowRun* r) {
    json::Doc doc;
    if (doc.parse(files.text("resolved.json"))) {
        const json::Value c = doc.root();
        r->design = c["DESIGN_NAME"].str();
        r->process = c["PDK"].str();
        for (const json::Value v : c["VERILOG_FILES"]) r->sources.emplace_back(v.str());
        for (const char* k : {"TECH_LEFS", "CELL_LEFS", "EXTRA_LEFS", "MACRO_LEFS"}) lefs(c[k], &r->lefs);
    }
    // (runs/TAG: its settings are beside runs/)
    const std::string home = parent_of(parent_of(r->dir));
    for (const char* name : {"config.json", "config.yaml", "config.yml", "config.tcl"})
        if (r->config.empty() && fs_kind(home + "/" + name) == 1) r->config = home + "/" + name;

    // The steps, in the order the log has them: a run gone on with (--last-run) begins its log again.
    const std::string log = files.text("flow.log");
    std::vector<std::string> steps, said;
    for (const std::string_view line : str_split(log, '\n')) {
        // "Running 'OpenROAD.Floorplan' at 'runs/try/13-openroad-floorplan'..."
        if (const size_t at = line.find("' at '"); line.starts_with("Running '") && at != std::string_view::npos) {
            const std::string_view dir = line.substr(at + 6, line.find('\'', at + 6) - at - 6);
            // (A step within one has its folder there: "42-openroad-repairantennas/1-openroad-diodeinsertion".)
            const size_t in = dir.find("/" + r->id + "/");
            steps.emplace_back(in == std::string_view::npos ? path_base(dir) : dir.substr(in + r->id.size() + 2)), said.emplace_back();
        } else if (!steps.empty() && !str_trim(line).empty()) {
            if (line.find("Skipping '") != std::string_view::npos) said.back() = "skipped";
            else if (said.back().empty() && steps.back().find("-checker-") != std::string::npos) said.back() = line.find("will be skipped") != std::string_view::npos ? "not checked" : line.ends_with(" clear.") ? "clear" : str_trim(line);
        }
    }
    std::vector<std::string> there;
    for (const SimDump& f : files.files())
        if (const std::string dir = f.path.substr(0, f.path.find('/')); is_step(dir) && (there.empty() || there.back() != dir)) there.push_back(dir);
    std::vector<std::pair<std::string, std::string>> order;
    for (std::string& dir : there)
        if (std::ranges::find(steps, dir) == steps.end()) order.emplace_back(dir, "");
    for (size_t i = 0; i < steps.size(); ++i) order.emplace_back(steps[i], said[i]);

    const bool whole = std::ranges::any_of(files.files(), [](const SimDump& f) { return f.path.starts_with("final/"); });
    const std::string error(str_trim(files.text("error.log")));
    FlowMetrics now;
    for (size_t i = 0; i < order.size(); ++i) {
        const std::string& dir = order[i].first;
        FlowStage s;
        // ("42", and of a step within it "42.1")
        const std::string own(path_base(dir));
        s.number = (own.size() < dir.size() ? dir.substr(0, dir.find('-')) + "." : std::string()) + own.substr(0, own.find('-'));
        s.said = order[i].second;
        // Its name as the program has it ("OpenROAD.Floorplan"), which its settings and the log say; else the folder's.
        const std::string mark = "' at '", at = "/" + dir + "'";
        if (const size_t p = log.find(at); p != std::string::npos) {
            const size_t end = log.rfind(mark, p), begin = end == std::string::npos ? end : log.rfind('\'', end - 1);
            if (begin != std::string::npos) s.name = log.substr(begin + 1, end - begin - 1);
        }
        if (s.name.empty()) s.name = own.substr(own.find('-') + 1);
        if (const size_t dot = s.name.find('.'); dot != std::string::npos) s.tool = s.name.substr(0, dot), s.name.erase(0, dot + 1);
        s.seconds = seconds(files.text(dir + "/runtime.txt"));

        const std::string out = files.text(dir + "/state_out.json");
        if (json::Doc state; !out.empty() && state.parse(flow_json(out))) {
            for (const json::Value v : state.root()["metrics"]) {
                if (!v.is_number() || std::abs(v.number()) > 1e20) continue;
                const std::string k(v.key());
                const auto was = now.find(k);
                if (was == now.end() || was->second != v.number()) s.metrics[k] = now[k] = v.number();
            }
        } else {
            // (The last one, with no error said yet, is running or was stopped, and so was one a later start of the flow went on from:
            // only a check fails and lets the others come after it.)
            const bool end = i + 1 == order.size();
            s.state = end ? error.empty() && !whole ? FlowState::kOpen : FlowState::kFailed : s.tool == "Checker" ? FlowState::kFailed : FlowState::kOpen;
        }
        const std::string step = own.substr(own.find('-') + 1);
        const std::string setup = worst_corner(now, "timing__setup__ws"), hold = worst_corner(now, "timing__hold__ws");
        const auto mine = std::ranges::lower_bound(files.files(), dir + "/", {}, &SimDump::path);
        for (auto f = mine; f != files.files().end() && f->path.starts_with(dir + "/"); ++f) {
            const std::string_view name = path_base(f->path), sub = std::string_view(f->path).substr(dir.size() + 1);
            const bool here = sub.find('/') == std::string_view::npos;
            const std::string path = files.whole(f->path);
            if (here && name.ends_with(".log") && (s.log.empty() || name == step + ".log")) s.log = path;
            if (here && name.ends_with(".def")) s.design = path;
            if (here && name.ends_with(".guide")) s.guides = path;
            if (name.find("congestion") != std::string_view::npos && name.ends_with(".rpt")) s.congestion = path;
            if (name.ends_with(".rpt") || name.ends_with(".drc") || (name.ends_with(".json") && sub.starts_with("reports/")) || name == "xor.xml" || (here && name.ends_with(".csv"))) s.reports.push_back(path);
            // (Its worst corner's, where it has a folder for each; else the one report.)
            if (name != "max.rpt" && name != "min.rpt") continue;
            const bool max = name == "max.rpt";
            const std::string corner(here ? std::string_view() : sub.substr(0, sub.find('/')));
            if (here || corner == (max ? setup : hold)) s.timing.push_back({path, corner, max});
        }
        r->stages.push_back(std::move(s));
    }
    r->over = whole || !error.empty();

    // Why it failed: at the last step that did, or, for a flow that went on
    // to its end, the first (its end only counts them).
    int failed = r->failed_stage();
    if (failed < 0) return;
    for (size_t i = 0; whole && i < r->stages.size(); ++i)
        if (r->stages[i].state == FlowState::kFailed) {
            failed = static_cast<int>(i);
            break;
        }
    FlowStage& s = r->stages[static_cast<size_t>(failed)];
    const auto log_of = [](const FlowStage& of) {
        std::string text;
        if (!of.log.empty()) fs_read(of.log, &text, 64u << 20);
        return text;
    };
    const Check* check = nullptr;
    if (s.tool == "Checker")
        for (const Check& k : kChecks)
            if (k.name == s.name) check = &k;
    if (!check) {
        r->cause = flow_cause(*r, failed, log_of(s));
        // (Nothing in a log of its own, as of a step that is only Python: what the flow said.)
        FlowError e;
        if (!flow_log_error(log_of(s), &e) && !error.empty()) r->cause.text = error.substr(0, error.find('\n'));
        return;
    }
    int from = failed;
    for (int i = failed; i-- > 0;)
        if (r->stages[static_cast<size_t>(i)].metrics.contains(check->metric)) {
            from = i;
            break;
        }
    const FlowStage& found = r->stages[static_cast<size_t>(from)];
    FlowCause& c = r->cause;
    c = {};
    c.stage = from;
    // What it says is a count, which the error log has in a line ("1 Lint errors found.").
    c.text = s.said.empty() ? error.substr(0, error.find('\n')) : s.said;
    if (check->show != FlowShow::kFile) {
        const auto n = now.find(check->metric), ws = now.find(check->show == FlowShow::kSetup ? "timing__setup__ws" : "timing__hold__ws");
        const char* const kind = check->show == FlowShow::kSetup ? "setup" : "hold";
        if (n != now.end() && ws != now.end()) {
            char b[96];
            std::snprintf(b, sizeof b, "%.0f %s violation%s, the worst %+.3f ns", n->second, kind, n->second == 1 ? "" : "s", ws->second);
            c.text = b;
        }
        c.show = check->show;
        return;
    }
    if (check->report.empty()) {
        const std::string text = c.text;
        c = flow_cause(*r, from, log_of(found));
        FlowError e;
        if (!flow_log_error(log_of(found), &e)) c.text = text;
        return;
    }
    // (Its worst corner's, of a report each corner has.)
    std::string rpt;
    const std::string corner = "/" + worst_corner(now, "timing__setup__ws") + "/";
    for (const std::string& f : found.reports)
        if (f.ends_with(check->report) && (rpt.empty() || f.find(corner) != std::string::npos)) rpt = f;
    if (rpt.empty()) rpt = found.log;
    c.show = rpt.empty() ? FlowShow::kNothing : FlowShow::kFile, c.file = rpt;
}

bool runs(const std::vector<std::string>& words) {
    return std::ranges::any_of(words, [](const std::string& w) { return path_base(w) == "librelane" || path_base(w) == "openlane"; });
}

// The whole flow, and as far as each of its main steps.
struct Until {
    std::string_view name, step;
};
constexpr Until kUntil[] = {
    {"Synthesis", "Yosys.Synthesis"},          {"Floorplan", "OpenROAD.GeneratePDN"},         {"Placement", "OpenROAD.DetailedPlacement"},
    {"Clock tree", "OpenROAD.CTS"},            {"Global routing", "OpenROAD.GlobalRouting"},  {"Detailed routing", "OpenROAD.DetailedRouting"},
    {"Timing after routing", "OpenROAD.STAPostPNR"},
};

constexpr std::string_view kConfigs[] = {"config.json", "config.yaml", "config.yml", "config.tcl"};
bool settings(std::string_view text) { return text.find("DESIGN_NAME") != std::string_view::npos && text.find("VERILOG_FILES") != std::string_view::npos; }

void tasks(const std::string& root, const std::vector<FsEntry>& files, std::vector<BuildTask>* out) {
    std::string config;
    for (const FsEntry& e : files) {
        if (e.dir || !config.empty() || std::ranges::find(kConfigs, e.name) == std::end(kConfigs)) continue;
        std::string text;
        if (fs_read(root + "/" + e.name, &text, 1u << 20) && settings(text)) config = e.name;
    }
    if (config.empty()) return;
    std::string host, there;
    (void)split_remote(root, &host, &there);
    std::string program = "librelane", missing;
    if (Engine::which(host, program).empty()) {
        if (!Engine::which(host, "openlane").empty()) program = "openlane";
        else missing = "LibreLane is not installed on " + machine_name(host) + " (neither librelane nor openlane is on the PATH)";
    }
    flow_task("LibreLane", "ASIC flow", program + " " + sh_word(config), missing, out);
    for (const Until& u : kUntil) flow_task("LibreLane", "ASIC flow, to " + str_lower(u.name), program + " --to " + std::string(u.step) + " " + sh_word(config), missing, out);
}

}  // namespace

const AsicFlow& librelane_flow() {
    static const AsicFlow f = {"LibreLane", {"flow.log"}, run_of, "flow.log", first, read, runs, {std::begin(kConfigs), std::end(kConfigs)}, settings, tasks};
    return f;
}

}  // namespace blit
