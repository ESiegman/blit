// The architecture's rules checked as one types (archrules.hpp): the
// project's layers.toml (or .blit/layers.toml) held against its files on a
// worker, an open file's text as it is, saved or not. What breaks a rule is
// a problem at its #include or import (the Problems tab, underlined in the
// text), but for what the saved baseline has. And the reports: the rules,
// what to cut to break the cycles, what each module shows to the others.
#include <algorithm>
#include <map>
#include <set>

#include "apparch.hpp"
#include "archlive.hpp"
#include "archpages.hpp"
#include "buildscan.hpp"
#include "doc.hpp"
#include "fsio.hpp"
#include "remote.hpp"

namespace blit {

namespace {

constexpr u64 kPauseNs = 200'000'000;    // from a change to the check: what is typed in it is checked at once
constexpr u64 kDiskNs = 1'000'000'000;   // the disk looked at no more often than this for what other programs write

// The rules' two places, the project's own first.
std::vector<std::string> rules_places(const std::string& root) { return {root + "/layers.toml", root + "/.blit/layers.toml"}; }

std::string baseline_of(const std::string& rules) { return rules.substr(0, rules.rfind('/')) + "/layers-baseline.txt"; }

// The rules read from the first place that has any (`typed`: the texts of open files, by their paths).
void read_rules(const std::string& root, const std::map<std::string, std::string>& typed, ArchLooked* k) {
    for (const std::string& path : rules_places(root)) {
        std::string text;
        if (const auto it = typed.find(path); it != typed.end()) text = it->second;
        else if (!fs_read(path, &text, 1u << 20)) continue;
        k->mistakes.clear();
        if (!arch_rules_read(text, &k->rules, &k->mistakes)) continue;  // (another tool's file of the name)
        k->rules_path = path, k->baseline_path = baseline_of(path);
        return;
    }
    k->rules = {}, k->mistakes.clear();
}

constexpr const char* kReadingProject = "Reading the project\xE2\x80\xA6";

}  // namespace

bool rules_layers(const std::string& root) {
    ArchLooked k;
    read_rules(root, {}, &k);
    return !k.rules.layers.empty();
}

struct ArchFeature::RulesUi {
    std::string root;
    bool there = false;       // a file of rules may be there: its files are followed
    bool busy = false;
    bool disk = false;        // the disk is to be looked at too
    u64 due_ns = 0;           // when to look (0: nothing to look at)
    u64 disk_ns = 0;          // the disk last looked at
    struct Typed {
        std::string path;
        u64 revision = ~0ull;  // the text's (~0: not taken yet)
        std::shared_ptr<const std::string> text;
    };
    std::map<u64, Typed> typed;  // open files with changes not saved, by their tabs
    std::shared_ptr<ArchLive> live = std::make_shared<ArchLive>();  // (the worker's while busy)
    std::shared_ptr<const ArchLooked> looked;
    std::vector<std::function<void()>> then;
    u64 problems = 0;
    std::string said;         // the problems shown, as one text: shown again only once they differ

