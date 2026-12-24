// Power from a simulation's activity.
//
// "Estimate power from activity" takes the waves in front (a stretch of
// them, where one is chosen), or a simulator's own SAIF file in front, else
// the waves in use, else what a simulation in the project wrote last; and
// the design as built: a tool of power_tools() (poweractivity.hpp) says
// which files it reads one from (asked which, where there are several). On
// a worker the waves are written as SAIF (saif.hpp), with the script that
// has the tool read both and report; the tool then runs as a build does, in
// the output terminal, and what it reports is on the task's row and in the
// Docs tab as any FPGA build's results are (appfpgaresults.cpp), the page
// opened as it ends.
#include "apppoweract.hpp"

#include <unistd.h>

#include <algorithm>
#include <shared_mutex>
#include <unordered_map>
#include <utility>
#include <vector>

#include "appfpgaresults.hpp"
#include "build.hpp"
#include "doc.hpp"
#include "fsio.hpp"
#include "missing.hpp"
#include "poweractivity.hpp"
#include "projenv.hpp"
#include "remote.hpp"
#include "saif.hpp"
#include "shell.hpp"
#include "simrun.hpp"
#include "wave.hpp"
#include "wavedump.hpp"
#include "wavetabs.hpp"

namespace blit {

namespace {

constexpr u64 kMostSaif = u64{1} << 30;
constexpr size_t kMostScripts = 200;  // Tcl files looked into
const char* const kTask = "Power from activity";

bool saif_file(std::string_view name) { return name.ends_with(".saif"); }
bool activity_file(std::string_view name) { return saif_file(name) || name.ends_with(".vcd") || name.ends_with(".fst"); }

// A path as the machine it is on names it.
std::string there(const std::string& path) {
    std::string host, at;
    return split_remote(path, &host, &at) ? at : path;
}

}  // namespace

struct PowerActivityFeature::Job {
    std::string root;
    std::string activity;       // the waves or the SAIF file, its whole path ("": the last written is looked for)
    bool stretch = false;       // a part of the waves
    u64 from = 0, to = 0;
    struct Design {
        const PowerTool* tool;
        std::string path, text;  // (from the root; the script's text)
    };
    std::vector<Design> designs;
    Design design;               // the one chosen
    std::string why;             // what went wrong
    std::string cmd;
    u64 left_out = 0;

