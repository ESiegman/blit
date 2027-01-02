// "Show the refactors": the plans of refactors/ and .blit/refactors/
// (refactorsteps.hpp), what is left of each step counted on a worker as the
// code changes, an open file's text as it is, saved or not. A step whose
// last use goes while one works on it has the day written in its plan; one
// that was finished and has something left again is a problem at each place
// (the Problems tab), and marked in the tab. A step that says what its new
// text is has what is left of it replaced through the preview of a change to
// many files (apprefactor.cpp). "Plan a refactor" writes a first plan from
// where a name is used.
#include "apprefactorsteps.hpp"

#include <algorithm>
#include <cctype>
#include <ctime>
#include <functional>
#include <optional>
#include <set>
#include <utility>
#include <vector>

#include "buildscan.hpp"
#include "doc.hpp"
#include "encoding.hpp"
#include "fsio.hpp"
#include "grid.hpp"
#include "lsp.hpp"
#include "process.hpp"
#include "refactorcount.hpp"
#include "refactorplan.hpp"
#include "remote.hpp"
#include "strutil.hpp"

namespace blit {

namespace {

constexpr u64 kPauseNs = 200'000'000;    // from a change to the count
constexpr u64 kDiskNs = 1'000'000'000;   // the disk looked at no more often than this for what other programs write
constexpr u64 kTypedMost = 1u << 20;     // (a larger file is counted as it was saved)
constexpr size_t kProblemsMost = 1000;

std::string today() {
    const std::time_t now = std::time(nullptr);
    std::tm tm{};
    ::localtime_r(&now, &tm);
    char out[16] = "";
    std::strftime(out, sizeof out, "%Y-%m-%d", &tm);
    return out;
}

// The plans' files in a project, from its folder, in the order of their names.
std::vector<std::string> plan_files(const std::string& root) {
    std::vector<std::string> out;
    for (const std::string_view folder : kRefactorFolders)
        for (const FsEntry& e : fs_list(root + "/" + std::string(folder)))
            if (!e.dir && e.name.ends_with(".toml")) out.push_back(std::string(folder) + "/" + e.name);
    return out;
}

// The name the cursor is on ("": none).
std::string word_at(const Doc& d) {
    if (!d.has_own_text()) return {};
    const u64 line = d.ed.buf.line_of(d.ed.cursor()), start = d.ed.buf.line_start(line);
    const std::string text = d.ed.buf.text(start, std::min<u64>(d.ed.line_end(line) - start, 4096));
    auto in = [&](size_t i) { return i < text.size() && (std::isalnum(static_cast<unsigned char>(text[i])) || text[i] == '_' || static_cast<unsigned char>(text[i]) >= 0x80); };
    size_t a = static_cast<size_t>(d.ed.cursor() - start);
    if (!in(a) && a && in(a - 1)) --a;  // (just after it)
    if (!in(a)) return {};
    size_t b = a;
    while (a && in(a - 1)) --a;
    while (in(b)) ++b;
    return text.substr(a, b - a);
}

std::string many(u64 n, const char* one, const char* more) { return std::to_string(n) + " " + (n == 1 ? one : more); }

}  // namespace

// What a look came to.
struct RefactorStepsFeature::Looked {
    std::string root;
    std::vector<RefactorLongPlan> plans;
    std::vector<std::vector<RefactorLeft>> left;
    std::vector<std::string> folders;  // those of the files counted, in full
    std::string head;       // the commit it was at ("": no repository)
    bool settled = true;    // (false: git was writing the project's files, or a file's text is not saved)
};

struct RefactorStepsFeature::Ui {
    std::string root;
    bool there = false;  // the project may have plans: its files are followed
    bool busy = false;
    bool disk = false;   // the disk is to be looked at too
    u64 due_ns = 0;      // when to look (0: nothing to look at)
    u64 disk_ns = 0;     // the disk last looked at
    struct Typed {
        std::string path;      // in full
        u64 revision = ~0ull;  // the text's (~0: not taken yet)
        std::shared_ptr<const std::string> text;
    };
    std::map<u64, Typed> typed;  // open files with changes not saved, by their tabs
    std::shared_ptr<RefactorCount> count = std::make_shared<RefactorCount>();  // (the worker's while busy)
    std::shared_ptr<const Looked> looked;
    // The steps seen with something left, and the commit that was at: only
    // what goes while the project stays there is finished by hand (a branch
    // checked out or pulled brings its own plan).
    std::map<std::string, std::string> open;
    std::set<std::string> steps, back;  // those there were at the last look, and those that had come back
    std::vector<std::string> folders;   // those of the files counted, in full
    bool folders_new = false;
    u64 problems = 0;
    std::string said;            // the problems shown, as one text
    u64 tab = 0;
    std::vector<RefactorLongRow> rows;
    std::string shown;           // the tab's text
    std::set<std::pair<std::string, std::string>> turned;  // steps opened or shut by hand
    bool show = false;           // the tab is to open once they are counted