    void ask(u64 at) { due_ns = due_ns ? std::min(due_ns, at) : at; }
};

ArchFeature::RulesUi& ArchFeature::rules() {
    if (!rules_) rules_ = std::make_shared<RulesUi>();
    return *rules_;
}

// Once a turn of the loop: what changed since the last look, and the look when it is due.
void ArchFeature::tick() {
    RulesUi& u = rules();
    const std::string* open = workspace_.open_folder();
    const std::string root = open && !is_remote(*open) ? *open : std::string();
    if (root != u.root) {
        u.root = root, u.typed.clear(), u.then.clear(), u.looked = nullptr, u.live = std::make_shared<ArchLive>();
        u.there = false, u.disk = false, u.due_ns = 0;
        rules_problems({});
        if (!root.empty()) saved(root + "/layers.toml");
    }
    if (!u.there) return;
    std::set<u64> now;
    for (const Doc* d : docs_.open_docs()) {
        if (d->read_only || d->loading || d->ed.path.empty() || !d->ed.modified() || d->ed.buf.size() > 1u << 20) continue;
        auto it = u.typed.find(d->id);
        if (it == u.typed.end()) {
            if (!d->ed.path.ends_with("layers.toml") && !arch_source(d->ed.path)) continue;
            std::string path = full_path(d->ed.path);
            if (!path.starts_with(u.root + "/")) continue;
            it = u.typed.emplace(d->id, RulesUi::Typed{std::move(path), ~0ull, nullptr}).first;
        }
        now.insert(d->id);
        if (it->second.revision != d->ed.revision()) u.ask(now_ns() + kPauseNs);
    }
    for (const auto& [id, t] : u.typed)
        if (!now.contains(id)) u.ask(now_ns());  // (saved, undone or closed: its file's text again)
    if (u.busy || !u.due_ns || now_ns() < u.due_ns) return;
    rules_look();
}

int ArchFeature::wait_ms() {
    if (!rules_ || rules_->busy || !rules_->due_ns) return -1;
    const u64 now = now_ns();
    return now >= rules_->due_ns ? 0 : static_cast<int>((rules_->due_ns - now) / 1'000'000) + 1;
}

bool ArchFeature::busy() { return rules_ && (rules_->busy || rules_->due_ns); }

void ArchFeature::rules_look() {
    RulesUi& u = rules();
    u.due_ns = 0, u.busy = true;
    const bool disk = std::exchange(u.disk, false) || !u.looked;
    if (disk) u.disk_ns = now_ns();
    std::vector<ArchTyped> sources;
    std::map<std::string, std::string> texts;
    for (auto it = u.typed.begin(); it != u.typed.end();) {
        RulesUi::Typed& t = it->second;
        const Doc* d = docs_.find_doc(it->first);
        const bool kept = d && d->ed.modified() && full_path(d->ed.path) == t.path && d->ed.buf.size() <= 1u << 20;
        if (kept && t.revision != d->ed.revision()) t.revision = d->ed.revision(), t.text = std::make_shared<const std::string>(d->ed.buf.text(0, d->ed.buf.size()));
        if (!kept) t.text = nullptr;
        const std::string rel = t.path.substr(u.root.size() + 1);
        if (arch_source(rel)) sources.push_back({rel, t.text});
        else if (t.text) texts[t.path] = *t.text;
        it = kept ? std::next(it) : u.typed.erase(it);
    }
    tasks_.job([this, root = u.root, live = u.live, disk, sources = std::move(sources), texts = std::move(texts), then = std::exchange(u.then, {})](std::stop_token) -> std::function<void()> {
        auto k = std::make_shared<ArchLooked>();
        read_rules(root, texts, k.get());
        if (!k->rules_path.empty()) {
            live->follow(root, k->rules, disk, sources);
            std::string kept;
            k->has_baseline = fs_read(k->baseline_path, &kept);
            k->files = live->files();
            k->verdict = arch_check(k->rules, k->files, live->deps(), arch_baseline(kept));
        }
        return [this, root, k, then] {
            RulesUi& to = rules();
            to.busy = false;
            if (root != to.root || !to.there) return;  // (another project's, or its rules taken away since)
            to.looked = k;
            if (k->rules_path.empty()) to.there = false, to.typed.clear(), to.live = std::make_shared<ArchLive>();
            rules_problems(*k);
            for (const std::function<void()>& f : then) f();
        };
    });
}

// The breaks the baseline has not, and the rules' own mistakes, as problems.
void ArchFeature::rules_problems(const ArchLooked& k) {
    RulesUi& u = rules();
    std::vector<BuildProblem> found;
    std::string said;
    for (const ArchMistake& m : k.mistakes) {
        BuildProblem b;
        b.path = k.rules_path, b.line = std::max<u32>(1, m.line), b.severity = 1, b.message = m.why, b.code = "layers.toml";
        found.push_back(std::move(b));
    }
    for (const ArchBreak& x : k.verdict.breaks) {
        if (x.known || found.size() >= 1000) continue;
        BuildProblem b;
        b.path = u.root + "/" + x.dep.from, b.line = x.dep.line, b.severity = k.rules.severity, b.message = x.message, b.code = "architecture";
        if (x.rule) b.notes.push_back({k.rules_path, x.rule, 0, "the rule"});
        found.push_back(std::move(b));
    }
    for (const BuildProblem& b : found) said += b.path + ":" + std::to_string(b.line) + ":" + std::to_string(b.severity) + ":" + b.message + ":" + std::to_string(b.notes.empty() ? 0 : b.notes[0].line) + "\n";
    if (said == u.said) return;
    u.said = std::move(said);
    if (!u.problems) u.problems = layout_.new_id();
    build_.forget_problems(u.problems);
    if (!found.empty()) build_.build_crashes(u.problems, "Architecture rules", std::move(found));
    status_.redraw();
}

// A file of the project saved here; a folder something was written in.
void ArchFeature::saved(const std::string& path) {
    RulesUi& u = rules();
    const std::string full = full_path(path);
    if (u.root.empty() || !full.starts_with(u.root + "/")) return;
    const std::vector<std::string> places = rules_places(u.root);
    const bool rules = std::ranges::find(places, full) != places.end();
    if (rules) u.there = std::ranges::any_of(places, [](const std::string& p) { return fs_kind(p) == 1; });
    if (!u.there) {
        if (rules && u.looked && !u.looked->rules_path.empty()) u.looked = nullptr, rules_problems({});  // (they were taken away)
        return;
    }
    if (!rules && !arch_source(full) && !full.ends_with("/layers-baseline.txt")) return;
    u.disk = true;
    u.ask(now_ns());
}

void ArchFeature::heard(const std::string& dir) {
    RulesUi& u = rules();
    if (u.root.empty() || (dir != u.root && !dir.starts_with(u.root + "/"))) return;
    if (dir == u.root || dir == u.root + "/.blit") saved(u.root + "/layers.toml");  // (the rules made, or taken away)
    if (!u.there) return;
    u.disk = true;
    u.ask(std::max(now_ns() + kPauseNs, u.disk_ns + kDiskNs));
}

// ---------------------------------------------------------------- the commands

// "Show the architecture's rules": the report, or a layers.toml to start from.
void ArchFeature::rules_show() {
    RulesUi& u = rules();
    if (u.root.empty()) return status_.notify("The architecture's rules: a project folder on this machine", 1);
    if (!u.there) return rules_start();
    u.then.push_back([this] {
        const RulesUi& now = rules();
        if (now.looked->rules_path.empty()) return rules_start();
        report("rules", arch_rules_page(now.root, *now.looked));
        const size_t fresh = now.looked->verdict.fresh(), old = now.looked->verdict.breaks.size() - fresh;
        status_.notify(fresh ? std::to_string(fresh) + (fresh == 1 ? " dependency breaks" : " dependencies break") + " the architecture's rules" + (old ? " (and " + std::to_string(old) + " in the baseline)" : "")
                       : old ? "Nothing new breaks the architecture's rules (" + std::to_string(old) + " in the baseline)"
                             : "The code keeps to the architecture's rules");
    });
    u.disk = true;
    u.ask(now_ns());
}

void ArchFeature::rules_start() {
    const std::string root = rules().root;
    const std::vector<std::string> places = rules_places(root);
    const std::string path = fs_kind(places[0]) ? places[1] : places[0];  // (another tool's layers.toml is left alone)
    if (fs_kind(path)) return status_.notify(path + " has no [[layer]] and no [[forbid]]", 1);
    status_.notify(kReadingProject);
    tasks_.job([this, root, path](std::stop_token) -> std::function<void()> {
        const std::vector<ArchFile> files = arch_files(root);
        std::vector<std::string> paths;
        for (const ArchFile& f : files) paths.push_back(f.path);
        const std::string text = files.empty() ? std::string() : arch_rules_start(paths, arch_deps(files));
        std::string err;
        const bool ok = !text.empty() && fs_mkdirs(parent_of(path), &err) && fs_write(path, text, &err);
        return [this, root, path, ok, none = text.empty(), err] {
            status_.unnotify(kReadingProject);
            if (none) return status_.notify("No source files in the project", 1);
            if (!ok) return status_.notify("Could not write " + path + ": " + err, 1);
            docs_.open_file(path);
            saved(path);
            status_.notify("Wrote " + path.substr(root.size() + 1) + " from what the code does now: change it to what it should do");
        };
    });
}

// "Save the architecture's baseline"
void ArchFeature::baseline_save() {
    RulesUi& u = rules();
    if (!u.there) return status_.notify("There are no rules to break: \"Show the architecture's rules\" writes a layers.toml to start from", 1);
    u.then.push_back([this] {
        const std::shared_ptr<const ArchLooked> k = rules().looked;
        if (k->rules_path.empty()) return status_.notify("layers.toml has no [[layer]] and no [[forbid]]", 1);
        std::string err;
        const size_t n = k->verdict.breaks.size();
        if (!fs_write(k->baseline_path, arch_baseline_text(k->verdict), &err)) return status_.notify("Could not write " + k->baseline_path + ": " + err, 1);
        saved(k->baseline_path);
        status_.notify(std::to_string(n) + (n == 1 ? " break" : " breaks") + " kept in " + k->baseline_path.substr(rules().root.size() + 1) + ": only new ones are said from now on");
    });
    u.disk = true;
    u.ask(now_ns());
}

void ArchFeature::read_modules(const std::string& root, std::function<std::function<void()>(const ArchModules& m, const std::vector<ArchFile>& files)> work) {
    status_.notify(kReadingProject);
    tasks_.job([this, root, work = std::move(work)](std::stop_token) -> std::function<void()> {
        ArchLooked k;
        read_rules(root, {}, &k);
        const std::vector<ArchFile> files = arch_files(root, 20000, false, [&](const std::string& p) { return k.rules.excluded(p); });
        std::vector<std::string> paths;
        for (const ArchFile& f : files) paths.push_back(f.path);
        std::string kept;
        if (!k.rules_path.empty()) fs_read(k.baseline_path, &kept);
        ArchModules m = arch_modules(k.rules, paths, arch_deps(files), arch_baseline(kept));
        m.rules_path = k.rules_path;
        return [this, root, show = work(m, files)] {
            status_.unnotify(kReadingProject);
            if (const std::string* now = workspace_.open_folder(); now && *now == root) show();
        };
    });
}

void ArchFeature::modules_page(const char* name, std::function<std::pair<std::string, std::string>(const std::string& root, const ArchModules& m, const std::vector<ArchFile>& files)> page, int cycle) {
    const std::string* open = workspace_.open_folder();
    if (!open || is_remote(*open)) return status_.notify("The project's modules: a project folder on this machine", 1);
    read_modules(*open, [this, root = *open, name = std::string(name), page = std::move(page), cycle](const ArchModules& m, const std::vector<ArchFile>& files) -> std::function<void()> {
        if (m.deps.empty()) return [this] { status_.notify("No file of the project depends on another (no #include, import, call or instance between them)", 1); };
        return [this, name, made = page(root, m, files), cycle] {
            report(name, made.first, cycle < 0 ? 0 : arch_cuts_line(made.first, static_cast<size_t>(cycle)));
            status_.notify(made.second);
        };
    });
}

// "Check the architecture against its sketch", the sketch what layers.toml says.
void ArchFeature::rules_reflexion(const std::string& root) {
    read_modules(root, [this, root](const ArchModules& m, const std::vector<ArchFile>&) -> std::function<void()> {
        const ArchSketch s = arch_rules_sketch(m.rules);
        return [this, root, m, s, r = arch_rules_reflexion(m, s)] { reflexion_draw(root, m.rules_path, s, r, &m); };
    });
}

// "Show what to cut to break the cycles"
void ArchFeature::cuts_show(int cycle) {
    modules_page("cycles", [](const std::string& root, const ArchModules& m, const std::vector<ArchFile>& read) -> std::pair<std::string, std::string> {
        const std::vector<ArchCycle> files = arch_file_cycles(m.held, &m.verdict);
        std::map<std::string, const ArchFile*> by;
        for (const ArchFile& f : read) by[f.path] = &f;
        ArchCutNames names;
        size_t lines = 0;
        for (const std::vector<ArchCycle>* cs : {&m.cycles, &files})
            for (const ArchCycle& c : *cs)
                for (const ArchCut& x : c.cuts)
                    for (const ArchDep& d : x.deps) {
                        if (++lines > 2000) continue;
                        const ArchFile &from = *by.at(d.from), &to = *by.at(d.to);
                        if (!names.named.contains(d.to)) names.named[d.to] = !arch_names(d.to, to.text).empty();
                        names.used[{d.from, d.to}] = arch_used(from, to);
                    }
        const size_t n = m.cycles.size() + files.size();
        return {arch_cuts_page(root, m.word(), m.cycles, files, names), n ? std::to_string(n) + (n == 1 ? " cycle" : " cycles") + ", and what to cut in each" : "No cycles between " + std::string(m.word()) + " or files"};
    }, cycle);
}

// "Show what each module shows to the others"
void ArchFeature::shown_show() {
    modules_page("shown", [](const std::string& root, const ArchModules& m, const std::vector<ArchFile>& read) -> std::pair<std::string, std::string> {
        const std::vector<ArchShown> s = arch_shown(read, m.deps, [&](const std::string& p) { return m.of(p); });
        size_t files = 0;
        for (const ArchShown& x : s) files += x.files.size();
        return {arch_shown_page(root, s, m.layers() ? &m.rules : nullptr),
                std::to_string(files) + (files == 1 ? " file is" : " files are") + " used by a module other than " + (files == 1 ? "its" : "their") + " own"};
    });
}

}  // namespace blit
