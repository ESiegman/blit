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
#include "appcommands.hpp"
#include "appvim.hpp"
#include "applsp.hpp"
#include "appgit.hpp"
#include "builds.hpp"
#include "strutil.hpp"
#include "shell.hpp"
#include "datafile.hpp"
#include "engine.hpp"
#include "finder.hpp"
#include "findmore.hpp"
#include "fsio.hpp"
#include "gitpanel.hpp"
#include "vcs.hpp"
#include "json.hpp"
#include "lsp.hpp"
#include "missing.hpp"
#include "regex.hpp"
#include "remote.hpp"
#include "vim.hpp"

namespace blit {

namespace {

constexpr const char* kQuickfixTab = "Quickfix";

std::string leaf_of(const std::string& path) { return std::string(path_base(path)); }

// A program run to its end on the machine a folder is on (in that folder):
// what it printed, its exit status; false with *why if it could not run.
bool run_in(const std::string& folder, std::vector<std::string> argv, std::stop_token stop, std::string* out, std::string* err, int* code, std::string* why, u32 timeout_ms = 120'000) {
    std::string host, there = folder;
    if (!split_remote(folder, &host, &there)) host.clear(), there = folder;
    // (git takes its folder with -C; anything else is run through sh, in it.)
    if (!argv.empty() && argv[0] == "git") {
        argv.insert(argv.begin() + 1, {"-C", there});
        const std::vector<std::string> guard = git_guard("git", folder);  // (in a folder not trusted: git.hpp)
        argv.insert(argv.begin() + 1, guard.begin(), guard.end());
    }
    else {
        std::string line = "cd " + sh_quote(there) + " && exec";
        for (const std::string& a : argv) line += " " + sh_quote(a);
        argv = {"/bin/sh", "-c", line};
    }
    return engine_capture(host, std::move(argv), {}, timeout_ms, stop, out, err, code, why);
}

// The word at an offset (letters, digits, underscores), and the one before
// it with a dot between ("mymod" for mymod.foo), if any.
std::string word_at(const Buffer& b, u64 at, std::string* qualifier) {
    auto wordy = [](char c) { return std::isalnum(static_cast<unsigned char>(c)) || c == '_'; };
    const u64 line = b.line_of(at), ls = b.line_start(line);
    const std::string t = b.text(ls, std::min<u64>(b.line_count() > line + 1 ? b.line_start(line + 1) - ls : b.size() - ls, 4096));
    size_t i = static_cast<size_t>(std::min<u64>(at - ls, t.size()));
    if ((i >= t.size() || !wordy(t[i])) && i > 0 && wordy(t[i - 1])) --i;
    if (i >= t.size() || !wordy(t[i])) return {};
    size_t a = i, e = i;
    while (a > 0 && wordy(t[a - 1])) --a;
    while (e < t.size() && wordy(t[e])) ++e;
    if (qualifier) {
        qualifier->clear();
        if (a > 1 && t[a - 1] == '.' && wordy(t[a - 2])) {
            size_t q = a - 1;
            while (q > 0 && wordy(t[q - 1])) --q;
            *qualifier = t.substr(q, a - 1 - q);
        }
    }
    return t.substr(a, e - a);
}

}  // namespace

// ---------------------------------------------------------------- the quickfix list

void App::qf_set(std::string title, std::vector<ResultHit> items, const void* from) {
    qf_.title = std::move(title);
    qf_.items = std::move(items);
    qf_.at = -1;
    qf_.from = from;
    // (Its tab, if it is open, shows the new list.)
    if (loc_in_) return;
    if (const auto it = results_tabs_.find(kQuickfixTab); it != results_tabs_.end() && find_doc(it->second)) results_show(kQuickfixTab, qf_.items, nullptr);
}

// The build's problems (those with a file) as the list.
void App::qf_from_problems() {
    std::vector<ResultHit> items;
    for (const BuildProblem& p : builds().build_problems()) {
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
    if (cfg_.modal) vim_->say(text);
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
// All or nothing: stopped by an error (or a file that cannot be opened),
// the files it changed are taken back; done, it is one change to files
// (appfiletx.cpp) that "Undo the last change to files" takes back whole.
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
    std::vector<FilesUndo::Open> touched;  // (each file's tab as it was before the first command ran in it)
    auto touch = [&](Doc& d) {
        if (std::ranges::none_of(touched, [&](const FilesUndo::Open& o) { return o.doc == d.id; })) touched.push_back(files_open_before(d));
    };
    auto end = [&](const std::string& error) {
        FilesUndo undo{FileTx{std::string(per_file ? "the :cfdo" : "the :cdo"), 0, {}}, {}, {}};
        for (FilesUndo::Open& o : touched) {
            Doc* d = find_doc(o.doc);
            if (!d || d->ed.save_point() == o.before) continue;
            if (!error.empty()) {
                (void)d->ed.undo_to(o.before);  // (taken back: all or nothing)
                continue;
            }
            files_open_after(o, *d);
            undo.open.push_back(std::move(o));
        }
        for (const std::unique_ptr<Pane>& p : panes_) p->cache_rev = ~0ull;
        if (undo.open.size() > 1) files_keep(std::move(undo));
    };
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
            vim_->say({});
            touch(*pane_->doc);
            vim_->ex(pane_->doc->ed, cmd);
            vim_after(Vim::kHandled);
            ++ran;
            qf_.at = static_cast<i64>(i);
            const std::string said = vim_->message();
            if (said.size() > 2 && said[0] == 'E' && std::isdigit(static_cast<u8>(said[1])) && !said.starts_with("E486")) {  // (a pattern not found on one line is no reason to stop)
                end(said);
                qf_say(said + " (nothing changed)", true);
                return;
            }
        }
        if (!failed.empty()) break;
    }
    end(failed);
    if (!failed.empty()) return qf_say(std::string(per_file ? ":cfdo" : ":cdo") + " stopped at " + failed + ", which cannot be opened: nothing changed", true);
    qf_say(std::string(per_file ? ":cfdo" : ":cdo") + " ran " + std::to_string(ran) + (ran == 1 ? " time" : " times") + " in " + std::to_string(files.size()) +
           (files.size() == 1 ? " file" : " files") + " (not saved: :wa saves them)");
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
    const Vim::Pattern p = Vim::make_pattern(pat, true, !cfg_.ignore_case, false, cfg_.smart_case);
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

// The location list's commands: the split's own list, gone through as the
// quickfix list is (each :l one is its :c one, on it). :lvimgrep /pat/ and
// :lgrep pat fill it with the matches in the file in front (Vim's
// pattern); :lopen and :lwindow list it as :llist does.
bool App::loc_ex(const VimRequest& q) {
    static constexpr std::pair<std::string_view, std::string_view> kAs[] = {
        {"lne", "cnext"},    {"lnext", "cnext"},   {"lp", "cprev"},     {"lprev", "cprev"},   {"lprevious", "cprev"}, {"lN", "cprev"},     {"lNext", "cprev"},
        {"lNe", "cprev"},    {"lfir", "cfirst"},   {"lfirst", "cfirst"}, {"lr", "cfirst"},    {"lrewind", "cfirst"},  {"lla", "clast"},    {"llast", "clast"},
        {"ll", "cc"},        {"lop", "clist"},     {"lopen", "clist"},  {"lw", "clist"},      {"lwindow", "clist"},   {"lli", "clist"},    {"llist", "clist"},
        {"ldo", "cdo"},      {"lfdo", "cfdo"},     {"lfil", "cfilter"}, {"lfilter", "cfilter"}, {"Lfilter", "cfilter"}, {"lcl", "cclose"}, {"lclose", "cclose"}};
    const std::string& n = q.name;
    Pane* const p = pane_;
    const u64 split = p->id;
    Quickfix& loc = loc_[split];
    // A quickfix command run on the split's list, the quickfix list itself put
    // aside meanwhile. (The split it is of: going to an entry may have brought
    // another to the front, and the command may have closed it, its list with it.)
    const auto on_list = [&](const std::function<void()>& run) {
        Quickfix kept = std::exchange(qf_, std::move(loc));
        loc_in_ = true;
        run();
        loc_in_ = false;
        Quickfix now = std::exchange(qf_, std::move(kept));
        if (std::ranges::any_of(panes_, [&](const std::unique_ptr<Pane>& x) { return x->id == split; })) loc_[split] = std::move(now);
        else loc_.erase(split);
    };
    if (n == "lv" || n == "lvimgrep" || n == "lvim" || n == "lgr" || n == "lgrep") {
        // (/pat/ with its flags, or the pattern alone; the file in front, `%` or nothing.)
        std::string arg = q.arg, pat;
        while (!arg.empty() && arg.front() == ' ') arg.erase(0, 1);
        if (!arg.empty() && !std::isalnum(static_cast<u8>(arg[0])) && arg[0] != '\\') {
            const char sep = arg[0];
            const size_t end = arg.find(sep, 1);
            pat = arg.substr(1, end == std::string::npos ? std::string::npos : end - 1);
            arg = end == std::string::npos ? std::string() : arg.substr(end + 1);
            while (!arg.empty() && (arg.front() == 'g' || arg.front() == 'j' || arg.front() == 'f')) arg.erase(0, 1);
        } else {
            const size_t sp = arg.find(' ');
            pat = arg.substr(0, sp);
            arg = sp == std::string::npos ? std::string() : arg.substr(sp);
        }
        while (!arg.empty() && arg.front() == ' ') arg.erase(0, 1);
        while (!arg.empty() && arg.back() == ' ') arg.pop_back();
        if (pat.empty()) return qf_say("E35: No previous regular expression", true), true;
        if (!arg.empty() && arg != "%") return qf_say("A location list is of the file in front here: :" + n + " /" + pat + "/ %", true), true;
        const Vim::Pattern pt = Vim::make_pattern(pat, true, !cfg_.ignore_case, false, cfg_.smart_case);
        if (pt.bad()) return qf_say(pt.error, true), true;
        const Editor& ed = p->doc->ed;
        const std::string path = ed.path.empty() ? std::string() : full_path(ed.path);
        if (path.empty()) return qf_say("E32: No file name", true), true;
        std::vector<ResultHit> hits;
        for (u64 l = 0, lines = ed.buf.line_count(); l < lines && hits.size() < 10000; ++l) {
            const std::string t = ed.buf.text(ed.buf.line_start(l), std::min<u64>(ed.line_end(l) - ed.buf.line_start(l), 1u << 16));
            if (const size_t at = Vim::match_in(t, pt, 0); at != std::string_view::npos) {
                ResultHit h;
                h.path = path, h.line = static_cast<u32>(l), h.col = static_cast<u32>(at), h.text = t;
                hits.push_back(std::move(h));
            }
        }
        if (hits.empty()) return qf_say("E480: No match: " + pat, true), true;
        loc.title = ":" + n + " /" + pat + "/";
        loc.items = std::move(hits);
        loc.at = -1;
        on_list([&] { qf_go(0); });
        return true;
    }
    const auto it = std::ranges::find_if(kAs, [&](const auto& a) { return a.first == n; });
    if (it == std::end(kAs)) return false;
    if (it->second == "cclose") return true;  // (listed in a box, which goes by itself)
    if (loc.items.empty()) return qf_say("E776: No location list", true), true;
    VimRequest as = q;
    as.name = std::string(it->second);
    on_list([&] { qf_ex(as); });
    return true;
}

bool App::qf_ex(const VimRequest& q) {
    const std::string& n = q.name;
    if (!loc_in_ && n.size() >= 2 && (n[0] == 'l' || n[0] == 'L') && loc_ex(q)) return true;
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
        modal().float_box("Quickfix: " + qf_.title, std::move(lines));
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
    const std::string dir = git().folder();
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
                    a.git().open_view(a.git().vcs().show(hashes[static_cast<size_t>(i)]), hashes[static_cast<size_t>(i)].substr(0, 10), gitui::kViewOther, {});
                });
            };
        });
    });
}

