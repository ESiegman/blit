// "Find the lines that lose precision": which checkers the program's
// machine has is asked first, then one drives as many runs of the program as
// it needs (precision.hpp), on a thread, each a program with no terminal.
// What it found is a tab, rows of the Problems tab, and notes after the
// lines, as long as a line's text is what it was when the program ran.
#include <algorithm>
#include <map>
#include <stop_token>
#include <stop_token>
#include <utility>

#include "appprecision.hpp"
#include "config.hpp"
#include "doc.hpp"
#include "engine.hpp"
#include "finishedruns.hpp"
#include "frame.hpp"
#include "fsio.hpp"
#include "grid.hpp"
#include "json.hpp"
#include "precision.hpp"
#include "remote.hpp"
#include "shell.hpp"
#include "strutil.hpp"
#include "textbox.hpp"
#include "viewtext.hpp"

namespace blit {

namespace {

constexpr u64 kMostRead = 64u << 20;
constexpr u32 kNoteCells = 160;

// A script run to its end on a machine; false (and why) if it could not be.
bool run_step(const std::string& host, const std::string& cwd, const PrecisionStep& step, std::stop_token stop, std::string* out, std::string* why) {
    return engine_script(host, cwd, step.script, step.input, stop, [out](std::string_view line) {
        if (out->size() < kMostRead) out->append(line).push_back('\n');
    }, why);
}

}  // namespace

// What is to be checked: the program, and where.
struct PrecisionFeature::Asked {
    std::string host, program, args, dir;  // (paths as that machine has them)
    std::string root;                      // the project's folder, as blit names it
};

struct PrecisionFeature::Data {
    std::stop_source check;
    bool busy = false;
    std::string started;  // (its first message: gone from the status bar at the end)
    std::string doing;    // (what the run under way says of itself)

    std::shared_ptr<const PrecisionReport> report;
    std::string root;
    std::map<std::string, std::map<u32, std::string>> texts;  // the marked lines' own texts, by file and line
    u64 problems = 0, tab = 0, made = 0;
    std::vector<PrecisionRow> rows;
    RunHandle kept;  // (the check under way, for Recent runs)

