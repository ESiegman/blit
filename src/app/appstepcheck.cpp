// "Find the first step whose result changes": the command is run by one
// script (stepcheck.hpp), on a thread, on the project's machine; what it
// found is a tab, and a row of the Problems tab at the step's place.
#include "appstepcheck.hpp"

#include <algorithm>
#include <stop_token>
#include <thread>
#include <utility>

#include "arraycmp.hpp"
#include "engine.hpp"
#include "fsio.hpp"
#include "mainqueue.hpp"
#include "remote.hpp"
#include "stepcheck.hpp"
#include "strutil.hpp"
#include "viewtext.hpp"

namespace blit {

struct StepCheckFeature::Data {
    std::shared_ptr<bool> here = std::make_shared<bool>(true);  // (gone with the feature: what a thread posts late is dropped)
    std::jthread thread;
    bool busy = false;
    std::string started;             // (its first message: gone from the status bar at the end)
    std::string doing;               // (what the run under way says of itself)
    std::string command;             // (what was typed last)
    std::string runs = "10";
    std::string root;                // the project's folder, as blit names it
    std::shared_ptr<StepsReport> report;
    u64 problems = 0, tab = 0;
    std::vector<StepsRow> rows;
};

StepCheckFeature::StepCheckFeature(BufferAccess& docs, PanelHost& panels, TaskRunner& tasks, Status& status, Workspace& workspace, BuildAccess& build)
    : docs_(docs), panels_(panels), tasks_(tasks), status_(status), workspace_(workspace), build_(build), d_(std::make_unique<Data>()) {}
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
        status_.ask("How many times", d_->runs, [this, command](const std::string& runs) {
            StepsAsk ask{std::string(str_trim(command)), 0};
            std::string why;
            if (!steps_runs_parse(runs, &ask.runs, &why)) return status_.notify(why, 1);
            d_->command = ask.command, d_->runs = runs;
            build_.build_first("the runs", [this, ask] {
                std::string host;
                d_->root = workspace_.build_root();
                if (std::string there; !split_remote(d_->root, &host, &there)) host.clear();
                begin(host, ask);
            });
        });
    });
}

void StepCheckFeature::begin(const std::string& host, const StepsAsk& ask) {
    Data& d = *d_;
    if (d.busy) return;
    d.busy = true, d.doing = "starting";
    d.started = "Running the command " + std::to_string(ask.runs) + " times, each step's result compared\xE2\x80\xA6";
    status_.notify(d.started);
    std::string there = d.root;
    if (std::string h, t; split_remote(d.root, &h, &t)) there = t;
    d.thread = std::jthread([this, ask, host, there, here = std::weak_ptr<bool>(d.here), main = tasks_.main_queue().handle()](std::stop_token stop) {
        const auto on_main = [&](std::move_only_function<void()> work) {
            main.post([here, work = std::move(work)]() mutable {
                if (here.lock()) work();
            });
        };
        StepsReader reader;
        std::string why;
        const bool ran = engine_script(host, there, steps_script(ask), std::string(steps_library()), stop, [&](std::string_view l) {
            if (reader.line(l))
                on_main([this, doing = reader.doing()] {
                    d_->doing = doing;
                    if (d_->tab && panels_.tab_open(d_->tab)) fill();
                });
        }, &why);
        StepsReport r = reader.report(ask);
        if (!host.empty())
            for (StepPlace& p : r.places) p.file = remote_path(host, p.file);
        on_main([this, ran, why, host, r = std::move(r)]() mutable {
            d_->busy = false;
            status_.unnotify(d_->started);
            if (!ran) {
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
        });
    });
}

void StepCheckFeature::stop() {
    if (!d_->busy) return status_.notify("No command is being run again and again");
    d_->thread.request_stop();
}

void StepCheckFeature::take(StepsReport report) {
    Data& d = *d_;
    const std::string said = steps_headline(report);
    const bool bad = !report.error.empty() || report.what != StepsReport::kSame;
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
