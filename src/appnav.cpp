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

}  // namespace blit
