// Getting about the project: the quickfix list (Search in files' hits or
// the build's problems, gone through with ]q and :cnext, run over with :cdo,
// narrowed with :cfilter), the history searched for a piece of text (git's
// pickaxe) and another revision's files searched (git grep), structural
// search with ast-grep, the test or binding file of the one in front, and
// the index of the names pybind11 and nanobind give C++ functions in Python.
#include <SDL3/SDL.h>

#include <algorithm>
#include <cctype>
#include <cstring>
#include <map>
#include <set>

#include "app.hpp"
#include "datafile.hpp"
#include "engine.hpp"
#include "finder.hpp"
#include "fsio.hpp"
#include "gitpanel.hpp"
#include "json.hpp"
#include "regex.hpp"
#include "remote.hpp"

namespace blit {

namespace {

constexpr const char* kQuickfixTab = "Quickfix";

std::string leaf_of(const std::string& path) { return path.substr(path.rfind('/') + 1); }

std::string shell_quote(std::string_view s) {
    std::string out = "'";
    for (const char c : s) out += c == '\'' ? std::string("'\\''") : std::string(1, c);
    return out + "'";
}

// A program run to its end on the machine a folder is on (in that folder):
// what it printed, its exit status; false with *why if it could not run.
bool run_in(const std::string& folder, std::vector<std::string> argv, std::stop_token stop, std::string* out, std::string* err, int* code, std::string* why, u32 timeout_ms = 120'000) {
    std::string host, there = folder;
    if (!split_remote(folder, &host, &there)) host.clear(), there = folder;
    // (git takes its folder with -C; anything else is run through sh, in it.)
    if (!argv.empty() && argv[0] == "git") argv.insert(argv.begin() + 1, {"-C", there});
    else {
        std::string line = "cd " + shell_quote(there) + " && exec";
        for (const std::string& a : argv) line += " " + shell_quote(a);
        argv = {"/bin/sh", "-c", line};
    }
    return engine_capture(host, std::move(argv), {}, timeout_ms, stop, out, err, code, why);
}

}  // namespace

// ---------------------------------------------------------------- the quickfix list

void App::qf_set(std::string title, std::vector<ResultHit> items, const void* from) {
    qf_.title = std::move(title);
    qf_.items = std::move(items);
    qf_.at = -1;
    qf_.from = from;
    // (Its tab, if it is open, shows the new list.)
    if (const auto it = results_tabs_.find(kQuickfixTab); it != results_tabs_.end() && find_doc(it->second)) results_show(kQuickfixTab, qf_.items, nullptr);
}

// The build's problems (those with a file) as the list.
void App::qf_from_problems() {
    std::vector<ResultHit> items;
    for (const BuildProblem& p : build_problems()) {
        if (p.path.empty()) continue;
        ResultHit h;
        h.path = p.path, h.line = p.line ? p.line - 1 : 0, h.col = p.col ? p.col - 1 : 0;
        h.label = (p.severity == 1 ? "error: " : p.severity == 2 ? "warning: " : "note: ") + p.message;
        h.severity = p.severity;
        items.push_back(std::move(h));
    }
    if (!items.empty()) qf_set("Problems", std::move(items));
}

void App::qf_say(const std::string& text, bool error) {
    if (cfg_.modal) vim_.say(text);
    else notify(text, error ? 1 : 0);
    if (error) keep_message(text, 2);  // (applua.hpp's kError)
    dirty_ = true;
}

// To an entry: its file at its line and column, and "(3 of 12) what it is" said.
bool App::qf_go(i64 index) {
    if (qf_.items.empty()) return qf_say("E42: No Errors", true), false;
    if (index < 0 || index >= static_cast<i64>(qf_.items.size())) return qf_say("E553: No more items", true), false;
    const ResultHit& h = qf_.items[static_cast<size_t>(index)];
    qf_.at = index;
    if (find_open_) find_close(false);
    if (!go_to_place(h.path, h.line + 1, h.col + 1)) return false;
    if (cfg_.modal) vim_attach(), vim_mouse();
    std::string what = h.label.empty() ? h.text : h.label;
    const size_t a = what.find_first_not_of(" \t");
    what = a == std::string::npos ? std::string() : what.substr(a);
    qf_say("(" + std::to_string(index + 1) + " of " + std::to_string(qf_.items.size()) + ") " + (what.empty() ? leaf_of(h.path) : what));
    return true;
}

void App::qf_step(i64 by, bool ends) {
    if (qf_.items.empty()) return qf_say("E42: No Errors", true);
    const i64 n = static_cast<i64>(qf_.items.size());
    if (ends) return (void)qf_go(by < 0 ? 0 : n - 1);
    // (None gone to yet: ]q is the first, [q the last.)
    const i64 to = qf_.at < 0 ? (by > 0 ? by - 1 : n + by) : qf_.at + by;
    if (to < 0 || to >= n) {
        // As Vim: past the end is an error, but a count that goes past goes as far as there is.
        if ((by > 0 && qf_.at == n - 1) || (by < 0 && qf_.at == 0)) return qf_say("E553: No more items", true);
        return (void)qf_go(std::clamp<i64>(to, 0, n - 1));
    }
    qf_go(to);
}

void App::qf_open() {
    if (qf_.items.empty()) return qf_say("E42: No Errors", true);
    results_show(kQuickfixTab, qf_.items, nullptr);
}

void App::qf_close() {
    const auto it = results_tabs_.find(kQuickfixTab);
    Pane* where = nullptr;
    size_t at = 0;
    if (it == results_tabs_.end() || !find_doc(it->second, &where, &at)) return;
    Pane* const back = pane_;
    focus_pane(where);
    tab_close(at, true);
    for (const std::unique_ptr<Pane>& p : panes_)
        if (p.get() == back) focus_pane(back);
}

// :cdo CMD (each entry) and :cfdo CMD (each file once): the file opened, the
// cursor on the entry (the file's first, for :cfdo) and the command run
// there as if typed after ":". A file's entries are gone through from its
// last up, so that lines a command takes out or adds do not move those
// still to come. What changes is left unsaved, as in Vim (:wa saves it).
void App::qf_do(const std::string& cmd, bool per_file) {
    if (cmd.empty()) return qf_say("E471: Argument required", true);
    if (qf_.items.empty()) return qf_say("E42: No Errors", true);
    std::vector<std::string> files;
    std::map<std::string, std::vector<size_t>> by_file;
    for (size_t i = 0; i < qf_.items.size(); ++i) {
        const std::string& p = qf_.items[i].path;
        if (!by_file.contains(p)) files.push_back(p);
        by_file[p].push_back(i);
    }
    if (cfg_.modal) vim_attach();
    u64 ran = 0;
    std::string failed;
    for (const std::string& file : files) {
        std::vector<size_t> list = by_file[file];
        std::ranges::sort(list, [&](size_t a, size_t b) { return qf_.items[a].line != qf_.items[b].line ? qf_.items[a].line > qf_.items[b].line : qf_.items[a].col > qf_.items[b].col; });
        if (per_file) list = {list.back()};  // (the file's first entry)
        for (const size_t i : list) {
            const ResultHit& h = qf_.items[i];
            if (!go_to_place(h.path, h.line + 1, h.col + 1)) {
                failed = leaf_of(h.path);
                break;
            }
            if (pane_->doc->loading) {  // (another machine's, not here yet: nothing to run it in)
                failed = leaf_of(h.path);
                break;
            }
            vim_attach();
            vim_.say({});
            vim_.ex(pane_->doc->ed, cmd);
            vim_after(Vim::kHandled);
            ++ran;
            qf_.at = static_cast<i64>(i);
            const std::string& said = vim_.message();
            if (said.size() > 2 && said[0] == 'E' && std::isdigit(static_cast<u8>(said[1])) && !said.starts_with("E486")) {  // (a pattern not found on one line is no reason to stop)
                qf_say(said, true);
                return;
            }
        }
    }
    qf_say(std::string(per_file ? ":cfdo" : ":cdo") + " ran " + std::to_string(ran) + (ran == 1 ? " time" : " times") + " in " + std::to_string(files.size()) +
           (files.size() == 1 ? " file" : " files") + (failed.empty() ? std::string() : "; stopped at " + failed) + " (not saved: :wa saves them)");
}

// :cfilter /pat/ (or 'pat', or pat): the entries whose text or file name
// has a match; with !, those that have none. Vim's pattern, its case as
// 'ignorecase' and 'smartcase' say.
void App::qf_filter(const std::string& arg, bool invert) {
    std::string pat = arg;
    while (!pat.empty() && pat.front() == ' ') pat.erase(0, 1);
    while (!pat.empty() && pat.back() == ' ') pat.pop_back();
    if (pat.size() >= 2 && (pat.front() == '/' || pat.front() == '\'' || pat.front() == '"') && pat.back() == pat.front()) pat = pat.substr(1, pat.size() - 2);
    if (pat.empty()) return qf_say("E471: Argument required", true);
    if (qf_.items.empty()) return qf_say("E42: No Errors", true);
    // (Vim's pattern, as / reads it: one with nothing special in it is looked for as text.)
    const Vim::Pattern p = Vim::make_pattern(pat, true, !cfg_.ignore_case);
    if (p.bad()) return qf_say(p.error, true);
    std::vector<ResultHit> kept;
    for (const ResultHit& h : qf_.items) {
        const std::string_view text = h.label.empty() ? std::string_view(h.text) : std::string_view(h.label);
        const bool hit = Vim::match_in(text, p, 0) != std::string_view::npos || Vim::match_in(h.path, p, 0) != std::string_view::npos;
        if (hit != invert) kept.push_back(h);
    }
    const size_t was = qf_.items.size();
    qf_set(qf_.title + (invert ? " !" : " ") + "/" + pat + "/", std::move(kept));
    qf_say(std::to_string(qf_.items.size()) + " of " + std::to_string(was) + (was == 1 ? " entry" : " entries") + " kept");
}

bool App::qf_ex(const VimRequest& q) {
    const std::string& n = q.name;
    auto is = [&](std::initializer_list<const char*> names) { return std::ranges::any_of(names, [&](const char* x) { return n == x; }); };
    const i64 count = q.arg.empty() ? 1 : std::max<i64>(1, std::strtoll(q.arg.c_str(), nullptr, 10));
    if (is({"cn", "cne", "cnext"})) return qf_step(count), true;
    if (is({"cp", "cpr", "cprev", "cprevious", "cN", "cNext", "cNe"})) return qf_step(-count), true;
    if (is({"cfir", "cfirst", "cr", "crewind"})) return q.arg.empty() ? qf_step(-1, true) : (void)qf_go(count - 1), true;
    if (is({"cla", "clast"})) return q.arg.empty() ? qf_step(1, true) : (void)qf_go(count - 1), true;
    if (is({"cc"})) return (void)qf_go(q.arg.empty() ? std::max<i64>(qf_.at, 0) : count - 1), true;
    if (is({"cope", "copen", "cw", "cwindow"})) return qf_open(), true;
    if (is({"ccl", "cclose"})) return qf_close(), true;
    if (is({"cdo"})) return qf_do(q.arg, false), true;
    if (is({"cfdo"})) return qf_do(q.arg, true), true;
    if (is({"cfilter", "Cfilter", "cfil"})) return qf_filter(q.arg, q.force), true;
    if (is({"cl", "clist"})) {
        if (qf_.items.empty()) return qf_say("E42: No Errors", true), true;
        std::vector<std::string> lines;
        const std::string* root = panel_root();
        for (size_t i = 0; i < qf_.items.size() && i < 2000; ++i) {
            const ResultHit& h = qf_.items[i];
            std::string path = h.path;
            if (root && path.starts_with(*root + "/")) path = path.substr(root->size() + 1);
            std::string what = h.label.empty() ? h.text : h.label;
            const size_t a = what.find_first_not_of(" \t");
            what = a == std::string::npos ? std::string() : what.substr(a);
            lines.push_back(std::string(static_cast<i64>(i) == qf_.at ? ">" : " ") + std::to_string(i + 1) + " " + path + ":" + std::to_string(h.line + 1) + ":" +
                            std::to_string(h.col + 1) + " " + what);
        }
        vim_float("Quickfix: " + qf_.title, std::move(lines));
        return true;
    }
    return false;
}

std::string App::qf_dump() const {
    if (qf_.items.empty()) return "quickfix: none";
    std::string out = "quickfix [" + qf_.title + "] " + std::to_string(qf_.items.size()) + " at " + std::to_string(qf_.at + 1) + " :";
    for (size_t i = 0; i < qf_.items.size() && i < 8; ++i) out += " " + leaf_of(qf_.items[i].path) + ":" + std::to_string(qf_.items[i].line + 1);
    return out;
}

// ---------------------------------------------------------------- history and other revisions

// "Git: Find the commits that added or removed text…" (git log -S, the
// pickaxe; with regex, -G: a changed line matches): the commits, newest
// first, in a list; one chosen opens with its diff.
void App::git_pickaxe(bool regex) {
    const std::string dir = git_folder();
    if (!cfg_.git || dir.empty()) return notify(cfg_.git ? "Not in a git repository" : "git is off (git.enabled)", 1);
    std::string start;
    if (const Editor& ed = pane_->doc->ed; ed.has_selection() && ed.sel_max() - ed.sel_min() < 200) start = ed.buf.text(ed.sel_min(), ed.sel_max() - ed.sel_min());
    if (start.find('\n') != std::string::npos) start.clear();
    find_choose(kFindInput, regex ? "Commits that changed a line matching" : "Commits that added or removed", start, [this, dir, regex](const std::string& what) {
        if (what.empty()) return;
        notify("Searching the history for " + what + "\xE2\x80\xA6");
        cpp_job([dir, regex, what](std::stop_token stop) -> std::function<void(App&)> {
            std::string out, err, why;
            int code = 0;
            const bool ran = run_in(dir, {"git", "log", (regex ? "-G" : "-S") + what, "--date=short", "--format=%H%x09%h%x09%ad%x09%an%x09%s"}, stop, &out, &err, &code, &why);
            return [=](App& a) {
                if (!ran || code != 0) return a.notify("git log: " + (ran ? err.substr(0, err.find('\n')) : why), 1);
                std::vector<std::string> hashes, rows;
                for (size_t at = 0; at < out.size();) {
                    size_t nl = out.find('\n', at);
                    if (nl == std::string::npos) nl = out.size();
                    std::vector<std::string> f;
                    for (std::string_view line(out.data() + at, nl - at); !line.empty() || f.size() < 5;) {  // (tabs between: the subject, last, may have its own)
                        const size_t us = f.size() == 4 ? std::string_view::npos : line.find('\t');
                        f.emplace_back(line.substr(0, us));
                        if (us == std::string_view::npos) break;
                        line.remove_prefix(us + 1);
                    }
                    at = nl + 1;
                    if (f.size() < 5) continue;
                    hashes.push_back(f[0]);
                    rows.push_back(f[1] + "  " + f[2] + "  " + f[4] + "  \xC2\xB7 " + f[3]);
                }
                if (rows.empty()) return a.notify(std::string("No commit ") + (regex ? "changed a line matching " : "added or removed ") + what);
                a.find_choose_item(std::to_string(rows.size()) + (rows.size() == 1 ? " commit with " : " commits with ") + what, std::move(rows), [&a, hashes](int i) {
                    if (i < 0 || static_cast<size_t>(i) >= hashes.size()) return;
                    a.git_open_view({"show", "--stat", "--patch", "--no-ext-diff", hashes[static_cast<size_t>(i)]}, hashes[static_cast<size_t>(i)].substr(0, 10), gitui::kViewOther, {});
                });
            };
        });
    });
}

// "Git: Search the files at a revision…" (git grep REV): the revision, then
// the text (as it stands; small letters either case); the lines found in a
// list, one chosen opened as the file was at that revision, read only.
void App::git_grep_rev() {
    const std::string dir = git_folder();
    if (!cfg_.git || dir.empty()) return notify(cfg_.git ? "Not in a git repository" : "git is off (git.enabled)", 1);
    find_choose(kFindInput, "Search the files at the revision", "HEAD~1", [this, dir](const std::string& rev) {
        if (rev.empty()) return;
        find_choose(kFindInput, "Search " + rev + " for", find_typed(), [this, dir, rev](const std::string& what) {
            if (what.empty()) return;
            const bool any_case = std::none_of(what.begin(), what.end(), [](char c) { return c >= 'A' && c <= 'Z'; });
            cpp_job([dir, rev, what, any_case](std::stop_token stop) -> std::function<void(App&)> {
                std::string out, err, why;
                int code = 0;
                std::vector<std::string> argv = {"git", "grep", "-n", "-I", "--column", "--full-name", "-F"};
                if (any_case) argv.push_back("-i");
                argv.insert(argv.end(), {"-e", what, rev, "--"});
                const bool ran = run_in(dir, std::move(argv), stop, &out, &err, &code, &why);
                return [=](App& a) {
                    if (!ran || code > 1) return a.notify("git grep: " + (ran ? err.substr(0, err.find('\n')) : why), 1);
                    struct Hit {
                        std::string rel;
                        u32 line, col;
                    };
                    std::vector<Hit> hits;
                    std::vector<std::string> rows;
                    for (size_t at = 0; at < out.size() && hits.size() < 20000;) {
                        size_t nl = out.find('\n', at);
                        if (nl == std::string::npos) nl = out.size();
                        const std::string_view line(out.data() + at, nl - at);
                        at = nl + 1;
                        // REV:path:line:column:text (the path's end: the first ":N:N:" after the revision)
                        std::string_view rest = line;
                        if (rest.starts_with(rev + ":")) rest.remove_prefix(rev.size() + 1);
                        size_t z0 = std::string_view::npos, z1 = 0, z2 = 0;
                        for (size_t k = rest.find(':'); k != std::string_view::npos; k = rest.find(':', k + 1)) {
                            size_t d1 = k + 1;
                            while (d1 < rest.size() && std::isdigit(static_cast<unsigned char>(rest[d1]))) ++d1;
                            if (d1 == k + 1 || d1 >= rest.size() || rest[d1] != ':') continue;
                            size_t d2 = d1 + 1;
                            while (d2 < rest.size() && std::isdigit(static_cast<unsigned char>(rest[d2]))) ++d2;
                            if (d2 == d1 + 1 || d2 >= rest.size() || rest[d2] != ':') continue;
                            z0 = k, z1 = d1, z2 = d2;
                            break;
                        }
                        if (z0 == std::string_view::npos) continue;
                        const std::string_view name = rest.substr(0, z0);
                        const u32 ln = static_cast<u32>(std::strtoul(std::string(rest.substr(z0 + 1, z1 - z0 - 1)).c_str(), nullptr, 10));
                        const u32 col = static_cast<u32>(std::strtoul(std::string(rest.substr(z1 + 1, z2 - z1 - 1)).c_str(), nullptr, 10));
                        std::string_view text = rest.substr(z2 + 1);
                        while (!text.empty() && (text.front() == ' ' || text.front() == '\t')) text.remove_prefix(1);
                        hits.push_back({std::string(name), ln ? ln - 1 : 0, col ? col - 1 : 0});
                        rows.push_back(std::string(name) + ":" + std::to_string(ln) + "  " + std::string(text.substr(0, 300)));
                    }
                    if (rows.empty()) return a.notify("Nothing at " + rev + " has " + what);
                    a.find_choose_item(rev + ": " + std::to_string(rows.size()) + (rows.size() == 1 ? " line has " : " lines have ") + what, std::move(rows), [&a, hits, rev](int i) {
                        if (i < 0 || static_cast<size_t>(i) >= hits.size()) return;
                        const Hit& h = hits[static_cast<size_t>(i)];
                        a.git_blame_open(rev, h.rel, h.line, false);
                    });
                };
            });
        });
    });
}

// ---------------------------------------------------------------- structural search

// ast-grep (sg, or ast-grep, on the PATH of the project's machine): its
// pattern ("foo($A, $B)") over the project, the matches as a results tab
// and the quickfix list; with replace, its rewrite ("bar($B, $A)") put in
// the files once asked.
void App::structural_search(bool replace) {
    const std::string* root = panel_root();
    const std::string dir = root ? *root : default_workdir();
    find_choose(kFindInput, replace ? "Structural replace: pattern (ast-grep)" : "Structural search: pattern (ast-grep)", {}, [this, dir, replace](const std::string& pat) {
        if (pat.empty()) return;
        if (!replace) return structural_run(dir, pat, {}, false);
        find_choose(kFindInput, "Rewrite " + pat + " as", pat, [this, dir, pat](const std::string& rewrite) {
            if (!rewrite.empty()) structural_run(dir, pat, rewrite, false);
        });
    });
}

// ast-grep run: its matches listed (with rewrite, how many asked about
// first), or with apply its rewrite put in the files.
void App::structural_run(const std::string& dir, const std::string& pat, const std::string& rewrite, bool apply) {
    notify(apply ? "Rewriting with ast-grep\xE2\x80\xA6" : "Searching with ast-grep\xE2\x80\xA6");
    cpp_job([dir, pat, rewrite, apply](std::stop_token stop) -> std::function<void(App&)> {
        std::string host, there;
        if (!split_remote(dir, &host, &there)) host.clear();
        std::string prog = Engine::which(host, "ast-grep");
        if (prog.empty()) {  // (sg is its other name; but on Linux sg is also "run as another group": asked which it is)
            prog = Engine::which(host, "sg");
            std::string out, err, why;
            int code = 0;
            if (!prog.empty() && (!run_in(dir, {prog, "--version"}, stop, &out, &err, &code, &why) || code != 0 || out.find("ast-grep") == std::string::npos)) prog.clear();
        }
        if (prog.empty()) return [](App& a) { a.notify("Structural search needs ast-grep, and it is not installed (no ast-grep or sg on the PATH): https://ast-grep.github.io", 1); };
        std::vector<std::string> argv = {prog, "run", "--pattern", pat};
        if (!rewrite.empty()) argv.insert(argv.end(), {"--rewrite", rewrite});
        if (apply) argv.push_back("--update-all");
        else argv.push_back("--json=stream");
        argv.push_back(".");
        std::string out, err, why;
        int code = 0;
        const bool ran = run_in(dir, std::move(argv), stop, &out, &err, &code, &why);
        return [=](App& a) {
            if (!ran) return a.notify("ast-grep: " + why, 1);
            if (apply) {
                if (code != 0) return a.notify("ast-grep: " + err.substr(0, err.find('\n')), 1);
                a.reload_changed();
                return a.notify("ast-grep rewrote the matches of " + pat);
            }
            std::vector<ResultHit> hits;
            std::set<std::string> files;
            for (size_t at = 0; at < out.size();) {
                size_t nl = out.find('\n', at);
                if (nl == std::string::npos) nl = out.size();
                json::Doc j;
                if (j.parse(out.substr(at, nl - at)) && j.root().is_object()) {
                    const json::Value m = j.root();
                    ResultHit h;
                    std::string file(m["file"].str());
                    h.path = file.starts_with("/") ? file : dir + "/" + (file.starts_with("./") ? file.substr(2) : file);
                    h.line = static_cast<u32>(m["range"]["start"]["line"].number());
                    h.col = static_cast<u32>(m["range"]["start"]["column"].number());
                    const std::string_view lines = m["lines"].str();
                    h.text = std::string(lines.substr(0, lines.find('\n')));
                    if (!m["replacement"].str().empty()) h.label = "\xE2\x86\x92 " + std::string(m["replacement"].str());
                    files.insert(h.path);
                    hits.push_back(std::move(h));
                }
                at = nl + 1;
            }
            if (hits.empty()) return a.notify(code > 1 || !err.empty() ? "ast-grep: " + err.substr(0, err.find('\n')) : "Nothing matches " + pat);
            if (!rewrite.empty()) {  // asked first: how many, and where
                const size_t n = hits.size(), nf = files.size();
                a.qf_set("Structural: " + pat, hits);
                a.find_choose_item("Rewrite " + std::to_string(n) + (n == 1 ? " match in " : " matches in ") + std::to_string(nf) + (nf == 1 ? " file?" : " files?"),
                                   {"Rewrite them", "Not now"}, [&a, dir, pat, rewrite](int i) {
                                       if (i != 0) return;
                                       a.structural_run(dir, pat, rewrite, true);
                                   });
                return;
            }
            a.qf_set("Structural: " + pat, hits);
            a.results_show("Structural: " + pat, std::move(hits), nullptr);
        };
    });
}

}  // namespace blit
