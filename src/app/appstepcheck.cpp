// "Find the first step whose result changes": the command is run by one
// script (stepcheck.hpp), on a thread, on the project's machine; what it
// found is a tab, and a row of the Problems tab at the step's place.
#include "appstepcheck.hpp"

#include <algorithm>
#include <stop_token>
#include <stop_token>
#include <utility>

#include "arraycmp.hpp"
#include "engine.hpp"
#include "finishedruns.hpp"
#include "fsio.hpp"
#include "json.hpp"
#include "remote.hpp"
#include "stepcheck.hpp"
#include "strutil.hpp"
#include "viewtext.hpp"

namespace blit {

struct StepCheckFeature::Data {
    std::stop_source run;
    bool busy = false;
    std::string started;             // (its first message: gone from the status bar at the end)
    std::string doing;               // (what the run under way says of itself)
    std::string command;             // (what was typed last)
    std::string runs = "10";
    std::string root;                // the project's folder, as blit names it
    std::shared_ptr<StepsReport> report;
    u64 problems = 0, tab = 0;
    std::vector<StepsRow> rows;
    RunHandle kept;  // (the runs under way, for Recent runs)
};

StepCheckFeature::StepCheckFeature(BufferAccess& docs, PanelHost& panels, TaskRunner& tasks, Status& status, Workspace& workspace, BuildAccess& build)
    : docs_(docs), panels_(panels), tasks_(tasks), status_(status), workspace_(workspace), build_(build), d_(std::make_unique<Data>()) {
    finished_runs().maker("steps", {.again = [this](const FeedRun& r) { rerun(r); }});
}
StepCheckFeature::~StepCheckFeature() = default;

bool StepCheckFeature::busy() const { return d_->busy; }

void StepCheckFeature::find() {
    Data& d = *d_;
    if (d.busy) return status_.notify_act("The command is still being run: " + d.doing, 0, "Stop it", [this] { stop(); });
    if (workspace_.build_root().empty()) return status_.notify("No folder open", 1);
    std::string typed = d.command;
    if (typed.empty()) {  // (the program the Debug tab would start)
        std::string program, args, cwd, there, host;
        build_.debug_target(&program, &args, &cwd);
        if (split_remote(program, &host, &there)) program = there;
        if (!program.empty()) typed = (program.ends_with(".py") ? "python3 " : "") + program + (args.empty() ? "" : " " + args);
    }
    status_.ask("The command to run again and again", typed, [this](const std::string& command) {
        if (str_trim(command).empty() || !build_.run_config_trusted()) return;
        status_.ask("How many times", d_->runs, [this, command](const std::string& runs) -> std::string {
            StepsAsk ask{std::string(str_trim(command)), 0};
            std::string why;
            if (!steps_runs_parse(runs, &ask.runs, &why)) return why;
            d_->command = ask.command, d_->runs = runs;
            build_.build_first("the runs", [this, ask] { begin(workspace_.build_root(), ask); });
            return {};
        });
    });
}

void StepCheckFeature::rerun(const FeedRun& r) {
    if (d_->busy) return find();  // (which says so)
    json::Doc asked;
    StepsAsk ask{r.cmd, 0};
    std::string why;
    if (!asked.parse(r.ask) || asked.root()["v"].integer() != 1 || !steps_runs_parse(std::to_string(asked.root()["runs"].integer()), &ask.runs, &why))
        return status_.notify("How " + r.name + " was made was kept by another blit: start it with \"Find the first step whose result changes\"", 1);
    build_.build_first("the runs", [this, ask, root = r.dir] { begin(root, ask); });
}

void StepCheckFeature::begin(const std::string& root, const StepsAsk& ask) {
    Data& d = *d_;
    if (d.busy) return;
    d.busy = true, d.doing = "starting", d.root = root;
    std::string host;
    if (std::string t; !split_remote(root, &host, &t)) host.clear();
    FeedRun run;
    run.kind = "check", run.maker = "steps", run.name = "Steps of " + ask.command, run.cmd = ask.command;
    run.ask = "{\"v\":1,\"runs\":" + std::to_string(ask.runs) + "}";
    d.kept = finished_runs().begin(root, std::move(run));
    d.started = "Running the command " + std::to_string(ask.runs) + " times, each step's result compared\xE2\x80\xA6";
    status_.notify(d.started);
    std::string there = d.root;
    if (std::string h, t; split_remote(d.root, &h, &t)) there = t;
    JobFacts facts{.name = "Step check, " + std::to_string(ask.runs) + " runs", .kind = "check", .machine = host, .note = d.started};
    facts.progress = [this] { return d_->doing; };
    facts.waits = {"results compared step by step"};
    d.run = tasks_.telling_job(std::move(facts), [this, ask, host, there](std::stop_token stop, const TaskRunner::Tell& tell) -> std::function<void()> {
        StepsReader reader;
        std::string why;
        const bool ran = engine_script(host, there, steps_script(ask), std::string(steps_library()), stop, [&](std::string_view l) {
            if (reader.line(l))
                tell([this, doing = reader.doing()] {
                    d_->doing = doing;
                    if (d_->tab && panels_.tab_open(d_->tab)) fill();
                });
        }, &why);
        StepsReport r = reader.report(ask);
        if (!host.empty())
            for (StepPlace& p : r.places) p.file = remote_path(host, p.file);
        return [this, ran, why, host, r = std::move(r)]() mutable {
            d_->busy = false;
            status_.unnotify(d_->started);
            if (!ran) {
                if (const RunHandle kept = std::exchange(d_->kept, nullptr)) {
                    kept->run.stopped = why.empty(), kept->run.status = -1, kept->run.log = why;
                    if (!why.empty()) kept->run.summary = "not run: " + why;
                    finished_runs().end(kept);
                }
                status_.notify(why.empty() ? "The runs were stopped" : why, why.empty() ? 0 : 1);
                if (d_->tab && panels_.tab_open(d_->tab)) fill();
                return;
            }
            if (!host.empty())
                for (StepBuffer& b : r.buffers) {
                    if (b.first_file.empty()) continue;
                    b.first_file = remote_path(host, b.first_file), b.other_file = remote_path(host, b.other_file);
                }
            take(std::move(r));
        };
    });
}

void StepCheckFeature::stop() {
    if (!d_->busy) return status_.notify("No command is being run again and again");
    d_->run.request_stop();
}

void StepCheckFeature::take(StepsReport report) {
    Data& d = *d_;
    const std::string said = steps_headline(report);
    const bool bad = !report.error.empty() || report.what != StepsReport::kSame;
    if (const RunHandle kept = std::exchange(d.kept, nullptr)) {
        ViewText t;
        std::vector<StepsRow> rows;
        steps_text(&t, &rows, report, d.root);
        kept->run.status = bad ? 1 : 0, kept->run.summary = said, kept->run.log = std::move(t.text);
        finished_runs().end(kept);
    }
    panels_.problems(&d.problems, "Repeatability", steps_problems(report, d.root));
    d.report = std::make_shared<StepsReport>(std::move(report));
    if (d.tab && panels_.tab_open(d.tab)) fill();
    status_.notify_act(said, bad ? 1 : 0, "Show the report", [this] { show(); });
    status_.redraw();
}

// ---- the report's tab

void StepCheckFeature::show() {
    if (!d_->report && !d_->busy) return status_.notify("No results have been compared yet: \"Find the first step whose result changes\xE2\x80\xA6\" does");
    panels_.view_open(&d_->tab, "Repeatability");
    fill();
}

void StepCheckFeature::fill() {
    Data& d = *d_;
    ViewText t;
    d.rows.clear();
    if (d.busy) t.put("Running: ", 3), t.put(d.doing), t.end(), t.end(), d.rows.resize(2);
    if (d.report) steps_text(&t, &d.rows, *d.report, d.root);
    panels_.view_fill(d.tab, std::move(t.text), std::move(t.off), std::move(t.style), -1, 0);
}

bool StepCheckFeature::key(const SDL_KeyboardEvent& k) {
    Data& d = *d_;
    const bool enter = k.key == SDLK_RETURN || k.key == SDLK_KP_ENTER;
    if ((!enter && k.key != SDLK_T) || k.mod & (SDL_KMOD_CTRL | SDL_KMOD_ALT | SDL_KMOD_GUI | SDL_KMOD_SHIFT)) return false;
    if (!d.tab || !d.report || !panels_.tab_in_front(d.tab) || !panels_.view_keys()) return false;
    const i64 line = panels_.tab_cursor_line(d.tab);
    if (line < 0 || static_cast<size_t>(line) >= d.rows.size()) return false;
    const StepsRow row = d.rows[static_cast<size_t>(line)];
    if (enter && row.place >= 0) {
        const StepPlace& p = d.report->places[static_cast<size_t>(row.place)];
        panels_.key_taken();
        docs_.go_to(p.file, p.line, 1);
    } else if (row.buffer >= 0) {
        StepBuffer& b = d.report->buffers[static_cast<size_t>(row.buffer)];
        if (!b.bytes) return false;
        panels_.key_taken();
        if (enter) {
            compare(static_cast<size_t>(row.buffer));
        } else {
            const std::vector<std::string>& all = steps_types();
            const size_t at = static_cast<size_t>(std::ranges::find(all, b.type) - all.begin());
            steps_read_as(&b, all[(at + 1) % all.size()]);
            fill();
        }
    } else {
        return false;
    }
    status_.redraw();
    return true;
}

void StepCheckFeature::compare(size_t buffer) {
    const StepBuffer& b = d_->report->buffers[buffer];
    std::string first, other, why;
    if (!fs_read(b.first_file, &first, 1ull << 31) || !fs_read(b.other_file, &other, 1ull << 31)) return status_.notify("The two contents are no longer there: " + b.first_file, 1);
    NumArray x, y;
    ArrayTolerance exact;
    exact.rtol = 0, exact.atol = 0;
    ArrayDiff diff;
    if (!array_read(b.first_file, first, b.type, &x, &why) || !array_read(b.other_file, other, b.type, &y, &why) || !array_compare(x, y, exact, &diff, &why)) return status_.notify(why, 1);
    panels_.open_page("Compare: buffer " + std::to_string(b.ordinal), array_compare_markdown("one run", x, "another", y, exact, diff));
}

std::string StepCheckFeature::dump() const {
    if (!d_->tab || !panels_.tab_open(d_->tab)) return "none";
    std::string s = panels_.tab_text(d_->tab);
    std::ranges::replace(s, '\n', '|');
    return s;
}

}  // namespace blit
