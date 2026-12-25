// Results tabs: what Search in files found, the references, a call
// hierarchy or the problems, as a tab of the lines they are on, under a
// heading for each file, a line of the file on each side of each (as a
// diff tab shows its changes). ] and [ go from one to the next, Enter goes
// to it, dd drops it (on a heading, the file's); a search's replace then
// takes only those left. "Edit the results in place" lets the lines be
// changed there: saved, each changed line is written to its file, a file
// open in a tab changed there as one undo step (and saved, unless it has
// changes of its own), any other read, changed and written.
#include <SDL3/SDL.h>

#include <algorithm>
#include <cstring>
#include <map>
#include <memory>
#include <set>

#include "app.hpp"
#include "appcommands.hpp"
#include "appterm.hpp"
#include "appfind.hpp"
#include "findbox.hpp"
#include "applsp.hpp"
#include "builds.hpp"
#include "strutil.hpp"
#include "fsio.hpp"
#include "lsp.hpp"
#include "remote.hpp"
#include "vim.hpp"

namespace blit {

// What the tab needs of a file: the lines with a hit and those beside them.
struct ResultsLines {
    std::map<u32, std::string> lines;  // (a \r at the end left off)
    u64 count = 0;                     // how many the file has
};

struct ResultsTab {
    std::string title;
    std::vector<ResultHit> hits;  // those left, in the order found
    bool can_replace = false;
    ResultReplace replace;
    bool editing = false;
    bool pending_d = false;  // (d typed: a second drops the hit)
    std::vector<std::string> files;  // in full, by their order in the tab
    struct Row {
        i32 hit = -1;       // the first hit on the line (-1: a line around one, a heading, a note)
        i32 file = -1;      // which of files (-1: none)
        u32 line = ~0u;     // the file's line it shows (from 0; ~0: none, a heading or a note)
        u32 prefix = 0;     // the bytes of its number before the line
        bool cut = false;   // (a line too long to show whole: not written back)
        std::string whole;  // the row as made
    };
    std::vector<Row> rows;
    // The files' lines as the tab last showed them, by path (none: not read
    // yet, or it cannot be). Read once, off the main thread (results_read);
    // a file open in a tab is taken from there, each time the tab is made.
    std::map<std::string, ResultsLines> kept;
    bool reading = false;
};

namespace {

constexpr const char* kChanged = " (changed since these results were listed: search again)";
constexpr size_t kLongest = 2000;  // a line longer than this is shown cut

// A file's name as a heading shows it: from the project folder, or from ~ (as the lists do).
std::string shown_name(const std::string& path, const std::string* root) {
    if (root && path.size() > root->size() + 1 && path.starts_with(*root) && path[root->size()] == '/') return path.substr(root->size() + 1);
    const char* home = SDL_getenv("HOME");
    const size_t h = home ? std::strlen(home) : 0;
    if (h > 1 && path.size() > h && path.starts_with(home) && path[h] == '/') return "~" + path.substr(h);
    return path;
}

std::string leaf_of(const std::string& path) { return std::string(path_base(path)); }

std::string padded(u32 n, u32 width) {
    std::string s = std::to_string(n);
    return std::string(width > s.size() ? width - s.size() : 0, ' ') + s;
}

constexpr u64 kFileMost = 256u << 20;  // (a larger one is neither shown from nor changed)

// The lines wanted of each file: a hit's, and one on each side.
std::map<std::string, std::set<u32>> lines_wanted(const std::vector<ResultHit>& hits) {
    std::map<std::string, std::set<u32>> out;
    for (const ResultHit& h : hits) {
        std::set<u32>& w = out[h.path];
        if (h.line) w.insert(h.line - 1);
        w.insert(h.line);
        w.insert(h.line + 1);
    }
    return out;
}

// Those lines of a file's text. (The end of the last line starts none after it.)
ResultsLines lines_in(std::string_view text, const std::set<u32>& wanted) {
    ResultsLines out;
    auto want = wanted.begin();
    size_t at = 0;
    for (u32 l = 0; at < text.size() || l == 0; ++l) {
        const size_t nl = std::min(text.find('\n', at), text.size());
        if (want != wanted.end() && *want == l) {
            std::string_view line = text.substr(at, nl - at);
            if (line.ends_with('\r')) line.remove_suffix(1);
            out.lines.emplace(l, line);
            ++want;
        }
        ++out.count;
        at = nl + 1;
    }
    return out;
}

ResultsLines lines_in(const Editor& ed, const std::set<u32>& wanted) {
    ResultsLines out;
    out.count = ed.buf.line_count();
    if (out.count > 1 && ed.buf.line_start(out.count - 1) == ed.buf.size()) --out.count;
    for (const u32 l : wanted) {
        if (l >= out.count) break;
        const u64 s = ed.buf.line_start(l);
        std::string line = ed.buf.text(s, ed.line_end(l) - s);
        if (line.ends_with('\r')) line.pop_back();
        out.lines.emplace(l, std::move(line));
    }
    return out;
}

// Whether a file still has the lines at these places that the tab shows.
bool still_listed(const ResultsTab& t, const std::string& path, const std::vector<u32>& places, const ResultsLines& now) {
    const auto shown = t.kept.find(path);
    return shown != t.kept.end() && std::ranges::all_of(places, [&](u32 l) {
        const auto was = shown->second.lines.find(l), is = now.lines.find(l);
        return was != shown->second.lines.end() && is != now.lines.end() && was->second == is->second;
    });
}

}  // namespace

// The files not open in a tab read for their lines, on a thread; until they
// are here the tab shows each hit's line as it was found.
void App::results_read(Doc& d) {
    const std::shared_ptr<ResultsTab> t = d.results;
    std::map<std::string, std::set<u32>> wanted = lines_wanted(t->hits);
    std::erase_if(wanted, [&](const auto& w) {
        Pane* where = nullptr;
        size_t at = 0;
        return find_open(w.first, &where, &at) && !where->docs[at]->loading;
    });
    if (wanted.empty()) return;
    t->reading = true;
    cpp_job([t, id = d.id, wanted = std::move(wanted)](std::stop_token stop) -> std::function<void(App&)> {
        auto got = std::make_shared<std::map<std::string, ResultsLines>>();
        for (const auto& [path, lines] : wanted) {
            if (stop.stop_requested()) return {};
            std::string text, why;
            if (fs_read_whole(path, &text, &why, kFileMost, stop)) got->emplace(path, lines_in(text, lines));
        }
        return [t, id, got](App& a) {
            t->reading = false;
            for (auto& [path, lines] : *got) t->kept.insert_or_assign(path, std::move(lines));
            Doc* const tab = a.find_doc(id);
            if (!tab || tab->results != t || tab->ed.modified()) return;  // (gone, made again, or with changes typed in it)
            const u64 row = tab->ed.buf.line_of(tab->ed.cursor());
            a.results_fill(*tab, static_cast<i64>(row), row < t->rows.size() ? t->rows[static_cast<size_t>(row)].hit : -1);
        };
    });
}

// "Open ... as a tab": what kind gathers, shown.
void App::results_open(int kind) {
    std::vector<ResultHit> hits;
    std::string what;
    ResultReplace rep;
    bool got = false;
    if (kind == 0) {
        got = finding().results(&hits, &what, &rep);
        if (!got) return notify("Nothing found to show: search in files first");
    } else if (kind == 1 || kind == 2) {
        got = lsp().lsp_results(kind, &hits, &what);
        if (!got) return notify(kind == 1 ? "No references to show: find them first" : "No call hierarchy to show: show the calls to a function, or from it, first");
    } else {
        for (const BuildProblem& p : builds().build_problems()) {
            if (p.path.empty()) continue;
            ResultHit h;
            h.path = p.path, h.line = p.line ? p.line - 1 : 0, h.col = p.col ? p.col - 1 : 0;
            h.label = (p.severity == 1 ? "error: " : p.severity == 2 ? "warning: " : "note: ") + p.message;
            h.severity = p.severity;
            hits.push_back(std::move(h));
        }
        for (const ProblemFile& f : lsp_->problems())
            for (const ProblemFile::Item& it : f.items) {
                ResultHit h;
                h.path = f.path, h.line = it.line, h.col = it.col;
                h.label = (it.severity == 1 ? "error: " : it.severity == 2 ? "warning: " : "note: ") + it.message;
                h.severity = it.severity;
                hits.push_back(std::move(h));
            }
        if (hits.empty()) return notify("No problems to show");
        what = "Problems";
    }
    results_show(what, std::move(hits), rep.pattern.empty() ? nullptr : &rep);
}

void App::results_show(const std::string& title, std::vector<ResultHit> hits, const ResultReplace* replace) {
    auto t = std::make_shared<ResultsTab>();
    t->title = title;
    t->hits = std::move(hits);
    if (replace) t->can_replace = true, t->replace = *replace;
    u64& id = results_tabs_[title];
    Doc* d = view_tab(id, title.c_str());
    d->results = t;
    d->read_only = true;
    results_read(*d);
    results_fill(*d, 0);
    const size_t n = t->hits.size(), files = t->files.size();
    notify(std::to_string(n) + (n == 1 ? " hit in " : " hits in ") + std::to_string(files) + (files == 1 ? " file" : " files") +
           (t->can_replace ? ": dd drops one, \"Replace in the hits left\" replaces the rest" : ": dd drops one"));
}

// The tab's text, made from the hits left: a heading for each file (its
// count), its lines with a hit and one on each side (numbered, a hit's
// number with ":", what matched lit), "⋯" where lines are left out
// between; a problem's message (a caller's name) under its line.
// (hit: the cursor goes to that one's line, if it is one.)
void App::results_fill(Doc& d, i64 near_row, i32 near_hit) {
    ResultsTab& t = *d.results;
    t.rows.clear();
    t.files.clear();
    std::string text;
    std::vector<u32> off;
    std::vector<u8> style;
    auto put = [&](ResultsTab::Row row, const std::string& s, std::vector<std::pair<u32, u8>> runs) {
        const u32 base = static_cast<u32>(text.size());
        if (runs.empty() || runs.front().first != 0) runs.insert(runs.begin(), {0u, u8{0}});
        for (const auto& [at, st] : runs) {
            if (!off.empty() && off.back() == base + at) style.back() = st;
            else off.push_back(base + at), style.push_back(st);
        }
        row.whole = s;
        text += s + "\n";
        t.rows.push_back(std::move(row));
    };
    // (The files in the order their first hit came, their hits by line.)
    std::vector<std::pair<std::string, std::vector<size_t>>> files;
    std::map<std::string, size_t> file_at;
    for (size_t i = 0; i < t.hits.size(); ++i) {
        const auto [it, fresh] = file_at.try_emplace(t.hits[i].path, files.size());
        if (fresh) files.push_back({t.hits[i].path, {}});
        files[it->second].second.push_back(i);
    }
    const std::string* root = panel_root();
    const std::map<std::string, std::set<u32>> wanted = lines_wanted(t.hits);
    for (auto& [path, idx] : files) {
        std::stable_sort(idx.begin(), idx.end(), [&](size_t a, size_t b) { return t.hits[a].line < t.hits[b].line; });
        const i32 fi = static_cast<i32>(t.files.size());
        t.files.push_back(path);
        Pane* where = nullptr;
        size_t at = 0;
        if (find_open(path, &where, &at) && !where->docs[at]->loading) t.kept.insert_or_assign(path, lines_in(where->docs[at]->ed, wanted.at(path)));
        const auto read = t.kept.find(path);
        const bool known = read != t.kept.end();
        std::map<u32, std::vector<size_t>> on;  // the hits on each line
        for (const size_t i : idx) on[t.hits[i].line].push_back(i);
        if (!text.empty()) put({}, "", {});
        const std::string head = shown_name(path, root) + "  (" + std::to_string(idx.size()) + (idx.size() == 1 ? " hit)" : " hits)");
        ResultsTab::Row h;
        h.file = fi;
        put(h, head, {{0u, u8{3}}});
        std::vector<u32> show;  // the lines shown, in order
        for (const auto& [l, _] : on) {
            if (known) {
                const u64 count = read->second.count;
                if (l >= count) continue;
                for (u32 k = l == 0 ? 0 : l - 1; k <= l + 1 && k < count; ++k)
                    if (show.empty() || show.back() < k) show.push_back(k);
            } else {
                show.push_back(l);
            }
        }
        u32 last = 0;
        for (const auto& [l, _] : on) last = std::max(last, l);
        const u32 width = static_cast<u32>(std::to_string(last + 2).size());
        for (size_t s = 0; s < show.size(); ++s) {
            const u32 l = show[s];
            if (s > 0 && show[s - 1] + 1 < l) put({}, "  " + std::string(width, ' ') + "  \xE2\x8B\xAF", {{0u, u8{4}}});  // ⋯
            const auto hit = on.find(l);
            const bool is_hit = hit != on.end();
            std::string line = known ? read->second.lines.at(l) : t.hits[hit->second.front()].text;
            ResultsTab::Row r;
            r.file = fi, r.line = l, r.hit = is_hit ? static_cast<i32>(hit->second.front()) : -1;
            if (line.size() > kLongest) line = line.substr(0, kLongest) + "\xE2\x80\xA6", r.cut = true;
            const std::string prefix = "  " + padded(l + 1, width) + (is_hit ? ": " : "  ");
            r.prefix = static_cast<u32>(prefix.size());
            std::vector<std::pair<u32, u8>> runs = {{0u, static_cast<u8>(is_hit ? 3 : 4)}, {r.prefix, u8{0}}};
            if (is_hit) {  // (what matched, lit)
                std::vector<std::pair<u32, u32>> lit;
                if (t.can_replace)
                    Vim::each_whole(line, t.replace.pattern, 0, line.size() + 1, false, [&](const RegexMatch& m) {
                        if (m.end > m.start) lit.push_back({static_cast<u32>(m.start), static_cast<u32>(m.end)});
                        return true;
                    });
                else
                    for (const size_t i : hit->second)
                        if (t.hits[i].len && t.hits[i].col + t.hits[i].len <= line.size()) lit.push_back({t.hits[i].col, t.hits[i].col + t.hits[i].len});
                std::sort(lit.begin(), lit.end());
                u32 to = 0;
                for (const auto& [a, b] : lit) {
                    if (a < to) continue;
                    runs.push_back({r.prefix + a, u8{3}});
                    runs.push_back({r.prefix + b, u8{0}});
                    to = b;
                }
            }
            put(std::move(r), prefix + line, std::move(runs));
            if (is_hit)
                for (const size_t i : hit->second) {
                    std::string lead = std::string(prefix.size(), ' ') + "\xE2\x86\xB3 ";  // ↳
                    for (std::string_view left = t.hits[i].label; !left.empty();) {  // (each of its lines a row: the rows are the tab's lines)
                        const size_t nl = std::min(left.find('\n'), left.size());
                        std::string_view one = left.substr(0, nl);
                        left.remove_prefix(std::min(nl + 1, left.size()));
                        if (one.ends_with('\r')) one.remove_suffix(1);
                        if (one.empty()) continue;
                        put({}, lead + std::string(one), {{0u, static_cast<u8>(t.hits[i].severity == 1 ? 3 : 4)}});
                        lead.assign(prefix.size() + 2, ' ');
                    }
                }
        }
    }
    if (t.rows.empty()) put({}, "No hits left", {{0u, u8{4}}});
    // (The cursor on the hit at that row or after it, else the last before it.)
    i64 to = -1;
    for (size_t r = 0; near_hit >= 0 && r < t.rows.size() && to < 0; ++r)
        if (t.rows[r].hit == near_hit) to = static_cast<i64>(r);
    for (size_t r = static_cast<size_t>(std::max<i64>(near_row, 0)); r < t.rows.size() && to < 0; ++r)
        if (t.rows[r].hit >= 0) to = static_cast<i64>(r);
    for (size_t r = std::min<size_t>(static_cast<size_t>(std::max<i64>(near_row, 0)), t.rows.size()); r-- > 0 && to < 0;)
        if (t.rows[r].hit >= 0) to = static_cast<i64>(r);
    if (to < 0) to = 0;
    view_tab_fill(d, std::move(text), std::move(off), std::move(style), to, t.rows[static_cast<size_t>(to)].prefix);
}

// A results tab's keys: ] and [ to the next hit and the one before, Enter
// to the place, dd to drop the hit (on a heading, the file's). Edited in
// place, the keys are the text's, but for Enter in Vim's Normal mode.
bool App::results_key(const SDL_KeyboardEvent& k) {
    Doc* d = pane_->doc;
    if (!d || !d->results) return false;
    ResultsTab& t = *d->results;
    const bool pending = std::exchange(t.pending_d, false);
    if (k.mod & (SDL_KMOD_CTRL | SDL_KMOD_GUI | SDL_KMOD_ALT)) return false;
    if (cfg_.modal) {
        vim_attach();
        const Vim::Mode m = vim_->mode();
        if (m == Vim::kCommand || m == Vim::kInsert || m == Vim::kReplace || vim_->visual() || vim_->awaiting_char() || !vim_->showcmd().empty()) return false;
    } else if (t.editing) {
        return false;
    }
    const bool shift = k.mod & SDL_KMOD_SHIFT;
    const u64 row = d->ed.buf.line_of(d->ed.cursor());
    const bool enter = k.key == SDLK_RETURN || k.key == SDLK_KP_ENTER;
    if (t.editing && !enter) return false;
    if (enter && !shift) {
        if (row >= t.rows.size()) return false;
        size_t r = static_cast<size_t>(row);
        if (t.rows[r].file >= 0 && t.rows[r].line == ~0u)  // a heading: its first hit
            while (r + 1 < t.rows.size() && t.rows[r].hit < 0) ++r;
        const ResultsTab::Row& at = t.rows[r];
        if (at.file < 0 || at.line == ~0u) return terms().drop_text();
        const u32 col = at.hit >= 0 ? t.hits[static_cast<size_t>(at.hit)].col : 0;
        lsp().remember_place();
        go_to_place(t.files[static_cast<size_t>(at.file)], at.line + 1, col + 1);
    } else if ((k.key == SDLK_RIGHTBRACKET || k.key == SDLK_LEFTBRACKET) && !shift) {
        i64 to = -1;
        if (k.key == SDLK_RIGHTBRACKET) {
            for (size_t r = static_cast<size_t>(row) + 1; r < t.rows.size() && to < 0; ++r)
                if (t.rows[r].hit >= 0) to = static_cast<i64>(r);
        } else {
            for (size_t r = std::min<size_t>(static_cast<size_t>(row), t.rows.size()); r-- > 0 && to < 0;)
                if (t.rows[r].hit >= 0) to = static_cast<i64>(r);
        }
        if (to < 0) return notify(k.key == SDLK_RIGHTBRACKET ? "No hit after this one" : "No hit before this one"), terms().drop_text();
        d->ed.move_to(d->ed.buf.line_start(static_cast<u64>(to)) + t.rows[static_cast<size_t>(to)].prefix, false);
        scroll_to_cursor();
    } else if (k.key == SDLK_D && !shift) {
        if (!pending) {
            t.pending_d = true;
            return terms().drop_text();
        }
        if (row >= t.rows.size()) return terms().drop_text();
        const ResultsTab::Row& at = t.rows[static_cast<size_t>(row)];
        if (at.file < 0) return terms().drop_text();
        const std::string& path = t.files[static_cast<size_t>(at.file)];
        const bool heading = at.line == ~0u;
        if (!heading && at.hit < 0) return notify("No hit on this line"), terms().drop_text();
        std::erase_if(t.hits, [&](const ResultHit& h) { return h.path == path && (heading || h.line == at.line); });
        results_fill(*d, static_cast<i64>(row));
    } else {
        return false;
    }
    terms().drop_text();  // (the letter is not typed after it)
    dirty_ = true;
    return true;
}

// A search's replace, on the lines of the hits left only: each still as the
// tab shows it, or nothing is replaced (a line put in above would have
// another one changed).
void App::results_replace() {
    Doc* d = pane_->doc;
    if (!d || !d->results) return notify("No results tab in front");
    ResultsTab& t = *d->results;
    if (!t.can_replace) return notify("These results have nothing to replace with: search in files with \"Replace with\" there, then open them as a tab");
    if (t.editing && d->ed.modified()) return notify("The tab has changes of its own: save them, or stop editing it, first");
    if (t.reading) return notify("The files are still being read: replace once their lines are shown", 1);
    std::map<std::string, std::vector<u32>> lines;
    for (const ResultHit& h : t.hits) lines[h.path].push_back(h.line);
    size_t n_lines = 0;
    for (auto& [_, ls] : lines) {
        std::sort(ls.begin(), ls.end());
        ls.erase(std::unique(ls.begin(), ls.end()), ls.end());
        n_lines += ls.size();
    }
    if (n_lines == 0) return notify("No hits left to replace");
    if (!confirm("Replace on the " + std::to_string(n_lines) + (n_lines == 1 ? " line" : " lines") + " left, in " + std::to_string(lines.size()) +
                     (lines.size() == 1 ? " file?" : " files?"),
                 "Replace"))
        return;
    // (All or nothing, as one change to files: each file looked at first,
    // those not open written, then the open ones changed.)
    const u64 tab = d->id;
    u64 hits = 0, changed = 0;
    std::vector<std::string> failed;
    std::vector<u64> clean, dirty;
    FilesUndo undo{FileTx{"the replace in the hits left", 0, {}}, {}, {}};
    std::vector<std::pair<u64, const std::vector<u32>*>> tabs;
    for (const auto& [path, ls] : lines) {
        Pane* where = nullptr;
        size_t at = 0;
        if (find_open(path, &where, &at)) {
            const Doc& od = *where->docs[at];
            if (const char* kept = od.kept_as_is()) failed.push_back(leaf_of(path) + " (" + kept + ")");
            else if (!still_listed(t, path, ls, lines_in(od.ed, {ls.begin(), ls.end()}))) failed.push_back(leaf_of(path) + kChanged);
            else tabs.emplace_back(od.id, &ls);
            continue;
        }
        std::string text, why;
        if (!fs_read_whole(path, &text, &why, kFileMost, {})) {
            failed.push_back(leaf_of(path) + " (cannot be read)");
            continue;
        }
        if (!still_listed(t, path, ls, lines_in(text, {ls.begin(), ls.end()}))) {
            failed.push_back(leaf_of(path) + kChanged);
            continue;
        }
        std::vector<u64> starts = {0};
        for (size_t i = 0; i < text.size(); ++i)
            if (text[i] == '\n') starts.push_back(i + 1);
        std::string out;
        size_t from = 0;
        u64 n = 0;
        for (const u32 l : ls) {
            if (l >= starts.size()) continue;
            size_t s0 = starts[l], e = text.find('\n', s0);
            if (e == std::string::npos) e = text.size();
            if (e > s0 && text[e - 1] == '\r') --e;
            u64 k = 0;
            const std::string now = Vim::replace_text(std::string_view(text).substr(s0, e - s0), t.replace.pattern, t.replace.with, t.replace.rules, &k);
            out += text.substr(from, s0 - from) + now;
            from = e;
            n += k;
        }
        out += text.substr(from);
        if (!n) continue;
        undo.tx.steps.push_back({FileStep::kText, path, {}, std::move(text), std::move(out)});
        hits += n;
        ++changed;
    }
    if (failed.empty()) files_do(undo.tx, &failed);
    if (!failed.empty()) return notify("Nothing replaced, as " + std::to_string(failed.size()) + (failed.size() == 1 ? " file cannot be changed: " : " files cannot be changed: ") + files_said(failed), 1);
    for (const auto& [id, ls] : tabs) {
        Pane* where = nullptr;
        size_t at = 0;
        if (!find_doc(id, &where, &at)) continue;
        Doc& od = *where->docs[at];
        const bool had = od.ed.modified();
        FilesUndo::Open o = files_open_before(od);
        u64 n = 0;
        od.ed.begin_group(od.ed.cursor());
        for (size_t i = ls->size(); i-- > 0;) {  // (the last first: the places before stay where they are)
            const u32 l = (*ls)[i];
            if (l >= od.ed.buf.line_count()) continue;
            const u64 lo = od.ed.buf.line_start(l), hi = od.ed.line_end(l);
            n += Vim::replace_all(od.ed, t.replace.pattern, t.replace.with, t.replace.rules, lo, hi);
        }
        od.ed.end_group();
        where->cache_rev = ~0ull;
        if (!n) continue;
        (had ? dirty : clean).push_back(od.id);
        files_open_after(o, od, !had);
        undo.open.push_back(std::move(o));
        hits += n;
        ++changed;
    }
    const std::string unsaved = save_changed(clean, dirty);
    for (FilesUndo::Open& o : undo.open)
        if (o.saved && find_doc(o.doc) && find_doc(o.doc)->ed.modified()) o.saved = false;  // (not saved after all)
    if (Doc* back = find_doc(tab)) results_wrote(*back->results, undo.tx);
    files_keep(std::move(undo));
    if (Doc* back = find_doc(tab)) {
        Pane* where = nullptr;
        size_t at = 0;
        if (find_doc(tab, &where, &at)) {
            focus_pane(where);
            tab_show(at);
        }
        results_fill(*back, static_cast<i64>(back->ed.buf.line_of(back->ed.cursor())));
    }
    if (cfg_.modal) vim_attach();
    notify("Replaced " + std::to_string(hits) + (hits == 1 ? " hit in " : " hits in ") + std::to_string(changed) + (changed == 1 ? " file" : " files") + unsaved);
}

// Files just written: their lines, for the next time the tab is made.
void App::results_wrote(ResultsTab& t, const FileTx& tx) {
    const std::map<std::string, std::set<u32>> wanted = lines_wanted(t.hits);
    for (const FileStep& s : tx.steps)
        if (const auto w = wanted.find(s.path); w != wanted.end()) t.kept.insert_or_assign(s.path, lines_in(s.after, w->second));
}

// Edited in place, or read only again (what was changed and not saved going).
void App::results_edit() {
    Doc* d = pane_->doc;
    if (!d || !d->results) return notify("No results tab in front");
    ResultsTab& t = *d->results;
    t.editing = !t.editing;
    d->read_only = !t.editing;
    if (!t.editing) {
        results_read(*d);  // (as the files are now)
        results_fill(*d, static_cast<i64>(d->ed.buf.line_of(d->ed.cursor())));
        return notify("The results are read only again");
    }
    if (cfg_.modal) vim_attach();
    notify("Change the lines, then save: each is written to its file");
}

// Saved while edited in place: each changed line written to its file. The
// rows must be as many as they were, a line's number left as it is, and
// the headings and notes unchanged. All or none: a file whose line is no
// longer what the tab showed (or that cannot be written) and none is.
bool App::results_save(Doc& d) {
    ResultsTab& t = *d.results;
    Editor& ed = d.ed;
    if (ed.buf.line_count() != t.rows.size()) {
        notify("Lines were added or taken out: change lines only, then save (undo puts them back)", 1);
        return false;
    }
    struct Change {
        u32 line = 0;
        std::string was, now;
        size_t row = 0;
    };
    std::map<i32, std::vector<Change>> by_file;
    for (size_t i = 0; i < t.rows.size(); ++i) {
        const u64 s = ed.buf.line_start(i);
        const std::string cur = ed.buf.text(s, ed.line_end(i) - s);
        const ResultsTab::Row& r = t.rows[i];
        if (cur == r.whole) continue;
        if (r.file < 0 || r.line == ~0u) {
            notify("Line " + std::to_string(i + 1) + " is not a file's: only the files' lines can be changed", 1);
            return false;
        }
        if (r.cut) {
            notify("Line " + std::to_string(i + 1) + " is too long to be shown whole: change it in its file", 1);
            return false;
        }
        if (cur.compare(0, r.prefix, r.whole, 0, r.prefix) != 0) {
            notify("The number before line " + std::to_string(i + 1) + " was changed: leave the numbers as they are", 1);
            return false;
        }
        by_file[r.file].push_back({r.line, r.whole.substr(r.prefix), cur.substr(r.prefix), i});
    }
    if (by_file.empty()) {
        ed.mark_saved();
        notify("Nothing changed");
        return true;
    }
    // (All or nothing, as one change to files: each file looked at first,
    // its lines still as the tab showed them, those not open written, then
    // the open ones changed.)
    const u64 tab = d.id;
    u64 lines = 0, files = 0;
    std::vector<std::string> failed;
    std::vector<u64> clean, dirty;
    std::vector<size_t> written;
    FilesUndo undo{FileTx{"the results edited in place", 0, {}}, {}, {}};
    std::vector<std::pair<u64, std::vector<Change>*>> tabs;
    for (auto& [fi, changes] : by_file) {
        const std::string& path = t.files[static_cast<size_t>(fi)];
        std::sort(changes.begin(), changes.end(), [](const Change& a, const Change& b) { return a.line > b.line; });  // (the last first)
        Pane* where = nullptr;
        size_t at = 0;
        if (find_open(path, &where, &at)) {
            Doc& od = *where->docs[at];
            if (const char* kept = od.kept_as_is()) {
                failed.push_back(leaf_of(path) + " (" + kept + ")");
                continue;
            }
            bool same = true;
            for (const Change& c : changes) {
                if (c.line >= od.ed.buf.line_count()) {
                    same = false;
                    break;
                }
                const u64 s0 = od.ed.buf.line_start(c.line);
                std::string now = od.ed.buf.text(s0, od.ed.line_end(c.line) - s0);
                if (!now.empty() && now.back() == '\r') now.pop_back();
                same = same && now == c.was;
            }
            if (!same) failed.push_back(leaf_of(path) + " (changed since)");
            else tabs.emplace_back(od.id, &changes);
            continue;
        }
        std::string text, why;
        if (!fs_read_whole(path, &text, &why, kFileMost, {})) {
            failed.push_back(leaf_of(path) + " (cannot be read)");
            continue;
        }
        std::vector<u64> starts = {0};
        for (size_t i = 0; i < text.size(); ++i)
            if (text[i] == '\n') starts.push_back(i + 1);
        bool same = true;
        for (const Change& c : changes) {
            if (c.line >= starts.size()) {
                same = false;
                break;
            }
            size_t s0 = starts[c.line], e = text.find('\n', s0);
            if (e == std::string::npos) e = text.size();
            if (e > s0 && text[e - 1] == '\r') --e;
            same = same && text.compare(s0, e - s0, c.was) == 0;
        }
        if (!same) {
            failed.push_back(leaf_of(path) + " (changed since)");
            continue;
        }
        std::string out = text;
        for (const Change& c : changes) {  // (the last first)
            const size_t s0 = starts[c.line];
            size_t e = out.find('\n', s0);
            if (e == std::string::npos) e = out.size();
            if (e > s0 && out[e - 1] == '\r') --e;
            out.replace(s0, e - s0, c.now);
        }
        undo.tx.steps.push_back({FileStep::kText, path, {}, std::move(text), std::move(out)});
        for (const Change& c : changes) written.push_back(c.row);
        lines += changes.size();
        ++files;
    }
    if (failed.empty()) files_do(undo.tx, &failed);
    if (!failed.empty()) {
        notify("Nothing written, as " + std::to_string(failed.size()) + (failed.size() == 1 ? " file cannot be changed: " : " files cannot be changed: ") + files_said(failed), 1);
        return false;
    }
    for (const auto& [id, changes] : tabs) {
        Pane* where = nullptr;
        size_t at = 0;
        if (!find_doc(id, &where, &at)) continue;
        Doc& od = *where->docs[at];
        const bool had = od.ed.modified();
        FilesUndo::Open o = files_open_before(od);
        od.ed.begin_group(od.ed.cursor());
        for (const Change& c : *changes) {
            const u64 s0 = od.ed.buf.line_start(c.line);
            u64 e = od.ed.line_end(c.line);
            if (e > s0 && od.ed.buf.text(e - 1, 1) == "\r") --e;
            od.ed.replace(s0, e, c.now);
        }
        od.ed.end_group();
        where->cache_rev = ~0ull;
        (had ? dirty : clean).push_back(od.id);
        files_open_after(o, od, !had);
        undo.open.push_back(std::move(o));
        for (const Change& c : *changes) written.push_back(c.row);
        lines += changes->size();
        ++files;
    }
    const std::string unsaved = save_changed(clean, dirty);
    for (FilesUndo::Open& o : undo.open)
        if (o.saved && find_doc(o.doc) && find_doc(o.doc)->ed.modified()) o.saved = false;  // (not saved after all)
    if (Doc* back = find_doc(tab)) results_wrote(*back->results, undo.tx);
    if (!undo.tx.empty() || undo.open.size() > 1) files_keep(std::move(undo));
    if (Doc* back = find_doc(tab)) {
        Pane* where = nullptr;
        size_t at = 0;
        if (find_doc(tab, &where, &at)) {
            focus_pane(where);
            tab_show(at);
        }
        ResultsTab& bt = *back->results;
        for (const size_t r : written) {
            const u64 s = back->ed.buf.line_start(r);
            bt.rows[r].whole = back->ed.buf.text(s, back->ed.line_end(r) - s);
        }
        if (failed.empty()) back->ed.mark_saved();
    }
    notify("Wrote " + std::to_string(lines) + (lines == 1 ? " line to " : " lines to ") + std::to_string(files) + (files == 1 ? " file" : " files") + unsaved);
    return true;
}

BLIT_COMMANDS(Results, 340) {
    // Results as a tab (appresults.cpp): ] [ Enter and dd there; a search's replace in the hits left; the lines edited in place.
    cmds.own("Open Search in files' hits as a tab", {}, [this] { results_open(0); });
    cmds.own("Open the references as a tab", {}, [this] { results_open(1); });
    cmds.own("Open the call hierarchy as a tab", {}, [this] { results_open(2); });
    cmds.own("Open the problems as a tab", {}, [this] { results_open(3); });
    cmds.own("Replace in the hits left", {}, [this] { results_replace(); });
    cmds.own("Edit the results in place", {}, [this] { results_edit(); });
}

}  // namespace blit