    void ask(u64 at) { due_ns = due_ns ? std::min(due_ns, at) : at; }
};

RefactorStepsFeature::Ui& RefactorStepsFeature::ui() {
    if (!ui_) ui_ = std::make_shared<Ui>();
    return *ui_;
}

bool RefactorStepsFeature::busy() const { return ui_ && (ui_->busy || ui_->due_ns); }

int RefactorStepsFeature::wait_ms() {
    if (!ui_ || ui_->busy || !ui_->due_ns) return -1;
    const u64 now = now_ns();
    return now >= ui_->due_ns ? 0 : static_cast<int>((ui_->due_ns - now) / 1'000'000) + 1;
}

void RefactorStepsFeature::tick() {
    Ui& u = ui();
    const std::string* open = workspace_.open_folder();
    const std::string root = open && !is_remote(*open) ? *open : std::string();
    if (root != u.root) {
        if (u.problems) build_.forget_problems(u.problems);
        if (u.tab && panels_.tab_open(u.tab)) layout_.doc_close_forced(u.tab);  // (another project's)
        *ui_ = {};
        u.root = root;
        if (!root.empty() && !plan_files(root).empty()) u.there = u.disk = true, u.ask(now_ns());
    }
    if (!u.there) return;
    std::set<u64> now;
    for (const Doc* d : docs_.open_docs()) {
        if (!d->ed.modified() || d->read_only || d->loading || d->ed.path.empty() || !d->title.empty() || d->hex || !d->has_own_text() || d->ed.buf.size() > kTypedMost) continue;
        auto it = u.typed.find(d->id);
        if (it == u.typed.end()) {
            std::string path = full_path(d->ed.path);
            if (!path.starts_with(u.root + "/")) continue;
            it = u.typed.emplace(d->id, Ui::Typed{std::move(path), ~0ull, nullptr}).first;
        }
        now.insert(d->id);
        if (it->second.revision != d->ed.revision()) u.ask(now_ns() + kPauseNs);
    }
    for (const auto& [id, t] : u.typed)
        if (!now.contains(id)) u.ask(now_ns());  // (saved, undone or closed: its file's text again)
    if (u.busy || !u.due_ns || now_ns() < u.due_ns) return;
    look();
}

void RefactorStepsFeature::look() {
    Ui& u = ui();
    u.due_ns = 0, u.busy = true;
    const bool disk = std::exchange(u.disk, false) || !u.looked;
    if (disk) u.disk_ns = now_ns();
    std::vector<RefactorTyped> typed;
    for (auto it = u.typed.begin(); it != u.typed.end();) {
        Ui::Typed& t = it->second;
        const Doc* d = docs_.find_doc(it->first);
        const bool kept = d && d->ed.modified() && full_path(d->ed.path) == t.path && d->ed.buf.size() <= kTypedMost;
        if (kept && t.revision != d->ed.revision()) t.revision = d->ed.revision(), t.text = std::make_shared<const std::string>(d->ed.buf.text(0, d->ed.buf.size()));
        if (!kept) t.text = nullptr;
        typed.push_back({t.path.substr(u.root.size() + 1), t.text});
        it = kept ? std::next(it) : u.typed.erase(it);
    }
    FinderOptions walk;
    const Config& c = workspace_.config();
    walk.ignore = c.search_ignore, walk.gitignore = c.search_gitignore, walk.hidden = c.search_hidden;
    tasks_.job([this, root = u.root, count = u.count, disk, typed = std::move(typed), walk](std::stop_token stop) -> std::function<void()> {
        auto k = std::make_shared<Looked>();
        k->root = root;
        for (const std::string& path : plan_files(root)) {
            std::string text;
            const auto t = std::ranges::find(typed, path, &RefactorTyped::path);
            if (t != typed.end() && t->text) text = *t->text;
            else if (!fs_read(root + "/" + path, &text, 1u << 20)) continue;
            RefactorLongPlan p;
            p.path = path;
            if (refactor_read(text, &p)) k->plans.push_back(std::move(p));
        }
        if (!k->plans.empty()) {
            std::string said;
            ProcessSpec git;
            git.argv = {"git", "-C", root, "rev-parse", "--git-path", "index.lock", "HEAD"};
            if (process_run(std::move(git), &said, 5000, stop) == 0) {
                const std::vector<std::string_view> l = str_split(str_trim(said), '\n');
                const std::string lock(l[0]);
                k->head = l.back();
                if (fs_kind(lock.starts_with('/') ? lock : root + "/" + lock)) k->settled = false;
            }
            count->follow(root, walk, &k->plans, disk, typed);
            k->left = count->left();
            for (const std::string& dir : count->folders()) k->folders.push_back(dir.empty() ? root : root + "/" + dir);
            for (const RefactorLongPlan& p : k->plans) k->folders.push_back(parent_of(root + "/" + p.path));
            for (const RefactorTyped& t : typed) k->settled &= !t.text;
        }
        return [this, k] {
            Ui& to = ui();
            if (k->root != to.root) return;  // (another project's)
            to.busy = false;
            take(k);
        };
    });
}

void RefactorStepsFeature::take(std::shared_ptr<const Looked> k) {
    Ui& u = ui();
    u.looked = k;
    if (k->plans.empty()) u.there = false, u.typed.clear(), u.open.clear(), u.count = std::make_shared<RefactorCount>();
    if (u.folders != k->folders) u.folders = k->folders, u.folders_new = true;
    problems(*k);
    if (std::exchange(u.show, false)) {
        if (k->plans.empty()) start();
        else {
            u.shown.clear();
            if (Doc* d = panels_.view_open(&u.tab, "Refactors")) {
                d->style_bits[RefactorPage::kGood] = kInkAdded << kCellInkShift;
                d->style_bits[RefactorPage::kBad] = kInkDiagnostic << kCellInkShift;
                d->style_bits[RefactorPage::kWarn] = (kInkDiagnostic + 1) << kCellInkShift;
            }
        }
    }
    fill();
    note_finished(*k);
}

// The steps whose last use went since the last look, while the project
// stayed at its commit: the day written in their plans.
void RefactorStepsFeature::note_finished(const Looked& k) {
    Ui& u = ui();
    std::string said;
    size_t steps = 0;
    std::set<std::string> now;
    for (size_t p = 0; p < k.plans.size(); ++p) {
        const RefactorLongPlan& plan = k.plans[p];
        std::map<size_t, std::map<std::string, std::string>> values;
        for (size_t s = 0; s < plan.steps.size(); ++s) {
            const RefactorStep& step = plan.steps[s];
            const RefactorState state = refactor_state(step, k.left[p][s]);
            const std::string key = plan.path + "\n" + step.name + "\n" + step.key();
            now.insert(key);
            if (state == RefactorState::kOpen && step.counted()) u.open.insert_or_assign(key, k.head);
            else if (state != RefactorState::kNothing) u.open.erase(key);
            else if (const auto it = u.open.find(key); it != u.open.end() && k.settled && plan.mistakes.empty()) {
                if (it->second == k.head) {
                    values[s]["done"] = "\"" + today() + "\"";
                    said = step.name, ++steps;
                }
                u.open.erase(it);
            }
        }
        if (!values.empty()) set(p, values);
    }
    std::erase_if(u.open, [&](const auto& o) { return !now.contains(o.first); });
    if (steps)
        status_.notify_act(steps == 1 ? "\"" + said + "\" is finished: its plan says so now" : many(steps, "step", "steps") + " of the refactor are finished: the plan says so now", 0, "Show the refactors", [this] { show(); });
}

// The plans' mistakes, and each place of a step that came back.
void RefactorStepsFeature::problems(const Looked& k) {
    Ui& u = ui();
    std::vector<BuildProblem> found;
    std::set<std::string> steps, back, places;
    std::string said, fresh;
    for (size_t p = 0; p < k.plans.size(); ++p) {
        const RefactorLongPlan& plan = k.plans[p];
        const std::string path = k.root + "/" + plan.path;
        for (const RefactorMistake& m : plan.mistakes) {
            BuildProblem b;
            b.path = path, b.line = std::max<u32>(1, m.line), b.severity = 1, b.message = m.why, b.code = "refactors";
            found.push_back(std::move(b));
        }
        for (size_t s = 0; s < plan.steps.size(); ++s) {
            const RefactorStep& step = plan.steps[s];
            const std::string key = plan.path + "\n" + step.name;
            steps.insert(key);
            if (refactor_state(step, k.left[p][s]) != RefactorState::kBack) continue;
            back.insert(key);
            if (u.steps.contains(key) && !u.back.contains(key)) fresh = step.name;
            for (const RefactorPlace& x : k.left[p][s].places) {
                // (Once, though a later step counts it too.)
                if (found.size() >= kProblemsMost || !places.insert(x.path + ":" + std::to_string(x.line) + ":" + std::to_string(x.col) + ":" + x.what).second) continue;
                BuildProblem b;
                b.path = k.root + "/" + x.path, b.line = x.line + 1, b.col = x.text.empty() ? 0 : x.col + 1, b.severity = 2, b.code = "refactor";
                b.message = refactor_said(x) + (x.text.empty() ? ": \"" : " is back: \"") + step.name + "\" was finished" + (step.done == "yes" ? "" : " " + step.done);
                b.notes.push_back({path, step.line, 0, "the step"});
                found.push_back(std::move(b));
            }
        }
    }
    for (const BuildProblem& b : found) said += b.path + ":" + std::to_string(b.line) + ":" + std::to_string(b.col) + ":" + b.message + "\n";
    if (!fresh.empty()) status_.notify_act("\"" + fresh + "\" was finished, and came back", 1, "Show the refactors", [this] { show(); });
    u.steps = std::move(steps), u.back = std::move(back);
    if (said == u.said) return;
    u.said = std::move(said);
    if (!u.problems) u.problems = layout_.new_id();
    build_.forget_problems(u.problems);
    if (!found.empty()) build_.build_crashes(u.problems, "Refactors", std::move(found));
    status_.redraw();
}

void RefactorStepsFeature::saved(const std::string& path) {
    Ui& u = ui();
    const std::string full = full_path(path);
    if (u.root.empty() || !full.starts_with(u.root + "/")) return;
    if (refactor_plan_path(std::string_view(full).substr(u.root.size() + 1))) u.there = true;
    if (!u.there) return;
    u.disk = true;
    u.ask(now_ns());
}

void RefactorStepsFeature::heard(const std::string& dir) {
    Ui& u = ui();
    if (u.root.empty() || (dir != u.root && !dir.starts_with(u.root + "/"))) return;
    // (A plan made by another program, or its folder.)
    if (!u.there && (dir == u.root || dir == u.root + "/.blit" || std::ranges::any_of(kRefactorFolders, [&](std::string_view f) { return dir == u.root + "/" + std::string(f); })))
        u.there = !plan_files(u.root).empty();
    if (!u.there) return;
    u.disk = true;
    u.ask(std::max(now_ns() + kPauseNs, u.disk_ns + kDiskNs));
}

bool RefactorStepsFeature::folders_new() { return ui_ && std::exchange(ui_->folders_new, false); }

const std::vector<std::string>& RefactorStepsFeature::folders() { return ui().folders; }

// ---------------------------------------------------------------- the plans written

bool RefactorStepsFeature::write(const std::string& path, const std::string& text) {
    std::string err;
    if (!fs_write(path, text, &err)) return status_.notify("Could not write " + path + ": " + err, 1), false;
    for (const Doc* d : docs_.open_docs())
        if (!d->ed.path.empty() && d->title.empty() && full_path(d->ed.path) == path) {
            docs_.reread_text(d->id, text);
            break;
        }
    saved(path);
    return true;
}

// Values of a plan's steps written in it ("": taken out).
void RefactorStepsFeature::set(size_t plan, const std::map<size_t, std::map<std::string, std::string>>& values) {
    const Looked& k = *ui().looked;
    const std::string path = k.root + "/" + k.plans[plan].path;
    for (const Doc* d : docs_.open_docs())
        if (d->ed.modified() && full_path(d->ed.path) == path) return status_.notify("Save " + k.plans[plan].path + " first: it has changes that are not", 1);
    std::string text;
    RefactorLongPlan now;
    if (!fs_read(path, &text, 1u << 20) || !refactor_read(text, &now)) return status_.notify("Could not read " + k.plans[plan].path, 1);
    for (const auto& [step, keys] : values) {
        // (The step by its name: the file may have been written since it was counted.)
        const auto it = std::ranges::find(now.steps, k.plans[plan].steps[step].name, &RefactorStep::name);
        for (const auto& [key, value] : keys) {
            std::string to = it == now.steps.end() ? std::string() : refactor_set(text, static_cast<size_t>(it - now.steps.begin()), key, value);
            if (to.empty()) return status_.notify("Could not write " + key + " in " + k.plans[plan].path + ": write it by hand", 1);
            text = std::move(to);
        }
    }
    write(path, text);
}

// "Plan a refactor": where a name is used, as steps.
void RefactorStepsFeature::start() {
    Ui& u = ui();
    if (u.root.empty()) return status_.notify("A refactor's plan: a project folder on this machine", 1);
    std::string typed;
    if (docs_.front_doc()) {
        bool selected = false;
        u64 line = 0;
        typed = docs_.front_chosen(200, &line, &selected);
        if (!selected || typed.contains('\n')) typed = word_at(*docs_.front_doc());
    }
    status_.ask("The old name, or the text, to replace everywhere:", typed, [this, root = u.root](const std::string& answer) {
        const std::string name(str_trim(answer));
        if (name.empty() || name.contains('\n')) return;
        FinderOptions walk;
        const Config& c = workspace_.config();
        walk.ignore = c.search_ignore, walk.gitignore = c.search_gitignore, walk.hidden = c.search_hidden;
        const std::string doing = "Looking for " + name + "\xE2\x80\xA6";
        status_.notify(doing);
        tasks_.job([this, root, name, walk, vendor = c.vendor_globs, doing, refuse = status_.ask_again()](std::stop_token) -> std::function<void()> {
            // (Counted as its plan will be.)
            RefactorLongPlan p;
            const bool read = refactor_read(refactor_start(name, {}, {}, {}), &p);
            std::vector<RefactorLongPlan> plans = {p};
            RefactorCount count;
            count.follow(root, walk, &plans, true, {});
            std::vector<std::pair<std::string, u64>> files;
            std::set<std::string> out;
            for (const RefactorPlace& x : read ? count.left()[0].back().places : std::vector<RefactorPlace>()) {
                const auto v = std::ranges::find_if(vendor, [&](const std::string& g) { return FindScope::matches(g, x.path); });
                if (v != vendor.end()) out.insert(*v);
                else if (files.empty() || files.back().first != x.path) files.emplace_back(x.path, x.count);
                else files.back().second += x.count;
            }
            return [this, root, name, doing, refuse, first = read ? p.steps.back() : RefactorStep(), files, all = count.files(), exclude = std::vector<std::string>(out.begin(), out.end())] {
                status_.unnotify(doing);
                if (files.empty()) return refuse("Nothing in the project says " + name);
                auto next = [this, root, name, first, files, all, exclude] {
                    status_.ask(many(files.size(), "file says ", "files say ") + name + ". The new name (none: only count what is left):", "", [this, root, name, first, files, all, exclude](const std::string& now) -> std::string {
                        const std::string to(str_trim(now));
                        if (std::string why = refactor_to_wrong(first, to); !why.empty()) return why;
                        start_write(root, name, refactor_start(name, files, all, exclude, to.empty() ? std::nullopt : std::optional(to)), files.size());
                        return {};
                    }, AskKeep::kNever);
                };
                if (!status_.find_open()) return next();
                // (Something else is being typed in the box: a message that waits, not the question over it.)
                status_.notify_act(many(files.size(), "file says ", "files say ") + name, 0, "Write the plan\xE2\x80\xA6", next);
            };
        });
    }, AskKeep::kNever);
}

// The plan started, written in a file of its own and opened.
void RefactorStepsFeature::start_write(const std::string& root, const std::string& name, const std::string& text, size_t files) {
    const std::string base = root + "/" + std::string(kRefactorFolders[0]) + "/" + refactor_file_name(name);
    std::string path = base + ".toml", err;
    for (int n = 2; fs_kind(path); ++n) path = base + "-" + std::to_string(n) + ".toml";
    if (fs_mkdirs(parent_of(path), &err)) (void)fs_write(path, text, &err);
    if (!err.empty()) return status_.notify("Could not write " + path + ": " + err, 1);
    docs_.open_file(path);
    saved(path);
    status_.notify_act("Wrote " + path.substr(root.size() + 1) + ": " + many(files, "file says ", "files say ") + name + ". Change its steps to the ones you want", 0, "Show the refactors", [this] { show(); });
}

// ---------------------------------------------------------------- the tab

void RefactorStepsFeature::show() {
    Ui& u = ui();
    if (u.root.empty()) return status_.notify("Refactors: a project folder on this machine", 1);
    if (plan_files(u.root).empty()) return start();
    u.there = u.show = u.disk = true;
    u.ask(now_ns());
}

void RefactorStepsFeature::fill() {
    Ui& u = ui();
    if (!u.tab || !panels_.tab_open(u.tab) || !u.looked) return;
    RefactorPage page = refactor_page(u.looked->plans, u.looked->left, u.turned);
    if (page.text == u.shown) return;
    // The cursor stays at the row it was on, wherever that is now.
    i64 line = -1;
    const i64 at = panels_.tab_cursor_line(u.tab);
    if (at >= 0 && static_cast<size_t>(at) < u.rows.size()) {
        const RefactorLongRow& was = u.rows[static_cast<size_t>(at)];
        const auto same = std::ranges::find_if(page.rows, [&](const RefactorLongRow& r) { return r.kind == was.kind && r.plan == was.plan && r.step == was.step && r.place == was.place; });
        if (was.kind == RefactorLongRow::kPlan || was.kind == RefactorLongRow::kStep) {
            if (same != page.rows.end() && !(static_cast<size_t>(at) < page.rows.size() && page.rows[static_cast<size_t>(at)].kind == was.kind && page.rows[static_cast<size_t>(at)].step == was.step && page.rows[static_cast<size_t>(at)].plan == was.plan))
                line = same - page.rows.begin();
        }
    } else if (u.shown.empty()) {
        // (Opened: at the first step.)
        const auto step = std::ranges::find(page.rows, RefactorLongRow::kStep, &RefactorLongRow::kind);
        if (step != page.rows.end()) line = step - page.rows.begin();
    }
    u.rows = page.rows, u.shown = page.text;
    panels_.view_fill(u.tab, std::move(page.text), std::move(page.off), std::move(page.style), line, 0);
}

// Every place of a step in the quickfix list.
void RefactorStepsFeature::list(size_t plan, size_t step) {
    const Looked& k = *ui().looked;
    const RefactorLeft& l = k.left[plan][step];
    const std::string& name = k.plans[plan].steps[step].name;
    if (l.places.empty()) return status_.notify("Nothing is left of \"" + name + "\"");
    std::vector<ResultHit> hits;
    for (const RefactorPlace& x : l.places) {
        ResultHit h;
        h.path = k.root + "/" + x.path, h.line = x.line, h.col = x.col, h.len = x.len;
        if (x.text.empty()) h.label = x.what;
        hits.push_back(std::move(h));
    }
    panels_.quickfix(name + ": " + std::to_string(l.left) + " left", std::move(hits));
}

// What is left of a step replaced: its new text asked for and written in
// the plan where that names none, then every change looked over first.
void RefactorStepsFeature::replace(size_t plan, size_t step) {
    const Looked& k = *ui().looked;
    const RefactorStep& s = k.plans[plan].steps[step];
    if (!s.replaces()) return status_.notify("\"" + s.name + "\" searches for no text to replace", 1);
    if (!k.left[plan][step].left) return status_.notify("Nothing is left of \"" + s.name + "\"");
    if (s.to) return replace_show(k.root, s, k.left[plan][step]);
    status_.ask("Replace " + refactor_searched(s) + " with:", "", [this, root = k.root, path = k.plans[plan].path, s](const std::string& to) -> std::string {
        if (to.empty()) return "The new text (to take the old away, write to = \"\" in the plan)";
        if (std::string why = refactor_to_wrong(s, to); !why.empty()) return why;
        // (Found again: it may have been counted since.)
        const std::shared_ptr<const Looked> now = ui().looked;
        if (ui().root != root || !now) return {};
        for (size_t p = 0; p < now->plans.size(); ++p)
            for (size_t i = 0; now->plans[p].path == path && i < now->plans[p].steps.size(); ++i) {
                RefactorStep with = now->plans[p].steps[i];
                if (with.name != s.name || with.key() != s.key()) continue;
                with.to = to;
                set(p, {{i, {{"to", refactor_quoted(to)}}}});
                replace_show(root, with, now->left[p][i]);
                return {};
            }
        status_.notify("The plan changed: its step \"" + s.name + "\" is another now", 1);
        return {};
    }, AskKeep::kNever);
}

void RefactorStepsFeature::replace_show(const std::string& root, const RefactorStep& step, const RefactorLeft& left) {
    struct File {
        std::string path;  // in full
        std::shared_ptr<const std::string> text;  // (an open file's)
    };
    std::vector<File> files;
    for (const RefactorPlace& x : left.places)
        if (std::string full = root + "/" + x.path; files.empty() || files.back().path != full) files.push_back({std::move(full), nullptr});
    for (const Doc* d : docs_.open_docs()) {
        if (d->ed.path.empty() || !d->title.empty() || d->loading || !d->has_own_text()) continue;
        if (const auto it = std::ranges::find(files, full_path(d->ed.path), &File::path); it != files.end()) it->text = std::make_shared<const std::string>(d->ed.buf.text(0, d->ed.buf.size()));
    }
    RefactorAsk ask;
    ask.title = refactor_title(step);
    ask.what = "the replace of \"" + step.name + "\"";
    ask.done = "Replaced";
    ask.then = [this](bool made) {  // (what is left counted at once, not when the disk is next heard of)
        Ui& u = ui();
        if (made && u.there) u.disk = true, u.ask(now_ns());
    };
    tasks_.job([this, root, step, files = std::move(files), ask = std::move(ask)](std::stop_token stop) -> std::function<void()> {
        auto edit = std::make_shared<LspWorkspaceEdit>();
        edit->utf16 = false;
        for (const File& f : files) {
            if (stop.stop_requested()) return {};
            std::string text;
            if (f.text) text = *f.text;
            else if (!fs_read(f.path, &text, 64u << 20)) continue;
            else (void)encoding_searched(&text);  // (its places are the text's, as the preview reads it)
            std::vector<PlanEdit> edits;
            for (RefactorReplace& r : refactor_replaced(step, text)) edits.push_back({r.start, r.end, std::move(r.text), edits.size()});
            if (!edits.empty()) edit->files.push_back({f.path, plan_places(text, edits)});
        }
        return [this, root, edit, ask, name = step.name]() mutable {
            if (ui().root != root) return;  // (another project's)
            if (edit->files.empty()) return status_.notify("Nothing is left of \"" + name + "\"");
            ask.edit = edit;
            refactors_.refactor_show(std::move(ask));
        };
    });
}

bool RefactorStepsFeature::key(const SDL_KeyboardEvent& k) {
    if (!ui_ || !ui_->tab || !panels_.tab_in_front(ui_->tab) || !panels_.view_keys()) return false;
    if (k.mod & (SDL_KMOD_CTRL | SDL_KMOD_GUI | SDL_KMOD_ALT | SDL_KMOD_SHIFT)) return false;
    Ui& u = *ui_;
    const std::shared_ptr<const Looked> now = u.looked;
    const u64 at = docs_.front_cursor_line();
    const RefactorLongRow row = at < u.rows.size() ? u.rows[at] : RefactorLongRow{};
    if (!now || (row.kind != RefactorLongRow::kNone && (row.plan >= now->plans.size() || (row.kind != RefactorLongRow::kPlan && row.step >= now->plans[row.plan].steps.size())))) return false;
    const bool step = row.kind == RefactorLongRow::kStep || row.kind == RefactorLongRow::kPlace;
    const std::string plan_path = row.kind == RefactorLongRow::kNone ? std::string() : now->root + "/" + now->plans[row.plan].path;
    switch (k.key) {
        case SDLK_RETURN:
        case SDLK_KP_ENTER:
            if (row.kind == RefactorLongRow::kPlan) docs_.open_file(plan_path, true);
            else if (row.kind == RefactorLongRow::kStep) {
                std::pair<std::string, std::string> key(now->plans[row.plan].path, now->plans[row.plan].steps[row.step].name);
                if (!u.turned.erase(key)) u.turned.insert(std::move(key));
                fill();
            } else if (row.kind == RefactorLongRow::kPlace) {
                const RefactorPlace& x = now->left[row.plan][row.step].places[row.place];
                docs_.open_at(now->root + "/" + x.path, x.line, x.col);
            }
            return true;
        case SDLK_L:
            panels_.key_taken();
            if (step) list(row.plan, row.step);
            return true;
        case SDLK_R:
            panels_.key_taken();
            if (step) replace(row.plan, row.step);
            return true;
        case SDLK_E:
            panels_.key_taken();
            if (row.kind == RefactorLongRow::kPlan) docs_.open_file(plan_path, true);
            else if (step) docs_.open_at(plan_path, std::max<u32>(1, now->plans[row.plan].steps[row.step].line) - 1, 0);
            return true;
        case SDLK_X: {
            panels_.key_taken();
            if (!step) return true;
            const RefactorStep& s = now->plans[row.plan].steps[row.step];
            const u64 left = now->left[row.plan][row.step].left;
            if (s.done.empty() && left) status_.notify("\"" + s.name + "\" has " + std::to_string(left) + " left: it is finished once there are none", 1);
            else set(row.plan, {{row.step, {{"done", s.done.empty() ? "\"" + today() + "\"" : ""}}}});
            return true;
        }
        case SDLK_W: {
            panels_.key_taken();
            if (row.kind == RefactorLongRow::kNone) return true;
            // The step's, or on the plan's own line those of every step that has none.
            std::map<size_t, std::map<std::string, std::string>> values;
            const RefactorLongPlan& p = now->plans[row.plan];
            for (size_t s = 0; s < p.steps.size(); ++s)
                if (p.steps[s].counted() && (step ? s == row.step : p.steps[s].was < 0)) values[s]["was"] = std::to_string(now->left[row.plan][s].left);
            if (values.empty()) status_.notify(step ? "\"" + p.steps[row.step].name + "\" is ticked by hand: it counts nothing" : "Every step says how many there were at the start");
            else set(row.plan, values);
            return true;
        }
        case SDLK_N:
            panels_.key_taken();
            start();
            return true;
        default: return false;
    }
}

}  // namespace blit