    struct Drawn {
        u64 key[6] = {};
        std::vector<std::pair<u64, std::vector<u32>>> lines;
        std::vector<std::string> said;
    };
    Drawn drawn[kMaxViews];  // (a view's own: two may show one document at different lines)
    std::vector<GridNote> view_notes[kMaxViews];
};

PrecisionFeature::PrecisionFeature(BufferAccess& docs, PanelHost& panels, TaskRunner& tasks, Status& status, Workspace& workspace, BuildAccess& build)
    : docs_(docs), panels_(panels), tasks_(tasks), status_(status), workspace_(workspace), build_(build), d_(std::make_unique<Data>()) {
    finished_runs().maker("precision", {.again = [this](const FeedRun& r) { rerun(r); }});
}
PrecisionFeature::~PrecisionFeature() = default;

bool PrecisionFeature::busy() const { return d_->busy; }

// ---- the checker, and its runs

void PrecisionFeature::find(bool choose) {
    if (d_->busy) return status_.notify_act("The precision check is still running: " + d_->doing, 0, "Stop it", [this] { stop(); });
    Asked a;
    std::string program, cwd;
    build_.debug_target(&program, &a.args, &cwd);
    a.args = sh_join(command_words(a.args));  // (the words F5 gives it, for sh)
    if (program.empty()) program = build_.build_program();
    if (program.empty() || program.ends_with(".py") || program.starts_with("-m ")) return status_.notify("No native program to check: choose one in the Debug tab (F5's), or build one");
    if (!build_.run_config_trusted()) return;
    const std::string dir = cwd.empty() ? parent_of(program) : cwd;
    const std::string* open = workspace_.open_folder();
    a.root = open ? *open : dir;
    a.program = program, a.dir = dir;
    std::string there;
    if (split_remote(dir, &a.host, &there)) a.dir = there;
    if (std::string h; split_remote(program, &h, &there)) a.program = there;
    build_.build_first("the precision check", [this, a, choose] { look(a, choose); });
}

void PrecisionFeature::rerun(const FeedRun& r) {
    if (d_->busy) return find(false);  // (which says so)
    json::Doc ask;
    if (!ask.parse(r.ask) || ask.root()["v"].integer() != 1) return status_.notify("How " + r.name + " was made was kept by another blit: start it with \"Find the lines that lose precision\"", 1);
    Asked a;
    a.program = ask.root()["program"].str(), a.args = ask.root()["args"].str(), a.root = ask.root()["root"].str();
    if (!split_remote(r.dir, &a.host, &a.dir)) a.host.clear(), a.dir = r.dir;
    build_.build_first("the precision check", [this, a, with = std::string(ask.root()["checker"].str())] { look(a, false, with); });
}

void PrecisionFeature::look(const Asked& a, bool choose, const std::string& with) {
    if (d_->busy) return;
    std::vector<std::string> folders;
    for (const std::string_view f : str_split(workspace_.config().debug_precision_path, ':'))
        if (const std::string_view t = str_trim(f); !t.empty()) folders.emplace_back(t);
    d_->busy = true, d_->doing = "asking which checkers there are";
    tasks_.host_run(a.host, {"/bin/sh", "-c", precision_probe(folders)}, {}, [this, a, choose, with](int, const std::string& out, const std::string&) {
        d_->busy = false;
        const PrecisionFound found = precision_found(out);
        if (found.tools.empty()) return status_.notify(precision_missing(found, a.host), 1);
        std::vector<const PrecisionChecker*> have;
        for (const PrecisionChecker& c : precision_checkers())
            if (found.tools.contains(c.id)) have.push_back(&c);
        if (!with.empty()) {
            const auto it = std::ranges::find_if(have, [&](const PrecisionChecker* c) { return with == c->id; });
            if (it == have.end()) return status_.notify("The check was made with " + with + ", which is no longer there: \"Find the lines that lose precision\" makes one with what there is", 1);
            return begin(a, **it, found.tools.at(with));
        }
        if (!choose) return begin(a, *have[0], found.tools.at(have[0]->id));
        std::vector<std::string> rows;
        for (const PrecisionChecker* c : have) rows.push_back(std::string(c->name) + "  \xC2\xB7 " + c->tells);
        status_.choose("Check the precision with", std::move(rows), [this, a, have, found](int i) {
            if (i >= 0) begin(a, *have[static_cast<size_t>(i)], found.tools.at(have[static_cast<size_t>(i)]->id));
        });
    });
}

void PrecisionFeature::begin(const Asked& a, const PrecisionChecker& checker, const std::string& valgrind) {
    Data& d = *d_;
    if (d.busy) return;
    d.busy = true, d.doing = "starting";
    const std::string name = checker.name, prefix = a.host.empty() ? std::string() : remote_path(a.host, "");
    d.started = "Checking the precision of " + std::string(path_base(a.program)) + " with " + name + " (it runs many times slower than usual)\xE2\x80\xA6";
    status_.notify(d.started);
    FeedRun feed;
    feed.kind = "check", feed.maker = "precision", feed.name = "Precision of " + std::string(path_base(a.program)) + " (" + name + ")";
    feed.cmd = sh_word(a.program) + (a.args.empty() ? "" : " " + a.args), feed.dir = a.host.empty() ? a.dir : remote_path(a.host, a.dir);
    feed.ask = "{\"v\":1,\"checker\":" + json::quoted(checker.id) + ",\"program\":" + json::quoted(a.program) + ",\"args\":" + json::quoted(a.args) + ",\"root\":" + json::quoted(a.root) + "}";
    d.kept = finished_runs().begin(a.root, std::move(feed));
    std::shared_ptr<PrecisionRun> run = checker.start({valgrind, a.program, a.args});
    JobFacts facts{.name = "Precision check of " + std::string(path_base(a.program)) + " with " + name, .kind = "check", .machine = a.host, .note = d.started};
    facts.progress = [this] { return d_->doing; };
    d.check = tasks_.telling_job(std::move(facts), [this, a, run, name, prefix](std::stop_token stop, const TaskRunner::Tell& tell) -> std::function<void()> {
        std::string why;
        int runs = 0;
        while (!stop.stop_requested()) {
            const std::optional<PrecisionStep> step = run->next();
            if (!step) break;
            tell([this, doing = "run " + std::to_string(++runs) + ", " + step->doing] {
                d_->doing = doing;
                if (d_->tab && panels_.tab_open(d_->tab)) fill();
            });
            std::string out;
            if (!run_step(a.host, a.dir, *step, stop, &out, &why) || !run->take(out, &why)) break;
        }
        if (stop.stop_requested() || !why.empty())
            return [this, name, why = stop.stop_requested() ? std::string() : why] {
                d_->busy = false;
                status_.unnotify(d_->started);
                if (const RunHandle kept = std::exchange(d_->kept, nullptr)) {
                    kept->run.stopped = why.empty(), kept->run.status = -1, kept->run.log = why;
                    if (!why.empty()) kept->run.summary = "not checked: " + why;
                    finished_runs().end(kept);
                }
                if (why.empty()) status_.notify("The precision check was stopped");
                else status_.notify(name + " could not check the program: " + why, 1);
                if (d_->tab && panels_.tab_open(d_->tab)) fill();
            };
        PrecisionReport r = run->report();
        r.checker = name, r.program = a.program;
        // (Files are looked for in the project, on its machine.)
        std::string listed, there = a.root, host;
        if (const std::vector<std::string> names = precision_files(r); !names.empty()) {
            if (std::string t; split_remote(a.root, &host, &t)) there = t;
            std::string found;
            run_step(a.host, there, {precision_find(names), {}, {}}, stop, &found, &why);  // (none found: the names stay as they are)
            // (Named by the folder as blit has it: it may be a link's.)
            for (const std::string_view l : str_split(found, '\n'))
                if (l.starts_with("./")) listed += there + std::string(l.substr(1)) + "\n";
        }
        precision_places(&r, listed, prefix, [](const std::string& path) {
            std::string text;
            fs_read(path, &text, kMostRead);
            return text;
        });
        std::map<std::string, std::map<u32, std::string>> texts;
        const auto keep = [&](const PrecisionPlace& p) {
            if (p.line && p.file.find('/') != std::string::npos) texts[p.file][p.line];
        };
        for (const PrecisionLoss& l : r.losses) keep(l.at);
        for (const PrecisionResult& x : r.results) keep(x.at);
        for (auto& [path, lines] : texts) {
            std::string text;
            if (!fs_read(path, &text, kMostRead)) continue;
            const std::vector<std::string_view> all = str_split(text, '\n');
            for (auto& [line, own] : lines)
                if (line <= all.size()) own = str_trim(all[line - 1]);
        }
        return [this, r = std::move(r), texts = std::move(texts), root = a.root]() mutable {
            d_->busy = false, d_->root = root, d_->texts = std::move(texts);
            status_.unnotify(d_->started);
            take(std::move(r));
        };
    });
}

void PrecisionFeature::stop() {
    if (!d_->busy) return status_.notify("No precision check is running");
    d_->check.request_stop();
}

void PrecisionFeature::take(PrecisionReport report) {
    Data& d = *d_;
    const std::string said = precision_headline(report);
    const bool bad = !report.losses.empty() || !report.results.empty();
    if (const RunHandle kept = std::exchange(d.kept, nullptr)) {
        ViewText t;
        std::vector<PrecisionRow> rows;
        precision_text(&t, &rows, report, d.root, [](const PrecisionPlace&) { return std::string(); });
        kept->run.status = bad ? 1 : 0, kept->run.summary = said, kept->run.log = std::move(t.text);
        finished_runs().end(kept);
    }
    panels_.problems(&d.problems, "Precision (" + report.checker + ")", precision_problems(report));
    d.report = std::make_shared<const PrecisionReport>(std::move(report));
    ++d.made;
    if (d.tab && panels_.tab_open(d.tab)) fill();
    if (bad) status_.notify_act(said, 1, "Show them", [this] { show(); });
    else status_.notify_act(said, 0, "Show the report", [this] { show(); });
    status_.redraw();
}

// ---- the report's tab

void PrecisionFeature::show() {
    if (!d_->report && !d_->busy) return status_.notify("No precision check has been made yet: \"Find the lines that lose precision\" makes one");
    panels_.view_open(&d_->tab, "Precision");
    fill();
}

void PrecisionFeature::fill() {
    Data& d = *d_;
    ViewText t;
    d.rows.clear();
    if (d.busy) t.put("Checking: ", 3), t.put(d.doing), t.end(), t.end(), d.rows.resize(2);
    if (d.report)
        precision_text(&t, &d.rows, *d.report, d.root, [&](const PrecisionPlace& p) {
            const auto file = d.texts.find(p.file);
            if (file == d.texts.end()) return std::string();
            const auto line = file->second.find(p.line);
            return line == file->second.end() ? std::string() : line->second;
        });
    panels_.view_fill(d.tab, std::move(t.text), std::move(t.off), std::move(t.style), -1, 0);
}

bool PrecisionFeature::key(const SDL_KeyboardEvent& k) {
    Data& d = *d_;
    if ((k.key != SDLK_RETURN && k.key != SDLK_KP_ENTER) || k.mod & (SDL_KMOD_CTRL | SDL_KMOD_ALT | SDL_KMOD_GUI | SDL_KMOD_SHIFT)) return false;
    if (!d.tab || !d.report || !panels_.tab_in_front(d.tab) || !panels_.view_keys()) return false;
    const i64 line = panels_.tab_cursor_line(d.tab);
    if (line < 0 || static_cast<size_t>(line) >= d.rows.size()) return false;
    const PrecisionRow row = d.rows[static_cast<size_t>(line)];
    if (row.loss < 0 && row.result < 0) return false;
    panels_.key_taken();
    if (row.loss >= 0) go(d.report->losses[static_cast<size_t>(row.loss)].at);
    else causes(static_cast<size_t>(row.result));
    status_.redraw();
    return true;
}

// ---- from a result to its cause

void PrecisionFeature::go(const PrecisionPlace& p) {
    if (p.file.find('/') == std::string::npos || !p.line) return status_.notify(precision_at(p) + " is not in the project: its source was not found");
    docs_.go_to(p.file, p.line, 1);
}

void PrecisionFeature::causes(size_t result) {
    const std::shared_ptr<const PrecisionReport> r = d_->report;
    std::vector<PrecisionPlace> places;
    std::vector<std::string> rows;
    for (const size_t c : r->results[result].causes) {
        const PrecisionLoss& l = r->losses[c];
        if (std::ranges::any_of(places, [&](const PrecisionPlace& p) { return p.file == l.at.file && p.line == l.at.line; })) continue;
        places.push_back(l.at);
        rows.push_back(precision_at(l.at) + "  \xC2\xB7 " + precision_words(l));
    }
    if (places.empty()) return status_.notify("No single operation was found to cause this result");
    if (places.size() == 1) return go(places[0]);
    status_.choose("It lost precision at", std::move(rows), [this, places](int i) {
        if (i >= 0) go(places[static_cast<size_t>(i)]);
    });
}

void PrecisionFeature::follow() {
    const std::shared_ptr<const PrecisionReport> r = d_->report;
    if (!r) return status_.notify("No precision check has been made yet: \"Find the lines that lose precision\" makes one");
    if (r->results.empty()) return status_.notify("No result was found to be spoiled");
    // The results of the line at the cursor; else any of them.
    const std::string path = full_path(docs_.front_path());
    const u32 line = static_cast<u32>(docs_.front_cursor_line() + 1);
    std::vector<size_t> which;
    for (size_t i = 0; i < r->results.size(); ++i)
        if (r->results[i].at.line == line && r->results[i].at.file == path) which.push_back(i);
    if (which.empty())
        for (size_t i = 0; i < r->results.size(); ++i) which.push_back(i);
    if (which.size() == 1) return causes(which[0]);
    std::vector<std::string> rows;
    for (const size_t i : which) rows.push_back(precision_named(r->results[i]) + (r->results[i].at.line ? "  \xC2\xB7 " + precision_at(r->results[i].at) : std::string()));
    status_.choose("Follow back", std::move(rows), [this, r, which](int i) {
        if (i >= 0 && d_->report == r) causes(which[static_cast<size_t>(i)]);
    });
}

// ---- after the lines

void PrecisionFeature::marks(FrameDesc& fd, Font& font) {
    Data& d = *d_;
    if (!d.report) return;
    for (u32 vi = 0; vi < fd.view_count && vi < kMaxViews; ++vi) {
        GridSpec& g = fd.views[vi].grid;
        const Doc* doc = docs_.find_doc(g.doc);
        if (!doc || doc->ed.path.empty()) continue;
        const std::string path = is_remote(doc->ed.path) ? doc->ed.path : full_path(doc->ed.path);
        const auto texts = d.texts.find(path);
        if (texts == d.texts.end()) continue;
        Data::Drawn& dr = d.drawn[vi];
        const Buffer& buf = doc->ed.buf;
        const u64 key[6] = {doc->id, d.made, doc->ed.revision(), g.top_line, g.bottom(), font.generation()};
        if (!std::equal(std::begin(key), std::end(key), std::begin(dr.key))) {
            std::copy(std::begin(key), std::end(key), std::begin(dr.key));
            dr.lines.clear(), dr.said.clear();
            for (const auto& [line, own] : texts->second) {
                const u64 l = line - 1;
                if (l < g.top_line || l >= g.bottom() || l >= buf.line_count()) continue;
                const u64 start = buf.line_start(l);
                if (own.empty() || str_trim(buf.text(start, doc->ed.line_end(l) - start)) != own) continue;  // (changed since it ran)
                const std::string said = precision_note(*d.report, path, line);
                TextBox box;
                box.resize(std::min<u32>(width_of(said), kNoteCells), 1);
                box.put(font, 0, 0, said, kInkDiagnostic + 1);
                dr.lines.emplace_back(l, std::move(box.cells));
                dr.said.push_back(std::to_string(line) + ": " + said);
            }
        }
        if (dr.lines.empty()) continue;
        std::vector<GridNote>& out = d.view_notes[vi];
        out.assign(g.notes.begin(), g.notes.end());
        const size_t had = out.size();
        for (const auto& [l, cells] : dr.lines) {
            if (std::any_of(out.begin(), out.begin() + static_cast<std::ptrdiff_t>(had), [&](const GridNote& n) { return n.after(l); })) continue;
            out.push_back({l, doc->ed.col_between(buf.line_start(l), doc->ed.line_end(l)) + 3, cells.data(), static_cast<u32>(cells.size())});
        }
        g.notes = out;
    }
}

std::string PrecisionFeature::dump(const std::string& what) {
    std::string s = "none";
    if (what == "precisionnotes") {
        const auto at = std::ranges::find_if(d_->drawn, [&](const Data::Drawn& v) { return v.key[0] == docs_.front_id() && !v.said.empty(); });
        if (at != std::end(d_->drawn)) {
            s.clear();
            for (const std::string& t : at->said) s += (s.empty() ? "" : "|") + t;
        }
    } else if (d_->tab && panels_.tab_open(d_->tab)) {
        s = panels_.tab_text(d_->tab);
        std::ranges::replace(s, '\n', '|');
    }
    return s;
}

}  // namespace blit