// "Git: Search the files at a revision…" (git grep REV): the revision, then
// the text (as it stands; small letters either case); the lines found in a
// list, one chosen opened as the file was at that revision, read only.
void App::git_grep_rev() {
    const std::string dir = git().folder();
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
                        a.git().blame_open(rev, h.rel, h.line, false);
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

namespace {

constexpr u64 kStructuralMost = 1ull << 30;  // (the largest file kept to be put back)

// What ast-grep says it matched (--json=stream), run in `dir`.
std::vector<ResultHit> structural_read(const std::string& out, const std::string& dir) {
    std::vector<ResultHit> hits;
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
            hits.push_back(std::move(h));
        }
        at = nl + 1;
    }
    return hits;
}

}  // namespace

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
        if (prog.empty()) return [host](App& a) { a.notify("Structural search needs ast-grep, and it is not installed (no ast-grep or sg on the PATH): " + not_installed("ast-grep", host), 1); };
        std::vector<std::string> argv = {prog, "run", "--pattern", pat};
        if (!rewrite.empty()) argv.insert(argv.end(), {"--rewrite", rewrite});
        std::vector<std::string> list = argv;
        list.insert(list.end(), {"--json=stream", "."});
        if (apply) argv.insert(argv.end(), {"--update-all", "."});
        else argv = list;
        std::string out, err, why;
        int code = 0;
        // Before it writes: the files it is to change, as they are, for "Undo the last change to files".
        std::vector<FileStep> steps;
        if (apply) {
            if (!run_in(dir, std::move(list), stop, &out, &err, &code, &why)) return [why](App& a) { a.notify("ast-grep: " + why, 1); };
            std::set<std::string> files;
            for (const ResultHit& h : structural_read(out, dir)) files.insert(h.path);
            for (const std::string& f : files) {
                FileStep s{FileStep::kText, f, {}, {}, {}};
                if (!fs_read_whole(f, &s.before, &why, kStructuralMost, stop))
                    return [f, why](App& a) { a.notify("Nothing rewritten: " + leaf_of(f) + " could not be read first, to be put back if asked: " + why, 1); };
                steps.push_back(std::move(s));
            }
            out.clear(), err.clear();
        }
        const bool ran = run_in(dir, std::move(argv), stop, &out, &err, &code, &why);
        // (Looked at also when it went wrong: it may have written some of them.)
        std::string unread;
        for (FileStep& s : steps)
            if (std::string no; !fs_read_whole(s.path, &s.after, &no, kStructuralMost, {})) s.after = s.before, unread = leaf_of(s.path);
        std::erase_if(steps, [](const FileStep& s) { return s.before == s.after; });
        return [=](App& a) {
            if (apply) {
                a.files_keep(FilesUndo{FileTx{"the structural replace", 0, steps}, {}, {}});
                if (!unread.empty()) a.notify("\"Undo the last change to files\" leaves out " + unread + ": it could not be read after ast-grep wrote it", 1);
                if (!steps.empty()) a.reload_changed();
            }
            if (!ran) return a.notify("ast-grep: " + why, 1);
            if (apply) {
                if (code != 0) return a.notify("ast-grep: " + err.substr(0, err.find('\n')), 1);
                return a.notify(steps.empty() ? "ast-grep changed nothing: no file matches " + pat + " now" : "ast-grep rewrote the matches of " + pat);
            }
            std::vector<ResultHit> hits = structural_read(out, dir);
            std::set<std::string> files;
            for (const ResultHit& h : hits) files.insert(h.path);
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

// ---------------------------------------------------------------- pybind11 and nanobind

// What a binding file says: each name Python gets, the C++ it is bound to,
// and where; and, for the definitions of that C++, where each is.
struct App::Bindings {
    struct Def {
        std::string py;    // the name in Python: "foo", "Widget", "Widget.draw"
        std::string cpp;   // the C++ as written after the "&" ("ns::cpp_foo", "Widget::draw"; a class: its type; a lambda: "")
        std::string module;  // the module it is in (PYBIND11_MODULE's or NB_MODULE's name)
        std::string path;  // the binding file, in full
        u32 line = 0, col = 0;
        char kind = 'f';   // 'f' a function, 'm' a method, 'c' a class, 'a' an attribute or property
    };
    struct Place {
        std::string path;
        u32 line = 0, col = 0;
        std::string text;
    };
    struct File {
        std::string path;
        std::vector<std::string> modules, includes;
    };
    std::vector<Def> defs;
    std::vector<File> files;
    std::map<std::string, std::vector<Place>> found;  // a C++ name's last part: where it is defined
    std::string root;
    u64 made_ns = 0;
    bool busy = false, ready = false;
    std::function<void()> then;  // (asked for before it was ready: done once it is)
};

namespace {

bool is_cpp_source(std::string_view p) {
    for (const std::string_view e : {".cpp", ".cc", ".cxx", ".c++", ".cu"})
        if (p.ends_with(e)) return true;
    return false;
}
bool is_cpp_any(std::string_view p) {
    if (is_cpp_source(p)) return true;
    for (const std::string_view e : {".c", ".h", ".hpp", ".hh", ".hxx", ".inl", ".ipp"})
        if (p.ends_with(e)) return true;
    return false;
}

std::string_view last_part(std::string_view cpp) {
    const size_t at = cpp.rfind("::");
    return at == std::string_view::npos ? cpp : cpp.substr(at + 2);
}

// Where the string or character literal that opens at `i` ends (past its
// closing quote; npos: it does not): \" steps over the quote, and a raw
// string, R"x(...)x", goes to its own end. A digit's separator (1'000) is none.
size_t literal_end(std::string_view t, size_t i) {
    const char q = t[i];
    const auto named = [&](size_t k) { return std::isalnum(static_cast<unsigned char>(t[k])) || t[k] == '_'; };
    size_t p = i;  // (the letters before it: R, u8R, LR; a longer name's last letter is no such)
    while (p > 0 && named(p - 1)) --p;
    const std::string_view pre = t.substr(p, i - p);
    if (q == '\'' && !pre.empty() && pre != "L" && pre != "u" && pre != "U" && pre != "u8") return i + 1;
    if (q == '"' && (pre == "R" || pre == "LR" || pre == "uR" || pre == "UR" || pre == "u8R")) {
        const size_t open = t.find('(', i + 1);
        if (open == std::string_view::npos || open - i - 1 > 16) return std::string_view::npos;
        const std::string close = ")" + std::string(t.substr(i + 1, open - i - 1)) + "\"";
        const size_t at = t.find(close, open + 1);
        return at == std::string_view::npos ? at : at + close.size();
    }
    for (size_t k = i + 1; k < t.size(); ++k) {
        if (t[k] == '\\') ++k;
        else if (t[k] == q) return k + 1;
        else if (t[k] == '\n') return k;  // (never closed: only its own line is lost)
    }
    return std::string_view::npos;
}

// A binding file read: its modules, includes and the names it binds. The
// text is gone through once, comments and strings stepped over, the
// statement a class_<T>(m, "Name") starts kept as where its .def()s go.
void scan_bindings(const std::string& path, std::string_view t, App::Bindings* out) {
    App::Bindings::File file;
    file.path = path;
    std::vector<std::string> module_vars = {"m"};
    std::string module;
    std::string klass;      // the Python class a chain of .def()s is on
    int klass_depth = -1;   // (the parentheses deep its statement is; -1: none)
    int depth = 0;
    u32 line = 0;
    size_t line_start = 0;
    auto ident_at = [&](size_t i) {
        size_t e = i;
        while (e < t.size() && (std::isalnum(static_cast<unsigned char>(t[e])) || t[e] == '_')) ++e;
        return t.substr(i, e - i);
    };
    auto skip_ws = [&](size_t i) {
        while (i < t.size() && (t[i] == ' ' || t[i] == '\t' || t[i] == '\n' || t[i] == '\r')) ++i;
        return i;
    };
    auto string_at = [&](size_t i, size_t* end) -> std::string {  // a "literal" at i
        if (i >= t.size() || t[i] != '"') return {};
        const size_t past = literal_end(t, i);
        if (past == std::string_view::npos || t[past - 1] != '"') return {};
        *end = past;
        return std::string(t.substr(i + 1, past - i - 2));
    };
    auto cpp_at = [&](size_t i) -> std::string {  // "&ns::name" (or a cast before it) after a comma
        i = skip_ws(i);
        if (t.compare(i, 1, "&") != 0) {  // (py::overload_cast<int>(&f), static_cast<...>(&f))
            const size_t amp = t.find('&', i), stop = t.find_first_of(",)", i);
            if (amp == std::string_view::npos || (stop != std::string_view::npos && amp > t.find('(', i) + 1 && amp > stop)) return {};
            if (t.substr(i, amp - i).find_first_of("[\"") != std::string_view::npos) return {};
            i = amp;
        }
        i = skip_ws(i + 1);
        size_t e = i;
        while (e < t.size() && (std::isalnum(static_cast<unsigned char>(t[e])) || t[e] == '_' || t[e] == ':' || t[e] == '~')) ++e;
        return std::string(t.substr(i, e - i));
    };
    auto add = [&](std::string py, std::string cpp, char kind, size_t at) {
        App::Bindings::Def d;
        d.py = std::move(py), d.cpp = std::move(cpp), d.kind = kind, d.module = module, d.path = path;
        d.line = line;
        d.col = static_cast<u32>(at - line_start);
        out->defs.push_back(std::move(d));
    };
    size_t counted = 0;  // (the line breaks before it are in `line`: what is stepped over has some too)
    for (size_t i = 0; i < t.size(); ++i) {
        for (; counted < i; ++counted)
            if (t[counted] == '\n') ++line, line_start = counted + 1;
        const char c = t[i];
        if (c == '\n') continue;
        if (c == '/' && i + 1 < t.size() && t[i + 1] == '/') {
            const size_t nl = t.find('\n', i);
            if (nl == std::string_view::npos) break;
            i = nl - 1;
            continue;
        }
        if (c == '/' && i + 1 < t.size() && t[i + 1] == '*') {
            const size_t close = t.find("*/", i + 2);
            if (close == std::string_view::npos) break;
            i = close + 1;
            continue;
        }
        if (c == '"' || c == '\'') {  // (a string: stepped over, unless it is what a call above took)
            const size_t past = literal_end(t, i);
            if (past == std::string_view::npos) break;
            i = past - 1;
            continue;
        }
        if (c == '#' && t.compare(i, 8, "#include") == 0) {
            const size_t a = t.find_first_of("\"<", i + 8), nl = t.find('\n', i);
            if (a != std::string_view::npos && a < nl) {
                const size_t b = t.find_first_of("\">", a + 1);
                if (b != std::string_view::npos && b < nl) file.includes.emplace_back(t.substr(a + 1, b - a - 1));
            }
            continue;
        }
        if (c == '(') ++depth;
        if (c == ')') --depth;
        if (c == ';' && depth <= klass_depth) klass.clear(), klass_depth = -1;
        if (!(std::isalpha(static_cast<unsigned char>(c)) || c == '_') || (i > 0 && (std::isalnum(static_cast<unsigned char>(t[i - 1])) || t[i - 1] == '_'))) continue;
        const std::string_view word = ident_at(i);
        if (word == "PYBIND11_MODULE" || word == "NB_MODULE") {
            size_t k = skip_ws(i + word.size());
            if (k < t.size() && t[k] == '(') {
                k = skip_ws(k + 1);
                module = std::string(ident_at(k));
                file.modules.push_back(module);
                const size_t comma = t.find(',', k);
                if (comma != std::string_view::npos) module_vars.emplace_back(ident_at(skip_ws(comma + 1)));
            }
        } else if (word == "class_" || word == "enum_" || word == "exception") {
            // class_<T, Base...>(scope, "Name", ...)
            size_t k = i + word.size();
            if (k >= t.size() || t[k] != '<') {
                i = k - 1;
                continue;
            }
            int angle = 0;
            size_t type_end = std::string_view::npos, k2 = k;
            for (; k2 < t.size(); ++k2) {
                if (t[k2] == '<') ++angle;
                else if (t[k2] == '>' && --angle == 0) break;
                else if (t[k2] == ',' && angle == 1 && type_end == std::string_view::npos) type_end = k2;
            }
            if (k2 >= t.size()) break;
            std::string type(t.substr(k + 1, (type_end == std::string_view::npos ? k2 : type_end) - k - 1));
            while (!type.empty() && type.back() == ' ') type.pop_back();
            while (!type.empty() && type.front() == ' ') type.erase(0, 1);
            size_t p = skip_ws(k2 + 1);
            if (p < t.size() && t[p] == '(') {
                const size_t comma = t.find(',', p);
                const size_t q = comma == std::string_view::npos ? comma : skip_ws(comma + 1);
                size_t end = 0;
                const std::string name = q == std::string_view::npos ? std::string() : string_at(q, &end);
                if (!name.empty()) {
                    add(name, type, 'c', q);
                    klass = name;
                    klass_depth = depth;
                }
            }
            i = k2;
        } else if (word.starts_with("def") && i > 0 && t[i - 1] == '.') {
            // .def("name", &cpp, ...), .def_static, .def_readwrite("x", &T::x), .def_property("x", &get, &set), nanobind's .def_rw, .def_prop_ro
            size_t p = skip_ws(i + word.size());
            if (p >= t.size() || t[p] != '(') continue;
            if (word == "def_buffer") continue;
            const size_t q = skip_ws(p + 1);
            size_t end = 0;
            const std::string name = string_at(q, &end);
            if (name.empty()) continue;  // (py::init<...>(), a __call__ by lambda: no name)
            size_t comma = skip_ws(end);
            const std::string cpp = comma < t.size() && t[comma] == ',' ? cpp_at(comma + 1) : std::string();
            // Whose: m.def is the module's; a .def chained after class_<...>(...) is its class's.
            size_t b = i - 1;
            while (b > 0 && (t[b - 1] == ' ' || t[b - 1] == '\t')) --b;
            size_t a = b;
            while (a > 0 && (std::isalnum(static_cast<unsigned char>(t[a - 1])) || t[a - 1] == '_')) --a;
            const std::string_view var = t.substr(a, b - a);
            const bool module_level = !var.empty() && std::ranges::find(module_vars, std::string(var)) != module_vars.end();
            const bool attribute = word != "def" && word != "def_static";
            if (module_level || klass.empty()) add(name, cpp, attribute ? 'a' : 'f', q);
            else add(klass + "." + name, cpp, attribute ? 'a' : 'm', q);
            i = p;
        }
    }
    out->files.push_back(std::move(file));
}

// Where the C++ a binding names is defined: a line in a C or C++ file with
// the name followed by "(" that is a definition (the line does not end in
// ";", and a type or a "Class::" comes before the name), or "class NAME" /
// "struct NAME" opening a body. Looked for only for the names `wanted`.
void scan_definitions(const std::string& path, std::string_view t, const std::set<std::string, std::less<>>& wanted, App::Bindings* out) {
    u32 line = 0;
    for (size_t at = 0; at < t.size(); ++line) {
        size_t nl = t.find('\n', at);
        if (nl == std::string_view::npos) nl = t.size();
        const std::string_view l = t.substr(at, nl - at);
        const size_t start = at;
        at = nl + 1;
        if (l.size() > 400 || l.find_first_not_of(" \t") == std::string_view::npos) continue;
        const std::string_view trimmed = l.substr(l.find_first_not_of(" \t"));
        if (trimmed.starts_with("//") || trimmed.starts_with("#") || trimmed.starts_with("*") || trimmed.find(".def") != std::string_view::npos) continue;
        for (size_t i = 0; i < l.size();) {
            if (!(std::isalpha(static_cast<unsigned char>(l[i])) || l[i] == '_') || (i > 0 && (std::isalnum(static_cast<unsigned char>(l[i - 1])) || l[i - 1] == '_'))) {
                ++i;
                continue;
            }
            size_t e = i;
            while (e < l.size() && (std::isalnum(static_cast<unsigned char>(l[e])) || l[e] == '_')) ++e;
            const std::string_view w = l.substr(i, e - i);
            if (!wanted.contains(w)) {
                i = e;
                continue;
            }
            std::string_view before = l.substr(0, i);
            while (!before.empty() && (before.back() == ' ' || before.back() == '\t' || before.back() == '*' || before.back() == '&')) before.remove_suffix(1);
            size_t k = e;
            while (k < l.size() && (l[k] == ' ' || l[k] == '\t')) ++k;
            std::string_view end = l;
            while (!end.empty() && (end.back() == ' ' || end.back() == '\t' || end.back() == '\r')) end.remove_suffix(1);
            bool def = false;
            if ((before.ends_with("class") || before.ends_with("struct")) && (k >= l.size() || l[k] == '{' || l[k] == ':' || l[k] == ' ' || !end.ends_with(";"))) def = !end.ends_with(";");
            else if (k < l.size() && l[k] == '(' && !end.ends_with(";") && !before.empty()) {
                const char b = before.back();
                const bool typed = std::isalnum(static_cast<unsigned char>(b)) || b == '_' || b == '>' || before.ends_with("::");
                // (What comes before its scope says what it is: "return ns::name(" and "new ns::Name(" are uses.)
                std::string_view word = before;
                while (!word.empty() && (word.back() == ':' || word.back() == '_' || std::isalnum(static_cast<unsigned char>(word.back())))) word.remove_suffix(1);
                if (before.ends_with("::")) {
                    while (!word.empty() && (word.back() == ' ' || word.back() == '\t')) word.remove_suffix(1);
                    const size_t from = word.find_last_not_of("ABCDEFGHIJKLMNOPQRSTUVWXYZabcdefghijklmnopqrstuvwxyz0123456789_");
                    word = from == std::string_view::npos ? word : word.substr(from + 1);
                } else {
                    word = before.substr(word.size());
                }
                static constexpr std::string_view kUses[] = {"return", "new", "throw", "else", "do", "case", "goto", "delete", "co_return", "co_await", "co_yield", "and", "or", "not"};
                def = typed && std::ranges::find(kUses, word) == std::end(kUses) && before.find('=') == std::string_view::npos && before.find('(') == std::string_view::npos;
            }
            if (def) {
                App::Bindings::Place p;
                p.path = path, p.line = line, p.col = static_cast<u32>(i);
                p.text = std::string(trimmed.substr(0, 200));
                // (Its class, for a member defined outside it: "Widget::draw" kept whole too.)
                std::string key(w);
                if (before.ends_with("::")) {
                    size_t q = before.size() - 2;
                    while (q > 0 && (std::isalnum(static_cast<unsigned char>(before[q - 1])) || before[q - 1] == '_')) --q;
                    out->found[std::string(before.substr(q, before.size() - 2 - q)) + "::" + key].push_back(p);
                }
                out->found[key].push_back(std::move(p));
            }
            (void)start;
            i = e;
        }
    }
}

}  // namespace

// How long an index is taken as it is before it is made again.
constexpr u64 kBindingsFresh = 30'000'000'000ull;

// The index made (again) on a thread from the project's files: the binding
// files first (those that name pybind11 or nanobind), then the C and C++
// files for where what they bind is defined.
void App::bindings_index(bool again) {
    if (!bindings_) bindings_ = std::make_shared<Bindings>();
    Bindings& b = *bindings_;
    const std::string* top = panel_root();
    const std::string root = top ? *top : default_workdir();
    if (b.busy || is_remote(root)) return;
    if (!again && b.ready && b.root == root && now_ns() - b.made_ns < kBindingsFresh) return;
    b.busy = true;
    FinderOptions o;
    o.ignore = cfg_.search_ignore;
    o.gitignore = cfg_.search_gitignore;
    cpp_job([root, o](std::stop_token) -> std::function<void(App&)> {
        auto made = std::make_shared<Bindings>();
        made->root = root;
        const std::shared_ptr<FileIndex> ix = Finder::walk(root, o, nullptr, 0, &finder_hooks());
        std::string text;
        std::set<std::string, std::less<>> wanted;
        for (size_t i = 0; i < ix->size(); ++i) {
            const std::string_view rel = ix->path(i);
            if (!is_cpp_source(rel)) continue;
            const std::string full = root + "/" + std::string(rel);
            if (!fs_read(full, &text, 4u << 20)) continue;
            if (text.find("pybind11") == std::string::npos && text.find("nanobind") == std::string::npos && text.find("PYBIND11_MODULE") == std::string::npos &&
                text.find("NB_MODULE") == std::string::npos)
                continue;
            scan_bindings(full, text, made.get());
        }
        for (const Bindings::Def& d : made->defs)
            if (!d.cpp.empty()) wanted.emplace(last_part(d.cpp));
        if (!wanted.empty())
            for (size_t i = 0; i < ix->size(); ++i) {
                const std::string_view rel = ix->path(i);
                if (!is_cpp_any(rel)) continue;
                const std::string full = root + "/" + std::string(rel);
                if (fs_read(full, &text, 4u << 20)) scan_definitions(full, text, wanted, made.get());
            }
        made->ready = true;
        made->made_ns = now_ns();
        return [made](App& a) {
            std::function<void()> then = a.bindings_ ? std::move(a.bindings_->then) : nullptr;
            a.bindings_ = made;
            if (then) then();
        };
    });
}

bool App::bindings_await(std::function<void()> then) {
    bindings_index(true);
    if (!bindings_->busy) return false;
    bindings_->then = std::move(then);
    return true;
}

namespace {

// The rows a list of bindings shows, and where each goes.
struct BindRow {
    std::string row;
    std::string path;
    u32 line = 0, col = 0;
};

std::string shown_path(const std::string& path, const std::string& root) {
    return path.starts_with(root + "/") ? path.substr(root.size() + 1) : path;
}

}  // namespace

// Go to the definition in Python, through the bindings: the C++ the name
// at the cursor is bound to (its definition, else the line that binds it).
// `server`: where the language server says it is (null: nowhere): a place
// in the project's own Python goes there as ever; else the server's place
// (a stub, a library) and the C++ are offered in a list. True if this took it.
bool App::bindings_definition(const LspLocation* server) {
    Doc& d = *pane_->doc;
    const std::string& path = d.ed.path;
    if (!path.ends_with(".py") && !path.ends_with(".pyi") && !path.ends_with(".pyx")) return false;
    const std::string* top = panel_root();
    const std::string root = top ? *top : default_workdir();
    if (server && server->valid() && server->path.starts_with(root + "/") && server->path.ends_with(".py")) return false;  // (the project's own Python: the server knows)
    if (!bindings_ || !bindings_->ready || bindings_->root != root) {
        // (Made first, then asked again: the cursor where it is then.)
        // (The server's answer, if it has one, is gone to meanwhile.)
        if (server && server->valid()) return bindings_index(true), false;
        return bindings_await([this] {
            if (!bindings_definition(nullptr)) notify("No definition found, and no C++ binding of that name");
        });
    }
    bindings_index(false);  // (made again in the background if it is old)
    std::string qualifier;
    const std::string word = word_at(d.ed.buf, d.ed.cursor(), &qualifier);
    if (word.empty()) return false;
    const Bindings& b = *bindings_;
    std::vector<BindRow> rows;
    for (const Bindings::Def& def : b.defs) {
        const std::string_view leaf = def.kind == 'm' || def.kind == 'a' ? std::string_view(def.py).substr(def.py.rfind('.') + 1) : std::string_view(def.py);
        if (leaf != word) continue;
        // (A module named before the dot that is not this one's: not it.)
        if (!qualifier.empty() && (def.kind == 'f' || def.kind == 'c') && qualifier != def.module && qualifier != "_" + def.module && "_" + qualifier != def.module &&
            std::ranges::any_of(b.defs, [&](const Bindings::Def& x) { return x.module == qualifier; }))
            continue;
        const std::string what = def.cpp.empty() ? std::string("a lambda") : def.cpp;
        bool defined = false;
        if (!def.cpp.empty()) {
            auto it = b.found.find(def.cpp);  // ("Widget::draw" whole first, then its last part)
            if (it == b.found.end()) it = b.found.find(std::string(last_part(def.cpp)));
            if (it != b.found.end())
                for (const Bindings::Place& p : it->second) {
                    rows.push_back({"C++ " + what + "  \xC2\xB7 " + shown_path(p.path, root) + ":" + std::to_string(p.line + 1) + "  " + p.text, p.path, p.line, p.col});
                    defined = true;
                }
        }
        rows.push_back({std::string(defined ? "Bound" : "C++ " + what + ", bound") + " as " + (def.module.empty() ? def.py : def.module + "." + def.py) + "  \xC2\xB7 " +
                            shown_path(def.path, root) + ":" + std::to_string(def.line + 1),
                        def.path, def.line, def.col});
    }
    if (rows.empty()) return false;
    if (server && server->valid())
        rows.insert(rows.begin(), {"Python  \xC2\xB7 " + shown_path(server->path, root) + ":" + std::to_string(server->line + 1), server->path, server->line, server->character});
    if (rows.size() == 1 || (!server && rows.size() == 2 && rows[1].row.starts_with("Bound"))) {  // (one: gone to)
        const BindRow& r = rows[0];
        return go_to_place(r.path, r.line + 1, r.col + 1), true;
    }
    std::vector<std::string> items;
    for (const BindRow& r : rows) items.push_back(r.row);
    find_choose_item(word + ": the definition", std::move(items), [this, rows](int i) {
        if (i < 0 || static_cast<size_t>(i) >= rows.size()) return;
        const BindRow& r = rows[static_cast<size_t>(i)];
        go_to_place(r.path, r.line + 1, r.col + 1);
    });
    return true;
}

// From C++: the Python names the function (or class, or member) at the
// cursor is bound as, each where it is bound; one is gone to.
void App::bindings_python_name() {
    const std::string* top = panel_root();
    const std::string root = top ? *top : default_workdir();
    if (!bindings_ || !bindings_->ready || bindings_->root != root) {
        if (!bindings_await([this] { bindings_python_name(); })) notify("Bindings are looked for in folders on this machine only");
        return;
    }
    bindings_index(false);
    const std::string word = word_at(pane_->doc->ed.buf, pane_->doc->ed.cursor(), nullptr);
    if (word.empty()) return notify("No name at the cursor");
    std::vector<BindRow> rows;
    for (const Bindings::Def& def : bindings_->defs)
        if (!def.cpp.empty() && last_part(def.cpp) == word)
            rows.push_back({(def.module.empty() ? def.py : def.module + "." + def.py) + "  \xC2\xB7 " + shown_path(def.path, root) + ":" + std::to_string(def.line + 1), def.path, def.line,
                            def.col});
    if (rows.empty()) return notify("No pybind11 or nanobind binding of " + word + " in the project");
    if (rows.size() == 1) {
        go_to_place(rows[0].path, rows[0].line + 1, rows[0].col + 1);
        return notify(word + " is " + rows[0].row.substr(0, rows[0].row.find("  ")) + " in Python");
    }
    std::vector<std::string> items;
    for (const BindRow& r : rows) items.push_back(r.row);
    find_choose_item(word + " in Python", std::move(items), [this, rows](int i) {
        if (i >= 0 && static_cast<size_t>(i) < rows.size()) go_to_place(rows[static_cast<size_t>(i)].path, rows[static_cast<size_t>(i)].line + 1, rows[static_cast<size_t>(i)].col + 1);
    });
}

bool App::bindings_busy() const { return bindings_ && bindings_->busy; }

std::string App::bindings_dump() {
    if (!bindings_ || !bindings_->ready) return "bindings: none";
    const std::string root = bindings_->root;
    std::string out = "bindings " + std::to_string(bindings_->defs.size()) + ":";
    for (const Bindings::Def& d : bindings_->defs) out += " " + d.module + "." + d.py + "=" + (d.cpp.empty() ? std::string("(lambda)") : d.cpp);
    out += " | defined:";
    for (const auto& [name, places] : bindings_->found)
        for (const Bindings::Place& p : places) out += " " + name + "@" + shown_path(p.path, root) + ":" + std::to_string(p.line + 1);
    return out;
}

// ---------------------------------------------------------------- tests and bindings of a file

// The files that go with this one, each with why: its tests (foo.cpp:
// foo_test.cpp, test_foo.cpp, foo.test.cpp, in its folder or a tests/ or
// test/ folder above it, as deep as its own; a test: what it tests), its
// header or source, and its bindings (a C++ file: the binding files that
// include its header; a Python module: the binding files that make a
// module of its name; a binding file: those Python modules).
std::vector<std::string> App::related_files(const std::string& full, const std::string& half, std::vector<std::string>* why) {
    std::vector<std::string> out;
    auto add = [&](const std::string& p, const char* what) {
        if (p == full || std::ranges::find(out, p) != out.end()) return;
        if (SDL_PathInfo info; !SDL_GetPathInfo(p.c_str(), &info) || info.type != SDL_PATHTYPE_FILE) return;
        out.push_back(p);
        if (why) why->push_back(what);
    };
    const size_t slash = full.rfind('/'), dot = full.rfind('.');
    if (slash == std::string::npos) return out;
    const std::string dir = full.substr(0, slash), name = full.substr(slash + 1);
    const std::string ext = dot != std::string::npos && dot > slash ? full.substr(dot) : std::string();
    std::string stem = name.substr(0, name.size() - ext.size());
    const std::string* top = panel_root();
    const std::string root = top ? *top : default_workdir();
    const bool py = ext == ".py" || ext == ".pyi";
    const bool cpp = is_cpp_any(name);
    // Is it a test? Then the stem of what it tests.
    std::string tested;
    for (const std::string_view pre : {"test_", "tests_"})
        if (stem.starts_with(pre)) tested = stem.substr(pre.size());
    for (const std::string_view suf : {"_test", "_tests", ".test", ".spec", "_spec", "Test", "Tests", "_unittest"})
        if (tested.empty() && stem.size() > suf.size() && stem.ends_with(suf)) tested = stem.substr(0, stem.size() - suf.size());
    const std::vector<std::string> source_exts = py ? std::vector<std::string>{".py", ".pyi"}
                                                    : cpp ? std::vector<std::string>{".cpp", ".cc", ".cxx", ".c", ".h", ".hpp", ".hh", ".cu"}
                                                          : std::vector<std::string>{ext};
    // The folders to look in: its own, then each one up to the project's,
    // with tests/ and test/ (and src/ for what a test tests), the path below
    // that folder kept (src/net/foo.cpp: tests/net/).
    std::vector<std::pair<std::string, std::string>> ups;  // (folder, the path from it to the file's folder)
    for (std::string up = dir, below;;) {
        ups.emplace_back(up, below);
        if (up == root || up.size() <= root.size() || up.find('/') == std::string::npos) break;
        const size_t s = up.rfind('/');
        below = up.substr(s + 1) + (below.empty() ? "" : "/" + below);
        up = up.substr(0, s);
    }
    if (tested.empty()) {  // its tests
        const std::vector<std::string> names = py ? std::vector<std::string>{"test_" + stem, stem + "_test", stem + "_tests"}
                                                  : std::vector<std::string>{stem + "_test", stem + "_tests", "test_" + stem, stem + ".test", stem + "_unittest", stem + "Test"};
        for (const auto& [up, below] : ups) {
            std::vector<std::string> places = {up};
            for (const char* t : {"tests", "test", "unittests", "testing"}) {
                places.push_back(up + "/" + t);
                if (!below.empty()) {
                    places.push_back(up + "/" + t + "/" + below);
                    const size_t first = below.find('/');  // (src/net/foo.cpp: tests/net/)
                    if (first != std::string::npos) places.push_back(up + "/" + t + "/" + below.substr(first + 1));
                }
            }
            for (const std::string& place : places)
                for (const std::string& n : names)
                    for (const std::string& e : source_exts) add(place + "/" + n + e, "test");
        }
    } else {  // what it tests: beside it, or where the tests/ folder's path leads
        for (const auto& [up, below] : ups) {
            std::vector<std::string> places = {up, up + "/src", up + "/lib", up + "/include"};
            std::string rest = below;  // (tests/net/test_foo.py: net/foo.py, src/net/foo.py)
            for (const char* t : {"tests/", "test/", "unittests/", "testing/"})
                if (rest.starts_with(t)) rest = rest.substr(std::strlen(t));
            if (rest == "tests" || rest == "test") rest.clear();
            if (!rest.empty() && rest != below) places.insert(places.end(), {up + "/" + rest, up + "/src/" + rest, up + "/lib/" + rest});
            for (const std::string& place : places)
                for (const std::string& e : source_exts) add(place + "/" + tested + e, "tested");
        }
    }
    // Its other half (a header's source, a source's header).
    if (cpp)
        if (!half.empty()) add(half, "header or source");
    // Bindings, from the index (made if it is not there: asked again once it is).
    if (bindings_ && bindings_->ready && bindings_->root == root && (py || cpp)) {
        const std::string module = tested.empty() ? stem : tested;
        for (const Bindings::File& f : bindings_->files) {
            const bool makes = py && std::ranges::any_of(f.modules, [&](const std::string& m) { return m == module || m == "_" + module || "_" + m == module || m == module + "_ext"; });
            const bool includes = cpp && std::ranges::any_of(f.includes, [&](const std::string& inc) {
                const std::string leaf = inc.substr(inc.rfind('/') + 1);
                return leaf.substr(0, leaf.rfind('.')) == stem;
            });
            if (makes || includes) add(f.path, "binding");
            if (f.path == full)  // a binding file: the Python modules it makes
                for (const std::string& m : f.modules)
                    for (const std::string& n : {m, m.starts_with("_") ? m.substr(1) : m})
                        for (const auto& [up, below] : ups)
                            for (const std::string& p : {up + "/" + n + ".py", up + "/" + n + ".pyi", up + "/" + n + "/__init__.py", up + "/python/" + n + ".py", up + "/src/" + n + ".py"})
                                add(p, "Python module");
        }
    }
    return out;
}

// "Go to the test or binding file": one there is, opened; several, a list.
void App::other_file_open() {
    const Doc& d = *pane_->doc;
    if (d.ed.path.empty() || is_remote(d.ed.path)) return notify("Not a file on this machine");
    const std::string full = full_path(d.ed.path);
    // (The bindings first, as they are part of the answer: this folder's, and as they are now.)
    const std::string* top = panel_root();
    const bool known = bindings_ && bindings_->ready && bindings_->root == (top ? *top : default_workdir()) && now_ns() - bindings_->made_ns < kBindingsFresh;
    if (!known && bindings_await([this] { other_file_open(); })) return;
    if (is_cpp_any(leaf_of(full))) lsp().other_half_ask(full, [this, full](const std::string& half) { related_open(full, half); });
    else related_open(full, {});
}

void App::related_open(const std::string& full, const std::string& half) {
    std::vector<std::string> why;
    const std::vector<std::string> files = related_files(full, half, &why);
    if (files.empty()) return notify("No test, header or binding file found for " + leaf_of(full));
    if (files.size() == 1) {
        lsp().remember_place();
        open_path(files[0].c_str());
        return;
    }
    const std::string* top = panel_root();
    const std::string root = top ? *top : default_workdir();
    std::vector<std::string> items;
    for (size_t i = 0; i < files.size(); ++i) items.push_back(shown_path(files[i], root) + "  \xC2\xB7 " + why[i]);
    find_choose_items("Files that go with " + leaf_of(full), std::move(items), [this, files](const std::vector<int>& some) {
        lsp().remember_place();
        for (const int i : some)
            if (static_cast<size_t>(i) < files.size()) open_path(files[static_cast<size_t>(i)].c_str());
        if (some.size() > 1 && static_cast<size_t>(some[0]) < files.size()) open_path(files[static_cast<size_t>(some[0])].c_str());  // (the first in front)
    });
}

BLIT_COMMANDS(Navigation, 320) {
    // The quickfix list (appnav.cpp): Search in files' hits, the build's problems or a structural search's matches, gone through as Vim's ]q [q.
    cmds.own("Quickfix: next entry", {}, [this] { qf_step(1); });
    cmds.own("Quickfix: previous entry", {}, [this] { qf_step(-1); });
    cmds.own("Quickfix: first entry", {}, [this] { qf_step(-1, true); });
    cmds.own("Quickfix: last entry", {}, [this] { qf_step(1, true); });
    cmds.own("Quickfix: open the list", {}, [this] { qf_open(); });
    cmds.own("Quickfix: close the list", {}, [this] { qf_close(); });
    cmds.own("Quickfix: the build's problems", {}, [this] {
        qf_from_problems();
        if (qf_.title != "Problems") notify("The build found no problems in files");
        else qf_open();
    });
    // Structural search (ast-grep, or its other name sg) and git's history.
    cmds.own("Structural search\xE2\x80\xA6", {}, [this] { structural_search(false); });
    cmds.own("Structural replace\xE2\x80\xA6", {}, [this] { structural_search(true); });
    cmds.own("Git: Commits that added or removed text\xE2\x80\xA6", {}, [this] { git_pickaxe(false); });
    cmds.own("Git: Commits whose changes match a regular expression\xE2\x80\xA6", {}, [this] { git_pickaxe(true); });
    cmds.own("Git: Search in files at a revision\xE2\x80\xA6", {}, [this] { git_grep_rev(); });
    cmds.own("Go to the test, header or binding file\xE2\x80\xA6", {}, [this] { other_file_open(); });
    cmds.own("Find the Python name of this C++", {}, [this] { bindings_python_name(); });
    cmds.sent("Go back", {mac_keys() ? key(SDLK_MINUS, kC) : key(SDLK_LEFT, kA)});
    cmds.sent("Go forward", {mac_keys() ? key(SDLK_MINUS, kC | kS) : key(SDLK_RIGHT, kA)});
}

}  // namespace blit
