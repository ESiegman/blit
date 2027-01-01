// "Check the specification": the file in front, or the module its
// configuration is of, read with a checker of its language (spec.hpp), a
// program of the machine it is on. Its text is read for errors as it is
// opened and saved; checked, on a thread, when asked. What was found is a
// tab, its steps gone to and its run drawn from there.
#include <algorithm>
#include <map>
#include <set>
#include <stop_token>
#include <utility>

#include "appspec.hpp"
#include "config.hpp"
#include "diagramtab.hpp"
#include "doc.hpp"
#include "docsaccess.hpp"
#include "engine.hpp"
#include "finishedruns.hpp"
#include "fsio.hpp"
#include "frame.hpp"
#include "install.hpp"
#include "json.hpp"
#include "look.hpp"
#include "process.hpp"
#include "remote.hpp"
#include "shell.hpp"
#include "spec.hpp"
#include "strutil.hpp"
#include "syntax.hpp"
#include "textbox.hpp"
#include "viewtext.hpp"

namespace blit {

namespace {

constexpr u64 kMostRead = 64u << 20;

// A script run to its end on a machine, each line of it heard; false (and
// why) if it could not be.
bool run_script(const std::string& host, const std::string& cwd, const std::string& script, std::stop_token stop, const std::function<void(std::string_view)>& heard, std::string* out, std::string* why) {
    EngineSpec spec;
    spec.host = host, spec.cwd = cwd;
    spec.argv = {"/bin/sh", "-c", script};
    EngineSaid said = engine_say(std::move(spec), stop, {.most = kMostRead, .heard = [&](std::string_view line, Engine::Stream s) {
        if (s == Engine::kOut && heard) heard(line);
    }});
    *out = std::move(said.out);
    if (!said.exit.started) *why = said.exit.error.empty() ? "sh did not start" : said.exit.error;
    return said.ran();
}

bool is_config(std::string_view path) { return path.ends_with(".cfg"); }

}  // namespace

// What is to be checked, and how.
struct SpecFeature::Asked {
    std::string front, language;  // the file in front, as blit names it
    std::string file, config;     // the specification and its configuration ("" none)
    std::string host;
    SpecAsk ask;                  // (its paths as that machine has them)
    const SpecChecker* checker = nullptr;
};

struct SpecFeature::Data {
    std::stop_source check;
    bool busy = false;
    std::string started;  // (its first message: gone from the status bar at the end)
    std::string doing;    // (what the checker says of how far it is)

    // How each file was checked last, so that it is again.
    struct Choice {
        std::string checker, way;
        std::vector<std::string> names;
    };
    std::map<std::string, Choice> chosen;
    std::map<std::string, std::map<std::string, SpecTool>> tools;  // by machine, as last asked

    std::shared_ptr<const SpecReport> report;
    Shown of;             // what it is of: the specification, or a configuration, it was asked for in
    std::string why;      // (nothing was checked: the reason)
    int property = -1;    // whose run is shown
    bool all = false;
    std::vector<SpecRow> rows;
    u64 tab = 0, output = 0, drawn = 0, theme = 0;
    std::string drawn_of;  // the property the diagram tab is of
    u64 problems = 0;      // what failed, in the Problems list
    std::map<std::string, u64> faults;  // the errors in a file's text, there too

    RunHandle kept;  // (the check under way, for Recent runs)