    // The project's activity files and what may be a design, the newest first.
    std::vector<SimDump> files() const {
        if (!is_remote(root))
            return files_written_here(root, 0, [](std::string_view name) {
                return activity_file(name) || std::ranges::any_of(power_tools(), [&](const PowerTool& t) { return name.ends_with(t.ends); });
            });
        std::vector<SimDump> all;
        std::vector<std::string> names{"*.saif", "*.vcd", "*.fst"};
        for (const PowerTool& t : power_tools()) names.push_back("*" + std::string(t.ends));
        for (const std::string& n : names) {
            std::string out;
            if (fs_run(root, files_written_command(-1, {n}), &out, 20'000))
                for (SimDump& d : sim_find_read(out, -1)) all.push_back(std::move(d));
        }
        std::ranges::stable_sort(all, std::ranges::greater{}, &SimDump::when);
        return all;
    }

    void find() {
        const std::vector<SimDump> all = files();
        if (activity.empty()) {
            const auto newest = std::ranges::find_if(all, [](const SimDump& d) { return activity_file(d.path); });
            if (newest == all.end()) return void(why = "No simulation's waves (.vcd, .fst) or activity (.saif) in the project: run its simulation first");
            activity = root + "/" + newest->path;
        }
        std::string wants;
        for (const PowerTool& tool : power_tools()) {
            wants += (wants.empty() ? "" : ", or ") + std::string(tool.what);
            std::vector<PowerDesign> found;
            std::unordered_map<std::string, std::string> texts;
            for (const SimDump& d : all) {
                if (!d.path.ends_with(tool.ends)) continue;
                if (tool.is) {
                    std::string text;
                    if (texts.size() >= kMostScripts || !fs_read(root + "/" + d.path, &text, 1u << 20) || !tool.is(text)) continue;
                    texts.emplace(d.path, std::move(text));
                }
                found.push_back({d.path, d.when});
            }
            for (PowerDesign& d : power_designs(tool, std::move(found))) {
                std::string text = tool.is ? std::move(texts[d.path]) : std::string();
                designs.push_back({&tool, std::move(d.path), std::move(text)});
            }
        }
        if (designs.empty()) why = "No built design to estimate the power of: " + wants;
    }

    void write(std::stop_token stop) {
        const PowerTool& tool = *design.tool;
        std::string host, at, out;
        split_remote(root, &host, &at);
        const std::string program(tool.program);
        if (!fs_run(root, project_env_exports(project_env(root).vars) + "command -v " + program + " >/dev/null 2>&1 || echo blit-none", &out) || out.starts_with("blit-none"))
            return void(why = not_installed(program, host) + ": " + std::string(tool.name) + " estimates the power of " + design.path);
        PowerAsk ask;
        const std::string dir = project_state(root, "power");
        std::string err;
        if (!fs_mkdirs(dir, &err)) return void(why = "Could not make " + dir + ": " + err);
        const std::string leaf = activity.starts_with(root + "/") ? activity.substr(root.size() + 1) : activity.substr(activity.rfind('/') + 1);
        ask.of = leaf;
        std::string saif = activity;
        if (saif_file(activity)) {
            std::string text;
            if (!fs_read_whole(activity, &text, &err, kMostSaif, stop)) return void(why = "Could not read " + leaf + ": " + err);
            ask.scopes = saif_scopes(text);
            if (ask.scopes.empty()) return void(why = leaf + " has no instances in it: is it a SAIF file?");
        } else {
            const std::shared_ptr<const Wave> w = wave_dump_read(activity, stop, &err);
            if (!w) return void(why = "Could not read " + leaf + ": " + err);
            SaifAsk of{w->start, w->end, tool.plain_names};
            if (stretch) of.from = std::max(from, w->start), of.to = std::min(to, w->end);
            SaifText text;
            if (!saif_write(*w, of, &text, &err)) return void(why = "No activity from " + leaf + ": " + err);
            saif = dir + "/activity.saif";
            if (!fs_write(saif, text.text, &err)) return void(why = "Could not write " + saif + ": " + err);
            ask.scopes = std::move(text.scopes);
            ask.of += ", " + w->time_text(of.from) + " to " + w->time_text(of.to);
            left_out = text.left_out;
        }
        ask.saif = there(saif);
        ask.design = there(root + "/" + design.path);
        ask.folder = there(tool.is ? power_script_folder(design.text, root + "/" + design.path, root, [](const std::string& f) { return fs_kind(f) == 1; }) : root);
        const std::string script = dir + "/estimate.tcl";
        if (!fs_write(script, tool.script(ask), &err)) return void(why = "Could not write " + script + ": " + err);
        cmd = tool.command(sh_word(there(script)));
    }
};

void PowerActivityFeature::on_worker(std::shared_ptr<Job> job, void (*work)(Job&, std::stop_token), std::function<void(std::shared_ptr<Job>)> then) {
    working_ = true;
    auto run = [this, job, work, then = std::move(then)](std::stop_token stop) -> std::function<void()> {
        work(*job, stop);
        return [this, job, then] {
            working_ = false;
            if (!job->why.empty()) return status_.notify(job->why, 1);
            then(job);
        };
    };
    if (!is_remote(job->root)) return tasks_.job(std::move(run));
    if (!tasks_.remote_errand(std::move(run))) working_ = false;
}

// "Estimate power from activity".
void PowerActivityFeature::estimate() {
    if (working_) return status_.notify("The activity is still being worked out");
    auto job = std::make_shared<Job>();
    job->root = workspace_.build_root();
    if (job->root.empty()) return status_.notify("Open the design's folder first", 1);
    Doc* const d = docs_.front_doc();
    WaveView* v = d ? d->wave.get() : nullptr;
    if (d && !v && saif_file(d->ed.path)) job->activity = full_path(d->ed.path);
    else if (!v) v = hdl_tools_.wave_in_use(nullptr);
    if (v && !WaveTabs::is_csv_path(WaveTabs::path(*v))) {
        job->activity = WaveTabs::path(*v);
        const auto [from, to] = WaveTabs::stretch(*v);
        if (const std::shared_ptr<const Wave> w = WaveTabs::dump(*v)) {
            const std::shared_lock lock(w->mu);
            job->stretch = to > from && (from > w->start || to < w->end);
        }
        job->from = from, job->to = to;
    }
    on_worker(std::move(job), [](Job& j, std::stop_token) { j.find(); }, [this](std::shared_ptr<Job> j) { found(std::move(j)); });
}

void PowerActivityFeature::found(std::shared_ptr<Job> job) {
    if (job->designs.size() == 1) return write(std::move(job), 0);
    std::vector<std::string> items;
    for (const Job::Design& d : job->designs) items.push_back(d.path + "  (" + std::string(d.tool->name) + ")");
    status_.choose("Estimate the power of which design?", std::move(items), [this, job](int i) {
        if (i >= 0 && static_cast<size_t>(i) < job->designs.size()) write(job, static_cast<size_t>(i));
    });
}

void PowerActivityFeature::write(std::shared_ptr<Job> job, size_t design) {
    job->design = job->designs[design];
    status_.notify("Working out the activity in " + job->activity.substr(job->activity.rfind('/') + 1));
    on_worker(std::move(job), [](Job& j, std::stop_token stop) { j.write(stop); }, [this](std::shared_ptr<Job> j) {
        if (j->left_out) status_.notify(std::to_string(j->left_out) + " nets are left out for names " + std::string(j->design.tool->name) + " cannot read: it works theirs out from the rest");
        BuildTask t;
        t.name = kTask;
        t.kind = "synthesis";
        t.cmd = j->cmd;
        results_.open_when_read(kTask);
        build_.run_task(j->root, t.cmd, t);
    });
}

}  // namespace blit
