// OpenROAD-flow-scripts' runs (asicflow.hpp). A run is a design's variant on
// a platform: logs/, results/, reports/ and objects/ each have it at
// PLATFORM/DESIGN/VARIANT. Its steps are make's, each with a log by its
// number (2_1_floorplan.log), its metrics beside that (.json, each named
// after the stage), and its database in results/ (2_1_floorplan.odb, or
// 2_1_floorplan-failed.odb). make runs a step again only where it must, so
// a log may be of an earlier run than the ones before it.
#include <algorithm>
#include <array>
#include <charconv>

#include "asicflow.hpp"
#include "build.hpp"
#include "fsio.hpp"
#include "missing.hpp"
#include "sdkfind.hpp"
#include "shell.hpp"
#include "strutil.hpp"

namespace blit {

namespace {

constexpr std::string_view kTops[] = {"logs", "results", "reports", "objects"};

bool run_of(std::string_view path, std::string* dir, std::string* id) {
    const std::vector<std::string_view> parts = str_split(path, '/');
    if (parts.size() < 5) return false;
    // (logs/PLATFORM/DESIGN/VARIANT/FILE, the last such: a log by its number, or any file of the other three)
    for (size_t i = parts.size() - 4; i-- > 0;) {
        if (std::ranges::find(kTops, parts[i]) == std::end(kTops) || i == 0) continue;
        const std::string_view name = parts[i + 4];
        if (name.empty() || i + 5 != parts.size() || (parts[i] == "logs" && !(name[0] >= '1' && name[0] <= '9'))) continue;
        const size_t at = static_cast<size_t>(parts[i].data() - path.data());
        *dir = path.substr(0, at - 1);
        *id = path.substr(at + parts[i].size() + 1, static_cast<size_t>(name.data() - parts[i + 1].data()) - 1);
        return true;
    }
    return false;
}

// (Any run's under the folder: those of one design are few and small.)
bool first(std::string_view path) { return path.starts_with("logs/") && (path.ends_with(".json") || path.ends_with(".log")); }

// The steps by what the makefile calls them: a name to read, and the program.
struct Step {
    std::string_view file, name, tool;
};
constexpr Step kSteps[] = {
    {"yosys_canonicalize", "Read the sources", "yosys"},
    {"yosys", "Synthesis", "yosys"},
    {"synth", "Netlist to database", "OpenROAD"},
    {"floorplan", "Floorplan", "OpenROAD"},
    {"floorplan_macro", "Macro placement", "OpenROAD"},
    {"floorplan_tapcell", "Tap cells", "OpenROAD"},
    {"floorplan_pdn", "Power grid", "OpenROAD"},
    {"floorplan_to_place", "Floorplan to placement", "OpenROAD"},
    {"place_gp_skip_io", "Global placement, without pins", "OpenROAD"},
    {"place_iop", "Pin placement", "OpenROAD"},
    {"place_gp", "Global placement", "OpenROAD"},
    {"place_resized", "Resizing", "OpenROAD"},
    {"place_dp", "Detailed placement", "OpenROAD"},
    {"cts", "Clock tree", "OpenROAD"},
    {"rsz_lec", "Equivalence after resizing", "Kepler"},
    {"rsz_lec_check", "Equivalence after resizing, checked", "Kepler"},
    {"grt", "Global routing", "OpenROAD"},
    {"route", "Detailed routing", "OpenROAD"},
    {"fillcell", "Filler cells", "OpenROAD"},
    {"fill", "Density fill", "OpenROAD"},
    {"merge", "Layout merged", "KLayout"},
    {"final_lec", "Equivalence of the end", "Kepler"},
    {"final_lec_check", "Equivalence of the end, checked", "Kepler"},
    {"report", "Final report", "OpenROAD"},
    {"drc", "DRC", "KLayout"},
    {"lvs", "LVS", "KLayout"},
};
// The stages every run has, for those one did not come to.
constexpr std::array<std::string_view, 6> kStages = {"Synthesis", "Floorplan", "Placement", "Clock tree", "Routing", "Finish"};

// The report and the router's files of a step, in reports/.
struct Leaves {
    std::string_view step, timing, congestion;
};
constexpr Leaves kLeaves[] = {
    {"2_1_floorplan", "2_floorplan_final.rpt", ""}, {"3_3_place_gp", "3_global_place.rpt", ""},  {"3_4_place_resized", "3_resizer.rpt", ""},
    {"3_5_place_dp", "3_detailed_place.rpt", ""},   {"4_1_cts", "4_cts_final.rpt", ""},          {"5_1_grt", "5_global_route.rpt", "congestion.rpt"},
    {"6_report", "6_finish.rpt", ""},
};

// "Elapsed time: 0:00.90[h:]min:sec. CPU time: ...": the last line of a step that is over, failed or not.
double seconds(std::string_view log) {
    const size_t at = log.rfind("Elapsed time: ");
    if (at == std::string_view::npos) return -1;
    std::string_view s = log.substr(at + 14);
    s = s.substr(0, s.find_first_of("[ \n"));
    double out = 0;
    for (const std::string_view part : str_split(s, ':')) {
        double v = 0;
        if (std::from_chars(part.data(), part.data() + part.size(), v).ec != std::errc()) return -1;
        out = out * 60 + v;
    }
    return out;
}

// What a log's lines name after a mark, up to `end`.
void named(std::string_view log, std::string_view mark, std::string_view end, std::vector<std::string>* out) {
    for (size_t at = log.find(mark); at != std::string_view::npos; at = log.find(mark, at + 1)) {
        const std::string_view line = log.substr(at + mark.size(), log.find('\n', at) - at - mark.size());
        std::string name(str_trim(line.substr(0, line.find(end))));
        if (!name.empty() && std::ranges::find(*out, name) == out->end()) out->push_back(std::move(name));
    }
}

void read(const FlowFiles& files, FlowRun* r) {
    const std::vector<std::string_view> id = str_split(r->id, '/');
    if (id.size() != 3) return;
    r->process = id[0], r->design = id[1];
    const std::string logs = "logs/" + r->id + "/", results = "results/" + r->id + "/", reports = "reports/" + r->id + "/";
    // The settings: the config.mk that names the design.
    for (const std::string& dir : {r->root, r->dir, r->root + "/designs/" + std::string(id[0]) + "/" + std::string(id[1]), r->dir + "/designs/" + std::string(id[0]) + "/" + std::string(id[1])})
        if (std::string text; r->config.empty() && fs_read(dir + "/config.mk", &text, 1u << 20) && text.find("DESIGN_NAME") != std::string::npos) r->config = dir + "/config.mk";

    struct Log {
        std::string number, step, path;  // "2_1", "floorplan"
        i64 when = 0;
        bool open = false;  // (its name while it is written)
    };
    std::vector<Log> all;
    for (const SimDump& f : files.files()) {
        if (!f.path.starts_with(logs)) continue;
        std::string name = f.path.substr(logs.size());
        Log l;
        l.path = f.path, l.when = f.when;
        l.open = name.ends_with(".tmp.log");
        if (!name.ends_with(".log") || name.find('/') != std::string::npos || !(name[0] >= '1' && name[0] <= '9')) continue;
        name.resize(name.size() - (l.open ? 8 : 4));
        size_t n = 0;
        while (n < name.size() && ((name[n] >= '0' && name[n] <= '9') || name[n] == '_')) ++n;
        if (n == 0 || n == name.size()) continue;
        l.number = name.substr(0, n - (name[n - 1] == '_')), l.step = name.substr(n);
        r->when = std::max(r->when, l.when);
        all.push_back(std::move(l));
    }
    // In the order they are run: by their numbers, one with a second number before one with none ("6_1_fill", "6_report"), but for synthesis' last.
    std::ranges::stable_sort(all, [](const Log& a, const Log& b) {
        const auto key = [](const Log& l) {
            const std::string& n = l.number;
            return std::pair(n[0], n.size() > 2 ? static_cast<int>(n[2]) : l.step.find("lec") != std::string::npos ? 'l' : 'z');
        };
        return key(a) < key(b);
    });

    i64 before = 0;
    int failed = -1;
    for (const Log& l : all) {
        FlowStage s;
        s.number = l.number;
        const auto known = std::ranges::find(kSteps, std::string_view(l.step), &Step::file);
        if (known != std::end(kSteps)) {
            s.name = known->name, s.tool = known->tool;
        } else {
            s.name = l.step, s.tool = "OpenROAD";
            std::ranges::replace(s.name, '_', ' ');
        }
        s.log = files.whole(l.path);
        const std::string text = files.text(l.path), base = results + l.number + "_" + l.step;
        s.seconds = seconds(text);
        // (A log older than one before it is an earlier run's: this one did not come to it again.)
        const bool old = l.when < before;
        before = std::max(before, l.when);
        FlowError e;
        if (l.open) s.state = FlowState::kOpen;
        else if (old && failed >= 0) s.state = FlowState::kNotRun, s.said = "from an earlier run";
        else if (files.when(base + "-failed.odb") >= l.when || (flow_log_error(text, &e) && !files.has(base + ".odb"))) s.state = FlowState::kFailed;
        if (s.state != FlowState::kNotRun) {
            flow_metrics(files.text(logs + l.number + "_" + l.step + ".json"), true, &s.metrics);
            for (const char* end : {".def", ".odb", "-failed.odb"})
                if (s.design.empty() && files.has(base + end)) s.design = files.whole(base + end);
            if (l.step == "report" && files.has(results + "6_final.def")) s.design = files.whole(results + "6_final.def");
            for (const Leaves& leaf : kLeaves) {
                if (leaf.step != l.number + "_" + l.step) continue;
                // (Setup's and hold's paths both.)
                if (files.has(reports + std::string(leaf.timing))) s.timing.push_back({files.whole(reports + std::string(leaf.timing)), "", true}), s.reports.push_back(s.timing.back().file);
                if (!leaf.congestion.empty() && files.has(reports + std::string(leaf.congestion))) s.congestion = files.whole(reports + std::string(leaf.congestion)), s.reports.push_back(s.congestion);
            }
            if (l.step == "grt" && files.has(results + "route.guide")) s.guides = files.whole(results + "route.guide");
            if (l.step == "route")
                if (const std::string drc = reports + "5_route_drc.rpt"; files.has(drc)) s.reports.push_back(files.whole(drc));
        }
        if (s.state == FlowState::kFailed) failed = static_cast<int>(r->stages.size());
        named(text, "Executing Verilog-2005 frontend: ", "\n", &r->sources);
        named(text, "Executing Slang frontend: ", "\n", &r->sources);
        named(text, "LEF file: ", ", created", &r->lefs);
        // (Its unit of time, as the platform's libraries have it.)
        if (const size_t at = files.text(logs + l.number + "_" + l.step + ".json").find("time_units\": \"1ps"); at != std::string::npos) r->to_ns = 1e-3;
        r->stages.push_back(std::move(s));
    }
    // The stages it did not come to.
    const char last = all.empty() ? '0' : all.back().number[0];
    for (char n = static_cast<char>(last + 1); n <= '6'; ++n) {
        FlowStage s;
        s.number = std::string(1, n), s.name = kStages[static_cast<size_t>(n - '1')], s.state = FlowState::kNotRun;
        r->stages.push_back(std::move(s));
    }
    r->over = failed >= 0 || std::ranges::any_of(all, [](const Log& l) { return l.step == "report" && !l.open; });
    if (failed >= 0) r->cause = flow_cause(*r, failed, files.text(r->stages[static_cast<size_t>(failed)].log.substr(r->dir.size() + 1)));
}

// make with the flow's makefile, or a design's settings for it.
bool runs(const std::vector<std::string>& words) {
    return std::ranges::any_of(words, [](const std::string& w) { return w.starts_with("DESIGN_CONFIG=") || w.find("OpenROAD-flow-scripts") != std::string::npos; });
}

// Its flow/ folder on the design's machine: $FLOW_HOME, else where its
// guide has it cloned ("": nowhere).
struct Home {
    std::string flow, missing;
};
Home home_look(const std::string& root, const sdk::Machine& m) {
    Home h;
    std::string env;
    if (m.host.empty()) {
        if (const char* e = std::getenv("FLOW_HOME")) env = e;
    } else {
        fs_run(root, "printf '%s' \"$FLOW_HOME\"", &env, 10'000);
    }
    for (const std::string& dir : {env, m.home + "/OpenROAD-flow-scripts/flow", std::string("/OpenROAD-flow-scripts/flow")})
        if (!dir.empty() && sdk::is_file(m, dir + "/Makefile")) return h.flow = dir, h;
    h.missing = "OpenROAD-flow-scripts is not on " + machine_name(m.host) + " (not in FLOW_HOME, nor ~/OpenROAD-flow-scripts)";
    return h;
}

bool settings(std::string_view text) { return text.find("DESIGN_NAME") != std::string_view::npos && text.find("PLATFORM") != std::string_view::npos; }

void tasks(const std::string& root, const std::vector<FsEntry>& files, std::vector<BuildTask>* out) {
    std::string text;
    if (!std::ranges::any_of(files, [](const FsEntry& e) { return !e.dir && e.name == "config.mk"; }) || !fs_read(root + "/config.mk", &text, 1u << 20) || !settings(text))
        return;
    static sdk::Kept<Home> kept;
    const sdk::Machine m = sdk::machine_of(root);
    const Home h = kept.get(m.host, [&] { return home_look(root, m); });
    const std::string flow = h.flow.empty() ? "$FLOW_HOME" : h.flow;
    const std::string make = "make --file=" + (h.flow.empty() ? flow + "/Makefile" : sh_word(flow + "/Makefile")) + " DESIGN_CONFIG=./config.mk";
    // (env.sh puts its own OpenROAD and yosys on the PATH; it is there where the flow was built with its tools.)
    const std::string env = parent_of(flow) + "/env.sh";
    const std::string setup = !h.flow.empty() && sdk::is_file(m, env) ? ". " + sh_word(env) + " >/dev/null" : std::string();
    const auto add = [&](std::string name, const std::string& cmd) -> BuildTask& {
        BuildTask& t = flow_task("OpenROAD-flow-scripts", std::move(name), cmd, h.missing, out);
        t.setup = setup;
        return t;
    };
    add("ASIC flow", make);
    for (const auto& [name, target] : std::initializer_list<std::pair<const char*, const char*>>{
             {"synthesis", "synth"}, {"floorplan", "floorplan"}, {"placement", "place"}, {"clock tree", "cts"}, {"routing", "route"}})
        add(std::string("ASIC flow, to ") + name, make + " " + target);
    BuildTask& clean = add("Clean", make + " clean_all");
    clean.kind.clear(), clean.lasting = false;
}

}  // namespace

const AsicFlow& orfs_flow() {
    static const AsicFlow f = {"OpenROAD-flow-scripts", {"?_*.log"}, run_of, "logs", first, read, runs, {"config.mk"}, settings, tasks};
    return f;
}

}  // namespace blit