    u64 front = 0;               // the document last seen in front
    std::set<std::string> seen;  // the files read for errors since they were opened
    std::map<std::string, u64> looks;  // the last look at each: an older one's end is dropped
    int looking = 0;
};

SpecFeature::SpecFeature(BufferAccess& docs, PanelHost& panels, TaskRunner& tasks, Status& status, Workspace& workspace)
    : docs_(docs), panels_(panels), tasks_(tasks), status_(status), workspace_(workspace), d_(std::make_unique<Data>()) {
    finished_runs().maker("spec", {.again = [this](const FeedRun& r) { rerun(r); }});
}
SpecFeature::~SpecFeature() = default;

bool SpecFeature::busy() const { return d_->busy; }

bool SpecFeature::free() {
    if (d_->busy) status_.notify_act("The specification is still being checked" + (d_->doing.empty() ? std::string() : ": " + d_->doing), 0, "Stop it", [this] { stop(); });
    return !d_->busy;
}

bool SpecFeature::in_front() const {
    const Doc* doc = docs_.front_doc();
    return doc && doc->id && d_->report && (doc->id == d_->tab || doc->id == d_->drawn || doc->id == d_->output);
}
const std::function<void()>& SpecFeature::again() const { return d_->of.again; }
std::string SpecFeature::front() const { return d_->of.front; }

void SpecFeature::tools(const std::string& host, std::function<void(const std::map<std::string, SpecTool>&)> then) {
    std::vector<std::string> folders;
    for (const std::string_view f : str_split(workspace_.config().spec_path, ':'))
        if (const std::string_view t = str_trim(f); !t.empty()) folders.emplace_back(t);
    tasks_.host_run(host, {"/bin/sh", "-c", spec_probe(folders)}, {}, [this, host, then = std::move(then)](int, const std::string& out, const std::string&) {
        d_->tools[host] = spec_found(out);
        then(d_->tools[host]);
    });
}

void SpecFeature::work(const std::string& started, const std::string& host, const std::string& dir, FeedRun run, std::function<std::function<void()>(std::stop_token, const Doing&)> job) {
    Data& d = *d_;
    d.busy = true, d.doing.clear(), d.started = started;
    status_.notify(d.started);
    run.kind = "check", run.dir = dir;
    const std::string root = workspace_.build_root();
    d.kept = finished_runs().begin(!root.empty() && (dir == root || dir.starts_with(root + "/")) ? root : dir, std::move(run));
    if (d.tab && panels_.tab_open(d.tab)) fill();
    // ("Checking a.tla with TLC…": "Specification check: a.tla with TLC")
    constexpr std::string_view kChecking = "Checking ", kDots = "\xE2\x80\xA6";
    std::string_view of = started;
    if (of.starts_with(kChecking)) of.remove_prefix(kChecking.size());
    if (of.ends_with(kDots)) of.remove_suffix(kDots.size());
    JobFacts facts{.name = "Specification check: " + std::string(of), .kind = "check", .machine = host, .note = started};
    facts.progress = [this] { return d_->doing; };
    d.check = tasks_.telling_job(std::move(facts), [this, job = std::move(job)](std::stop_token stop, const TaskRunner::Tell& tell) -> std::function<void()> {
        i64 told = 0;
        std::function<void()> then = job(stop, [&](const std::string& doing) {
            if (doing.empty() || process_now_ms() < told + 200) return;
            told = process_now_ms();
            tell([this, doing] {
                d_->doing = doing;
                if (d_->tab && panels_.tab_open(d_->tab)) fill();
            });
        });
        return [this, then = std::move(then), stopped = stop.stop_requested()] {
            d_->busy = false;
            status_.unnotify(d_->started);
            if (stopped) status_.notify("The check was stopped");
            else if (then) then();
            if (const RunHandle kept = std::exchange(d_->kept, nullptr)) {  // (not taken: nothing came of it)
                kept->run.stopped = stopped, kept->run.status = -1;
                finished_runs().end(kept);
            }
            if (d_->tab && panels_.tab_open(d_->tab)) fill();
        };
    });
}

// ---- what is asked for

// The specification in front, or the one whose report is.
bool SpecFeature::asked(Asked* a) {
    const Doc* doc = docs_.front_doc();
    if (in_front()) {
        a->front = d_->of.front, a->language = d_->of.language;
        return true;
    }
    if (!doc) return false;
    a->language = docs_.doc_language(*doc);
    // (A configuration begun empty: it has its language once it is opened again.)
    if (is_config(doc->ed.path) && a->language.empty()) a->language = Syntax::language_for(doc->ed.path, docs_.front_text());
    if (!spec_language(a->language)) return false;
    if (doc->ed.path.empty()) return status_.notify("Save the specification first: a checker reads it from its file"), false;
    a->front = is_remote(doc->ed.path) ? doc->ed.path : full_path(doc->ed.path);
    return true;
}

// Its text and its configuration's read, not on this thread: the folder may
// be another machine's.
void SpecFeature::read(const Asked& a, std::function<void(Asked)> then) {
    tasks_.job([this, a = Asked(a), then = std::move(then)](std::stop_token) mutable -> std::function<void()> {
        a.file = a.front;
        std::string why;
        const std::string dir(path_dir(a.front));
        if (is_config(a.front)) {
            // The module it is for: the one of its name, else the folder's only one.
            const std::string own = a.front.substr(0, a.front.size() - 4) + ".tla";
            std::vector<std::string> modules;
            for (const FsEntry& e : fs_list(dir))
                if (e.name.ends_with(".tla")) modules.push_back(dir + "/" + e.name);
            if (std::ranges::find(modules, own) != modules.end()) a.file = own;
            else if (modules.size() == 1) a.file = modules[0];
            else why = std::string(path_base(a.front)) + " is for " + std::string(path_base(own)) + ", which is not in its folder";
            a.config = a.front;
        } else if (a.front.ends_with(".tla")) {
            a.config = a.front.substr(0, a.front.size() - 4) + ".cfg";
        }
        if (why.empty() && !fs_read(a.file, &a.ask.text)) why = "Could not read " + std::string(path_base(a.file));
        if (!a.config.empty() && !fs_read(a.config, &a.ask.config_text)) a.config.clear();
        std::string there;
        a.ask.file = split_remote(a.file, &a.host, &there) ? there : a.file;
        a.ask.config = a.config.empty() ? std::string() : split_remote(a.config, &a.host, &there) ? there : a.config;
        return [this, a = std::move(a), then = std::move(then), why]() mutable {
            if (!why.empty()) return status_.notify(why, 1);
            then(std::move(a));
        };
    });
}

void SpecFeature::check(bool choose) {
    if (!free()) return;
    Asked a;
    if (!asked(&a)) return status_.notify("No specification in front: a Quint (.qnt), TLA+ (.tla, .cfg) or Alloy (.als) file is one");
    if (const Doc* doc = docs_.front_doc(); doc && doc->ed.modified() && !docs_.front_save()) return;
    read(a, [this, choose](Asked r) {
        // (A file of the two that is open and changed: what is on the disk is what is checked.)
        for (const Doc* o : docs_.open_docs())
            if (o->ed.modified() && !o->ed.path.empty() && (full_path(o->ed.path) == r.file || full_path(o->ed.path) == r.config))
                status_.notify(std::string(path_base(o->ed.path)) + " has changes that are not saved: it is checked as it was saved");
        const std::string host = r.host;
        tools(host, [this, r = std::move(r), choose](const std::map<std::string, SpecTool>& found) mutable {
            const Data::Choice last = d_->chosen[r.file];
            for (const SpecChecker& c : spec_checkers())
                if (r.language == c.language && found.contains(c.id) && (!r.checker || last.checker == c.id)) r.checker = &c;
            if (!r.checker) return missing(r.language, r.host);
            if (choose) return pick(r);
            r.ask.way = last.checker == r.checker->id ? last.way : r.checker->ways[0].id;
            r.ask.names = last.checker == r.checker->id ? last.names : std::vector<std::string>();
            pick_property(std::move(r));
        });
    });
}

// None there: what to get, with a button where blit can install one.
void SpecFeature::missing(const std::string& language, const std::string& host) {
    const std::string said = spec_missing(language, host);
    for (const SpecChecker& c : spec_checkers())
        if (language == c.language && install_known(c.id)) return status_.notify_act(said, 1, "Install", [this, id = std::string(c.id), host] { status_.install_offer(id, host); });
    status_.notify(said, 1);
}

// Which checker, and what it is to do.
void SpecFeature::pick(const Asked& a) {
    std::vector<std::pair<const SpecChecker*, const SpecWay*>> ways;
    std::vector<std::string> rows;
    for (const SpecChecker& c : spec_checkers())
        if (a.language == c.language && d_->tools[a.host].contains(c.id))
            for (const SpecWay& w : c.ways) ways.emplace_back(&c, &w), rows.push_back(std::string(c.name) + ", " + w.name + "  \xC2\xB7 " + w.tells);
    status_.choose("Check " + std::string(path_base(a.file)) + " with", std::move(rows), [this, a = Asked(a), ways](int i) mutable {
        if (i < 0) return;
        a.checker = ways[static_cast<size_t>(i)].first, a.ask.way = ways[static_cast<size_t>(i)].second->id;
        a.ask.names.clear();
        pick_property(std::move(a));
    });
}

// What is to hold, where the file does not say: Quint's `val`s are not all
// meant to.
void SpecFeature::pick_property(Asked a) {
    std::erase_if(a.ask.names, [&](const std::string& n) { return a.ask.text.find(n) == std::string::npos; });
    if (a.language == kSpecTlc.language && a.config.empty()) return no_config(a);
    if (a.language != kSpecQuint.language || a.ask.way == "test" || !a.ask.names.empty()) return begin(a);
    std::vector<std::string> names;
    bool sure = false;
    for (const SpecDefined& p : quint_defined(a.ask.text))
        if (p.kind == SpecProperty::kInvariant) names.push_back(p.name), sure = sure || p.sure;
    if (sure || names.empty()) return begin(a);
    status_.choose("What must be true in every state of " + std::string(path_base(a.file)) + "? (it has no `invariant`)", names, [this, a, names](int i) mutable {
        if (i < 0) return;
        a.ask.names = {names[static_cast<size_t>(i)]};
        begin(a);
    });
}

void SpecFeature::no_config(const Asked& a) {
    const std::string stem = std::string(path_base(a.file)).substr(0, path_base(a.file).size() - 4);
    if (tlc_config_first(a.ask.text).empty()) return status_.notify(stem + ".tla defines no Spec, and no Init and Next: there is nothing in it to run", 1);
    status_.notify_act(stem + ".tla has no " + stem + ".cfg, which says what to check", 1, "Write one", [this, a] {
        if (docs_.open_file(a.file)) configure();
    });
}

void SpecFeature::configure() {
    Asked a;
    if (!asked(&a) || !a.front.ends_with(".tla")) return status_.notify("No TLA+ module in front: open the one to write a configuration for");
    const std::string first = tlc_config_first(docs_.front_text()), path = a.front.substr(0, a.front.size() - 4) + ".cfg";
    if (first.empty()) return status_.notify(std::string(path_base(a.front)) + " defines no Spec, and no Init and Next: there is nothing in it to run", 1);
    if (!docs_.open_file(path)) return;
    if (!docs_.front_text().empty()) return status_.notify(std::string(path_base(path)) + " is there already");
    docs_.front_edit(0, 0, first);
    status_.notify("Name what must hold under INVARIANT or PROPERTY, save it, and check the specification");
}

// ---- the errors in its text

void SpecFeature::saved(const std::string& path) {
    if (!workspace_.config().spec_errors || path.empty() || is_config(path)) return;
    const Doc* doc = docs_.front_doc();
    if (!doc || doc->ed.path != path || !spec_language(docs_.doc_language(*doc))) return;
    Asked a;
    if (asked(&a)) d_->seen.insert(a.front), look(a);
}

void SpecFeature::look(const Asked& a) {
    const auto with = [this](const Asked& r) {
        for (const SpecChecker& c : spec_checkers()) {
            const auto t = d_->tools[r.host].find(c.id);
            if (r.language != c.language || t == d_->tools[r.host].end() || t->second.read.empty()) continue;
            SpecAsk ask = r.ask;
            ask.run = t->second.run, ask.read = t->second.read;
            const u64 mine = ++d_->looks[r.file];
            ++d_->looking;
            return tasks_.host_run(
                r.host, {"/bin/sh", "-c", c.look(ask)}, {},
                [this, r, ask, mine, &c](int, const std::string& out, const std::string&) {
                    --d_->looking;
                    if (d_->looks[r.file] != mine) return;  // (saved again since)
                    SpecReport found;
                    found.faults = c.faults(ask, spec_plain(spec_parts(out)["said"]));
                    faults(r.file, c.name, &found);
                },
                true);
        }
    };
    ++d_->looking;
    read(a, [this, with](const Asked& r) {
        --d_->looking;
        if (d_->tools.contains(r.host)) return with(r);
        ++d_->looking;
        tools(r.host, [this, r, with](const std::map<std::string, SpecTool>&) {
            --d_->looking;
            with(r);  // (none there: nothing is said, as nothing was asked)
        });
    });
}

// A file's errors in the Problems list, in place of its last ones; each
// named by its path as blit has it.
void SpecFeature::faults(const std::string& file, const std::string& checker, SpecReport* r) {
    std::string host, there;
    if (split_remote(file, &host, &there))
        for (BuildProblem& p : r->faults)
            if (!is_remote(p.path)) p.path = remote_path(host, p.path);
    u64& set = d_->faults[file];
    if (r->faults.empty() && !set) return;
    panels_.problems(&set, checker + ", " + std::string(path_base(file)), r->faults);
    status_.redraw();
}

void SpecFeature::sync() {
    Data& d = *d_;
    if (d.drawn && panels_.tab_open(d.drawn) && panels_.tab_looks().theme_gen != d.theme) diagram();
    const u64 front = docs_.front_id();
    if (front == d.front) return;
    const Doc* doc = docs_.front_doc();
    if (!doc || doc->loading) return;
    d.front = front;
    if (!workspace_.config().spec_errors || doc->ed.path.empty() || is_config(doc->ed.path) || !spec_language(docs_.doc_language(*doc))) return;
    Asked a;
    if (asked(&a) && d.seen.insert(a.front).second && !doc->ed.modified()) look(a);
}

// ---- the check

void SpecFeature::begin(const Asked& asked) {
    Data& d = *d_;
    if (d.busy) return;
    Asked a = asked;
    const SpecTool& tool = d.tools[a.host][a.checker->id];
    a.ask.run = tool.run, a.ask.read = tool.read;
    d.chosen[a.file] = {a.checker->id, a.ask.way, a.ask.names};
    const auto way = std::ranges::find(a.checker->ways, a.ask.way, &SpecWay::id);
    const std::string way_name = way == a.checker->ways.end() ? "" : way->name;
    FeedRun run;
    run.maker = "spec", run.name = "Specification " + std::string(path_base(a.front)) + " (" + a.checker->name + ", " + way_name + ")";
    // (Its command: the line of the checker's script that gives it the file.)
    for (const std::string_view line : str_split(a.checker->check(a.ask), '\n'))
        if (const size_t at = line.find(a.ask.run), end = line.find(" 2>&1"); run.cmd.empty() && !a.ask.run.empty() && at != std::string_view::npos && end != std::string_view::npos && at < end) run.cmd = line.substr(at, end - at);
    if (run.cmd.empty()) run.cmd = a.ask.run + " " + sh_word(a.ask.file);
    run.ask = "{\"v\":1,\"file\":" + json::quoted(a.front) + ",\"language\":" + json::quoted(a.language) + ",\"checker\":" + json::quoted(a.checker->id) + ",\"way\":" + json::quoted(a.ask.way) + ",\"names\":[";
    for (const std::string& n : a.ask.names) run.ask += (run.ask.ends_with('[') ? "" : ",") + json::quoted(n);
    run.ask += "]}";
    work("Checking " + std::string(path_base(a.file)) + " with " + a.checker->name + ", " + way_name + "\xE2\x80\xA6", a.host, std::string(path_dir(a.front)), std::move(run), [this, a, way_name](std::stop_token stop, const Doing& doing) -> std::function<void()> {
        std::string out, why;
        if (!run_script(a.host, {}, a.checker->check(a.ask), stop, [&](std::string_view line) { doing(a.checker->doing(line)); }, &out, &why))
            return [this, why, name = std::string(a.checker->name)] { could_not(name + " could not be run: " + why); };
        auto r = std::make_shared<SpecReport>();
        why.clear();
        a.checker->report(a.ask, out, r.get(), &why);
        r->checker = a.checker->name, r->way = way_name, r->file = a.file;
        if (!a.host.empty()) {
            const auto named = [&](SpecPlace& p) {
                if (!p.file.empty()) p.file = remote_path(a.host, p.file);
            };
            for (SpecProperty& p : r->properties) named(p.at);
            for (SpecTrace& t : r->traces)
                for (SpecState& s : t.states) named(s.at);
        }
        return [this, a, r, why] { take({.front = a.front, .language = a.language, .tab = 0, .faults = a.file, .again = {}, .go = {}}, std::move(*r), why); };
    });
}

void SpecFeature::could_not(const std::string& why) {
    if (const RunHandle kept = std::exchange(d_->kept, nullptr)) {
        kept->run.status = -1, kept->run.summary = "not checked: " + why, kept->run.log = why + "\n";
        finished_runs().end(kept);
    }
    status_.notify(why, 1);
}

// The check of a run kept made again: the files as they are now, with its
// checker, its way and its properties.
void SpecFeature::rerun(const FeedRun& r) {
    if (!free()) return;
    json::Doc doc;
    if (!doc.parse(r.ask) || doc.root()["v"].integer() != 1) return status_.notify("How " + r.name + " was made was kept by another blit: \"Check the specification\" makes one", 1);
    const json::Value ask = doc.root();
    Asked a;
    a.front = ask["file"].str(), a.language = ask["language"].str();
    const std::string with(ask["checker"].str()), way(ask["way"].str());
    std::vector<std::string> names;
    for (const json::Value n : ask["names"]) names.emplace_back(n.str());
    read(a, [this, with, way, names](Asked now) {
        const std::string host = now.host;
        tools(host, [this, now = std::move(now), with, way, names](const std::map<std::string, SpecTool>& found) mutable {
            for (const SpecChecker& c : spec_checkers())
                if (with == c.id && found.contains(c.id)) now.checker = &c;
            if (!now.checker) return missing(now.language, now.host);
            now.ask.way = way, now.ask.names = names;
            pick_property(std::move(now));
        });
    });
}

void SpecFeature::stop() {
    if (!d_->busy) return status_.notify("No specification is being checked");
    d_->check.request_stop();
}

void SpecFeature::take(const Shown& a, SpecReport report, const std::string& why) {
    Data& d = *d_;
    faults(a.faults, report.checker, &report);
    SpecReport failed = report;
    failed.faults.clear();
    panels_.problems(&d.problems, report.checker + ", what does not hold", spec_problems(failed));
    // The property that was shown, where the same file is checked again.
    const std::string shown = d.report && d.report->file == report.file && d.property >= 0 ? d.report->properties[static_cast<size_t>(d.property)].name : std::string();
    d.report = std::make_shared<const SpecReport>(std::move(report));
    d.why = why, d.of = a;
    d.property = spec_first(*d.report);
    for (size_t i = 0; i < d.report->properties.size(); ++i)
        if (const SpecProperty& p = d.report->properties[i]; p.name == shown && p.trace >= 0) d.property = static_cast<int>(i);
    const SpecReport& r = *d.report;
    const bool bad = r.properties.empty() || std::ranges::any_of(r.properties, spec_failed);
    // It is shown at once to who is still at the specification or its report,
    // and offered to who has gone on to something else. A text with errors
    // is shown at the first of them.
    const Doc* front = docs_.front_doc();
    const bool here = front && ((d.tab && front->id == d.tab) || (a.tab && front->id == a.tab) || (!front->ed.path.empty() && (is_remote(front->ed.path) ? front->ed.path : full_path(front->ed.path)) == a.front));
    const std::string said = r.properties.empty() && r.faults.empty() ? r.checker + " did not check " + std::string(path_base(r.file)) + ": " + why : spec_headline(r);
    if (const RunHandle kept = std::exchange(d.kept, nullptr)) {
        ViewText t;
        std::vector<SpecRow> rows;
        if (!r.properties.empty()) spec_view(&t, &rows, r, d.property, false), t.put("What the checker printed:", 4), t.end(), t.end();
        kept->run.status = bad ? 1 : 0, kept->run.summary = said, kept->run.log = std::move(t.text) + r.output;
        finished_runs().end(kept);
    }
    if (d.tab && panels_.tab_open(d.tab)) fill();
    if (r.properties.empty() && !r.faults.empty()) {
        const SpecPlace at{r.faults[0].path, r.faults[0].line, r.faults[0].col};
        if (here) status_.notify(said, 1), go(at);
        else status_.notify_act(said, 1, "Go to it", [this, at] { go(at); });
    } else if (here) {
        show();
    } else {
        status_.notify_act(said, bad ? 1 : 0, "Show it", [this] { show(); });
    }
    if (d.drawn && panels_.tab_open(d.drawn) && d.property >= 0 && r.properties[static_cast<size_t>(d.property)].name == d.drawn_of) diagram();
}

// ---- its tab

void SpecFeature::show() {
    if (!d_->report && !d_->busy) return status_.notify("No specification has been checked yet: \"Check the specification\" does");
    if (Doc* d = panels_.view_open(&d_->tab, "Specification"); d && d->id == d_->tab) {
        d->style_bits[1] = kInkAdded << kCellInkShift;
        d->style_bits[5] = kInkDiagnostic << kCellInkShift;
    }
    fill(true);
}

void SpecFeature::fill(bool front_line) {
    Data& d = *d_;
    ViewText t;
    d.rows.clear();
    const auto line = [&] { t.end(), d.rows.push_back({}); };
    if (d.busy) t.put("Checking", 3), t.put(d.doing.empty() ? "\xE2\x80\xA6" : ": " + d.doing), line(), line();
    if (d.report) {
        if (d.report->properties.empty() && d.report->faults.empty()) t.put(d.report->checker + ": " + d.why, 5), line(), line();
        spec_view(&t, &d.rows, *d.report, d.property, d.all);
        line();
        t.put(d.of.go ? "Enter: where a step was recorded \xC2\xB7 s: the step in the specification \xC2\xB7 d: the run as a diagram" : "Enter: a property's run, a step's source \xC2\xB7 d: the run as a diagram", 4), line();
        t.put("a: every variable \xC2\xB7 r: check again \xC2\xB7 o: what the checker printed", 4), line();
    }
    // (The cursor on the property shown, as the tab opens; of a recorded run
    // on why it does not fit, however many steps come before that.)
    i64 at = -1;
    if (front_line)
        for (size_t i = 0; i < d.rows.size(); ++i) {
            if (d.rows[i].property < 0 || d.rows[i].property != d.property) continue;
            const int missed = d.report->properties[static_cast<size_t>(d.property)].missed;
            if (at < 0 || (missed >= 0 && d.rows[i].event == missed)) at = static_cast<i64>(i);
        }
    panels_.view_fill(d.tab, std::move(t.text), std::move(t.off), std::move(t.style), at, 0);
}

void SpecFeature::go(const SpecPlace& p) {
    if (!p.line) return status_.notify("Its place in the specification is not known");
    docs_.go_to(p.file.empty() ? d_->report->file : p.file, p.line, std::max(1u, p.col));
}

bool SpecFeature::key(const SDL_KeyboardEvent& k) {
    Data& d = *d_;
    if (!d.tab || !d.report || k.mod & (SDL_KMOD_CTRL | SDL_KMOD_ALT | SDL_KMOD_GUI | SDL_KMOD_SHIFT)) return false;
    if (!panels_.tab_in_front(d.tab) || !panels_.view_keys()) return false;
    switch (k.key) {
        case SDLK_S:
            if (!d.of.go) return false;
            [[fallthrough]];
        case SDLK_RETURN:
        case SDLK_KP_ENTER: {
            const i64 line = panels_.tab_cursor_line(d.tab);
            if (line < 0 || static_cast<size_t>(line) >= d.rows.size() || d.rows[static_cast<size_t>(line)].property < 0) return false;
            const SpecRow row = d.rows[static_cast<size_t>(line)];
            const SpecProperty& p = d.report->properties[static_cast<size_t>(row.property)];
            // Of a recorded run: where a step was recorded; the run's own line, where what does not fit was.
            const int event = row.event >= 0 ? row.event : row.state < 0 && row.property == d.property ? p.missed : -1;
            if (k.key != SDLK_S && d.of.go && event >= 0) {
                d.of.go(*d.report, static_cast<size_t>(event));
            } else if (k.key == SDLK_S && row.state < 0 && p.trace >= 0 && !d.report->traces[static_cast<size_t>(p.trace)].states.empty() && d.report->traces[static_cast<size_t>(p.trace)].states.back().at.line) {
                go(d.report->traces[static_cast<size_t>(p.trace)].states.back().at);  // (the last step: the one that does not fit, where one does not)
            } else if (row.state >= 0) {
                const SpecPlace& at = d.report->traces[static_cast<size_t>(p.trace)].states[static_cast<size_t>(row.state)].at;
                go(at.line ? at : p.at);
            } else if (p.trace >= 0 && row.property != d.property) {
                d.property = row.property;
                fill();
            } else {
                go(p.at);
            }
            break;
        }
        case SDLK_A: d.all = !d.all, fill(); break;
        case SDLK_D: diagram(); break;
        case SDLK_R:
            if (const std::function<void()> same = d.of.again) same();  // (a copy: the report it is of is replaced)
            else check(false);
            break;
        case SDLK_O:
            panels_.view_open(&d.output, "Checker's output");
            panels_.view_fill(d.output, d.report->output, {}, {}, 0, 0);
            break;
        default: return false;
    }
    panels_.key_taken();
    status_.redraw();
    return true;
}

void SpecFeature::diagram() {
    Data& d = *d_;
    if (!d.report) return status_.notify("No specification has been checked yet: \"Check the specification\" does");
    if (d.property < 0 || d.report->properties[static_cast<size_t>(d.property)].trace < 0) return status_.notify("No run to draw: nothing failed that shows one");
    const TabLooks lk = panels_.tab_looks();
    d.theme = lk.theme_gen;
    DiagramPalette pal;
    md_ink_colours(*lk.colours, lk.theme->bg, pal.ink);
    std::copy(lk.theme->bg, lk.theme->bg + 3, pal.bg);
    DiagramPage page = spec_page(*d.report, d.property, {diagram_hex(pal.tone(kMdError, 0.25f)), diagram_hex(pal.of(kMdError)), diagram_hex(pal.of(kMdAccent))});
    const std::string& name = d.report->properties[static_cast<size_t>(d.property)].name;
    if (d.drawn && panels_.tab_open(d.drawn) && d.drawn_of == name) return panels_.diagram_again(d.drawn, std::move(page));
    d.drawn_of = name;
    d.drawn = panels_.open_diagram(std::move(page));
}

std::string SpecFeature::dump(const std::string& what) {
    if (what == "specerrors") return d_->looking ? "looking" : "done";
    if (!d_->tab || !panels_.tab_open(d_->tab)) return "none";
    std::string s = panels_.tab_text(d_->tab);
    std::ranges::replace(s, '\n', '|');
    return s;
}

}  // namespace blit
