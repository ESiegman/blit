// The preview of a change to many files: what a rename, a code action,
// Replace in files or a move's #includes would change, all of it one diff
// in a tab, with a checkbox for each file and each change (refactorplan.hpp).
// x ticks or unticks what the cursor is on (a click on a checkbox, that
// one), a all or none, ] and [ go to the next change and the one before,
// } and { to the next file and the one before, Enter to the place in its
// file (from the list of files at the top, to that file's changes), and
// Cmd+Enter makes what is ticked: all or none, as one change to files that
// one undo takes back.
//
// A file or folder renamed or moved (in the Files tab, in a folder edited
// as text) has the #includes that named it looked for here, off the main
// thread (headermove.hpp), and Python's imports (pyimports.hpp) and the
// links in Markdown and HTML (doclinks.hpp): the edits that make them right
// are offered, those the language servers answered with when they were asked
// of the move among them, and undone with the move, as one.
#include "apprefactor.hpp"

#include <algorithm>
#include <map>
#include <optional>
#include <set>

#include "apppython.hpp"
#include "asm.hpp"
#include "config.hpp"
#include "cxxtext.hpp"
#include "doc.hpp"
#include "encoding.hpp"
#include "doclinks.hpp"
#include "finder.hpp"
#include "findmore.hpp"
#include "fsio.hpp"
#include "grid.hpp"
#include "headermove.hpp"
#include "keymods.hpp"
#include "lsp.hpp"
#include "mainqueue.hpp"
#include "notefolders.hpp"
#include "notelinks.hpp"
#include "paths.hpp"
#include "pyimports.hpp"
#include "refactorplan.hpp"
#include "regex.hpp"
#include "remote.hpp"
#include "strutil.hpp"

namespace blit {

struct RefactorTab {
    RefactorAsk ask;
    RefactorPlan plan;
    std::vector<RefactorRow> rows;
    u64 from = 0;         // the tab it was asked for in: back to it once it is made
    bool bracket = false;  // (] or [ typed: a c after it is part of it, as Vim's ]c)
    bool settled = false;  // (its `then` told)
};

std::string compile_database_path(const std::string& file, const std::string& root);  // (appfilecompile.cpp)

namespace {

constexpr u64 kFileMost = 64u << 20;     // a file changed is no larger
constexpr u64 kSourceMost = 8u << 20;    // nor one whose #includes are read
constexpr size_t kNamesAtOnce = 100;     // names looked for in one search
constexpr size_t kNamesMost = 2000;      // more than these moved: every #include is looked at instead

std::string leaf(const std::string& path) { return std::string(path_base(path)); }
std::string up(const std::string& path) { return path.substr(0, std::min(path.rfind('/'), path.size())); }
bool in_folder(const std::string& path, const std::string& dir) { return !dir.empty() && path.starts_with(dir + "/"); }

// A project's folder, for a file in it: the nearest one up with a version
// control's folder or a build's or a language's own file; else its own.
std::string project_root_of(const std::string& path) {
    std::string top;  // (CMakeLists.txt, a Makefile: the highest, as each folder may have one)
    for (std::string d = up(path); d.size() > 1; d = up(d)) {
        for (const char* mark : {"/.git", "/.jj", "/.hg", "/pyproject.toml", "/setup.py", "/setup.cfg"})
            if (fs_kind(d + mark) != 0) return d;
        for (const char* mark : {"/CMakeLists.txt", "/Makefile", "/meson.build", "/compile_commands.json"})
            if (fs_kind(d + mark) != 0) top = d;
        if (is_remote(d) && d.find('/', d.find("://") + 3) == std::string::npos) break;
    }
    return top.empty() ? up(path) : top;
}

// A Python project's folder, for a folder in it: the nearest one up with
// pyproject.toml, setup.py, setup.cfg or .git; else the one its packages
// (folders with __init__.py) are in.
std::string python_project_root(const std::string& dir) {
    std::string d = dir;
    while (d.size() > 1 && d.back() == '/') d.pop_back();
    for (std::string at = d; !at.empty();) {
        for (const char* mark : {"/pyproject.toml", "/setup.py", "/setup.cfg", "/.git", "/.jj"})
            if (fs_kind(at + mark) != 0) return at;
        const size_t slash = at.rfind('/');
        if (slash == std::string::npos || slash == 0) break;
        at.resize(slash);
    }
    while (fs_kind(d + "/__init__.py") != 0 && d.rfind('/') > 0) d.resize(d.rfind('/'));
    return d;
}

using Texts = std::map<std::string, std::string>;  // (open files with changes not saved: their texts)

bool source_text(const Texts& open, const std::string& path, std::string* text) {
    if (const auto it = open.find(path); it != open.end()) return *text = it->second, true;
    return fs_read(path, text, kSourceMost);
}

// The imports of the Python modules moved (under the project's `root`) in
// the project's other .py files (not a venv's, nor a cache's: the first
// 5000 looked at), as edits to make.
void python_edits(const std::string& root, const FileMoves& moves, const Texts& open, const std::function<bool()>& stopped, LspWorkspaceEdit* edit) {
    std::vector<std::pair<std::string, std::string>> moved;  // (each module's name before and after)
    for (const auto& [from, to] : moves) {
        if (!(from.ends_with(".py") && to.ends_with(".py")) && fs_kind(to) != 2) continue;
        const std::string a = python_module_name(root, from), b = python_module_name(root, to);
        if (!a.empty() && !b.empty() && a != b) moved.emplace_back(a, b);
    }
    if (moved.empty()) return;
    size_t looked = 0;
    std::vector<std::string> todo = {root};
    while (!todo.empty() && looked < 5000 && !stopped()) {
        const std::string d = std::move(todo.back());
        todo.pop_back();
        for (const FsEntry& e : fs_list(d)) {
            if (e.dir) {
                if (e.name.starts_with(".") || e.name == "venv" || e.name == "__pycache__" || e.name == "node_modules" || e.name == "site-packages" || e.name == "build") continue;
                todo.push_back(d + "/" + e.name);
                continue;
            }
            if (!e.name.ends_with(".py") || ++looked > 5000) continue;
            LspFileEdit f;
            f.path = d + "/" + e.name;
            std::string text;
            if (!source_text(open, f.path, &text)) continue;
            std::string self = python_module_name(root, f.path);
            if (f.path.ends_with("/__init__.py") && !self.empty() && self != "__init__") self += ".__init__";  // (from .x import in it: in the package itself)
            for (const auto& [a, b] : moved)
                for (const PyImportEdit& x : python_import_edits(text, self, a, b)) f.edits.push_back({x.line, x.col, x.line, x.col + x.len, x.text});
            if (!f.edits.empty()) edit->files.push_back(std::move(f));
        }
    }
}

// The folders searched for what each file includes: its own compile
// command's; a header's (or a file none has), those of the command whose
// file is nearest to it, then the others'.
class IncludeFolders {
public:
    IncludeFolders(const std::string& near, const std::string& root) {
        const std::string db = compile_database_path(near, root);
        std::string text, host, there;
        if (db.empty() || !fs_read(db, &text, 256u << 20)) return;
        const std::string machine = split_remote(db, &host, &there) ? db.substr(0, db.size() - there.size()) : std::string();
        std::map<std::vector<std::string>, size_t> known;
        for (const CompileCommand& c : compile_commands_read(text)) {
            std::vector<std::string> dirs;
            for (const std::string& d : include_dirs(c.words, c.dir)) dirs.push_back(path_plain(machine + d));
            const auto [it, fresh] = known.try_emplace(std::move(dirs), lists_.size());
            if (fresh) lists_.push_back({it->first, {}});
            const std::string file = path_plain(machine + c.file);
            lists_[it->second].files.push_back(file);
            of_.try_emplace(file, it->second);
        }
    }
    std::vector<std::string> of(const std::string& file) const {
        if (const auto it = of_.find(file); it != of_.end()) return lists_[it->second].dirs;
        std::vector<std::pair<size_t, size_t>> order;  // (how much of the path is not shared, the list)
        for (size_t i = 0; i < lists_.size(); ++i) {
            size_t best = 0;
            for (const std::string& f : lists_[i].files) best = std::max(best, static_cast<size_t>(std::ranges::mismatch(f, file).in1 - f.begin()));
            order.emplace_back(file.size() - std::min(best, file.size()), i);
        }
        std::ranges::sort(order);
        std::vector<std::string> out;
        std::set<std::string> have;
        for (const auto& [_, i] : order)
            for (const std::string& d : lists_[i].dirs)
                if (have.insert(d).second) out.push_back(d);
        return out;
    }

private:
    struct List {
        std::vector<std::string> dirs, files;
    };
    std::vector<List> lists_;
    std::map<std::string, size_t> of_;
};

// The project's files once some were moved, searched for what names those
// (on this machine or another), and read. For a worker thread.
class MovedProject {
public:
    MovedProject(const std::string& top, const FileMoves& those, const FinderOptions& how, const std::function<bool()>& stopped)
        : root(top), moves(those), finder_(&finder_hooks()), stopped_(stopped) {
        finder_.set_options(how);
        finder_.index(root);
        if (!finished()) return;
        const std::shared_ptr<const FileIndex> ix = finder_.files();
        if (!ix) return;
        for (size_t i = 0; i < ix->size(); ++i) {
            std::string path = index_path(*ix, ix->path(i));
            for (const auto& [from, to] : moves)
                if (path == to || in_folder(path, to)) {
                    names.insert(leaf(path == to ? from : path));
                    moved.insert(path);
                }
            known.insert(std::move(path));
        }
    }
    // The files of those `wanted` that may name one `of` these: those with
    // the name in them (in `scope`), those moved, and those open with
    // changes not saved. (`any`: what is looked for in place of very many names.)
    std::set<std::string> look(const std::set<std::string>& of, const FindScope& scope, const Texts& open, bool (*wanted)(std::string_view path), std::vector<std::string> any);
    // What is at a path now (as fs_kind says it).
    int kind(const std::string& path) {
        if (known.contains(path)) return 1;
        const auto [it, fresh] = asked_.try_emplace(path, 0);  // (one left out of the list: ignored by git, outside the project)
        if (fresh) it->second = fs_kind(path);
        return it->second;
    }
    const std::string& root;
    const FileMoves& moves;
    std::set<std::string> known, moved, names;  // (every file, those moved, and their names before)

private:
    bool finished() {
        while (!finder_.wait_idle_for(50))
            if (stopped_()) return false;
        return !stopped_();
    }
    Finder finder_;
    const std::function<bool()>& stopped_;
    std::map<std::string, int> asked_;
};

std::set<std::string> MovedProject::look(const std::set<std::string>& of, const FindScope& scope, const Texts& open, bool (*wanted)(std::string_view path), std::vector<std::string> any) {
    std::set<std::string> out;
    for (const std::string& path : moved)
        if (wanted(path)) out.insert(path);  // (what it names itself, from where it is now)
    for (const auto& [path, _] : open)
        if (in_folder(path, root) && wanted(path)) out.insert(path);
    const bool far = is_remote(root);
    std::vector<std::string> asks;  // (a pattern for many names at once; another machine is asked for each by itself)
    if (of.size() > kNamesMost) {
        asks = std::move(any);
    } else if (far) {
        asks.assign(of.begin(), of.end());
    } else {
        size_t n = 0;
        for (const std::string& name : of) {
            if (n++ % kNamesAtOnce == 0) asks.emplace_back();
            else asks.back() += "\\|";
            asks.back() += regex_escape(name, 0);
        }
    }
    for (const std::string& ask : asks) {
        TextQuery q;
        q.exact = true;
        (!far && of.size() <= kNamesMost ? q.regex : q.phrase) = true;
        finder_.find_text(ask, q, scope);
        if (!finished()) return {};
        const std::shared_ptr<const FindResults> r = finder_.results();
        if (!r || !r->index) continue;
        for (const FindHit& h : r->hits)
            if (const std::string path = index_path(*r->index, r->index->path(h.file)); wanted(path)) out.insert(path);
    }
    return out;
}

// The #includes of the project's files that the moves broke, as edits to
// make.
void include_edits(MovedProject& project, const Texts& open, const std::function<bool()>& stopped, LspWorkspaceEdit* edit) {
    if (project.names.empty()) return;
    const std::string& root = project.root;
    const FileMoves& moves = project.moves;
    const std::set<std::string> look = project.look(project.names, {}, open, includes_others, {"include"});
    IncludeMove m{moves, root, {}, {}};
    m.there = [&](const std::string& path) { return project.kind(path) == 1; };
    std::optional<IncludeFolders> folders;
    m.dirs = [&](const std::string& file) {
        if (!folders) folders.emplace(moves.front().second, root);
        return folders->of(file);
    };
    for (const std::string& path : look) {
        if (stopped()) return;
        std::string text;
        if (!source_text(open, path, &text)) continue;
        std::vector<PlanEdit> edits;
        for (IncludeEdit& e : include_move_edits(text, path, m)) edits.push_back({e.start, e.end, std::move(e.text), edits.size()});
        if (!edits.empty()) edit->files.push_back({path, plan_places(text, edits)});
    }
}

// The links in the project's documents that they broke (but in the notes'
// folders, whose links have followed already).
void link_edits(MovedProject& project, const NoteFolders& notes, const Texts& open, const std::function<bool()>& stopped, LspWorkspaceEdit* edit) {
    std::set<std::string> names = project.names;
    for (const auto& [from, _] : project.moves) names.insert(leaf(from));  // (a folder can be linked to as well)
    for (const std::string& n : std::set<std::string>(names)) names.insert(link_encoded(n, false)), names.insert(link_encoded(n, true));
    FindScope documents;
    documents.include = doc_link_globs();
    const DocLinkMove how{project.moves, project.root, [&](const std::string& path) { return project.kind(path) != 0; }};
    for (const std::string& path : project.look(names, documents, open, links_others, {"](", "href", "src"})) {
        if (stopped()) return;
        if (!notes.place(path).empty()) continue;
        std::string text;
        if (!source_text(open, path, &text)) continue;
        std::vector<PlanEdit> edits;
        for (IncludeEdit& e : doc_link_edits(text, path, how)) edits.push_back({e.start, e.end, std::move(e.text), edits.size()});
        if (!edits.empty()) edit->files.push_back({path, plan_places(text, edits)});
    }
}

// A language server's edits, made about the files where they were, as edits
// to them where they are now, by bytes.
LspWorkspaceEdit server_edits(const std::vector<LspWorkspaceEdit>& answers, const FileMoves& moves, const NoteFolders& notes, const Texts& open) {
    LspWorkspaceEdit out;
    out.utf16 = false;
    for (const LspWorkspaceEdit& e : answers)
        for (const LspFileEdit& f : e.files) {  // (files it would make or move itself are left: what is moved is moved)
            const std::string path = moved_to(moves, f.path);
            if (!notes.place(path).empty() && links_others(path)) continue;  // (changed already)
            std::string text;
            if (!source_text(open, path, &text)) continue;
            if (std::vector<LspTextEdit> edits = plan_places(text, plan_edits(text, f.edits, e.utf16)); !edits.empty()) out.files.push_back({path, std::move(edits)});
        }
    return out;
}

// Edits to the same files put together, a file once: of two that change the
// same text, the one already there stays. False: none was added.
bool edits_join(LspWorkspaceEdit* all, LspWorkspaceEdit more) {
    bool any = false;
    const auto at = [](u32 line, u32 col) { return u64{line} << 32 | col; };
    for (LspFileEdit& f : more.files) {
        auto it = std::ranges::find(all->files, f.path, &LspFileEdit::path);
        if (it == all->files.end()) it = all->files.insert(it, {f.path, {}});
        const std::vector<LspTextEdit> had = it->edits;
        for (LspTextEdit& e : f.edits) {
            if (std::ranges::any_of(had, [&](const LspTextEdit& h) { return at(e.l0, e.c0) <= at(h.l1, h.c1) && at(h.l0, h.c0) <= at(e.l1, e.c1); })) continue;
            it->edits.push_back(std::move(e));
            any = true;
        }
        std::ranges::stable_sort(it->edits, {}, [&](const LspTextEdit& e) { return at(e.l0, e.c0); });
    }
    return any;
}

}  // namespace

// A file's text as it is now: its tab's, else the disk's.
bool RefactorFeature::text_now(const std::string& path, std::string* text, std::string* why) {
    if (const Doc* d = session_.edit_doc(path)) {
        if (d->loading) return *why = "still loading", false;
        if (d->read_only) return *why = "read only", false;
        return *text = d->ed.buf.text(0, d->ed.buf.size()), true;
    }
    if (!fs_read(path, text, kFileMost)) return *why = "cannot be read", false;
    (void)encoding_searched(text);  // (its places are the text's: lsp_apply reads it so too)
    return true;
}

void RefactorFeature::show(RefactorAsk ask, size_t file) {
    RefactorPlan plan = refactor_plan(*ask.edit, ask.title, [this](const std::string& p, std::string* t, std::string* w) { return text_now(p, t, w); });
    if (plan.files.empty()) {
        status_.notify("Nothing to change");
        if (ask.then) ask.then(false);
        return;
    }
    u64 id = 0;
    Doc* was = layout_.tab_titled(ask.title, [](const Doc& d) { return d.refactor != nullptr; });
    const u64 from = was && was == docs_.front_doc() ? was->refactor->from : docs_.front_id();
    if (was) forget(*was), id = was->id;  // (the same asked again: in its place)
    // (Ticked again as it was asked for: a file's place in the list is its place in the edit.)
    size_t at = 0;
    const bool listed = plan.files.size() > 1 && file == RefactorAccess::kNoFile;
    for (size_t i = 0; i < plan.files.size(); ++i)
        if (plan.files[i].kind == PlanFile::kText && plan.files[i].from == file) at = i;
    Doc* d = panels_.view_open(&id, ask.title.c_str());
    d->read_only = true;
    d->refactor = std::make_shared<RefactorTab>();
    d->refactor->ask = std::move(ask);
    d->refactor->plan = std::move(plan);
    d->refactor->from = from;
    d->style_bits[1] = kInkAdded << kCellInkShift;
    d->style_bits[2] = kInkDiagnostic << kCellInkShift;
    lay(*d, 0);
    const std::vector<RefactorRow>& rows = d->refactor->rows;
    for (size_t r = 0; r < rows.size(); ++r) {
        const bool change = !rows[r].listed && rows[r].box != ~0u && (rows[r].change >= 0 || d->refactor->plan.files[at].kind != PlanFile::kText);
        if (rows[r].file != static_cast<i32>(at) || !(listed ? rows[r].listed : change)) continue;
        d->ed.move_to(d->ed.buf.line_start(r) + (listed ? 0 : rows[r].box), false);
        docs_.cursor_shown();
        break;
    }
    if (workspace_.config().modal) docs_.vim_attach();
    status_.redraw();
}

// The tab's text made again, the cursor on `line` (-1: where it is).
void RefactorFeature::lay(Doc& d, i64 line) {
    RefactorTab& t = *d.refactor;
    const std::string make_keys = input_.chord_text(SDLK_RETURN, kPrimaryMod);
    // (Making them first, and all of it short: a narrow split shows the start of the line.)
    const std::string keys = make_keys + ": make   x: tick   a: all   ] [: next, previous   " + (t.plan.files.size() > 1 ? "} {: by file   " : "") + "Enter: go there";
    const std::string* root = workspace_.open_folder();
    RefactorText laid = refactor_lay(t.plan, keys, [root](const std::string& p) { return short_path(p, root); });
    t.rows = std::move(laid.rows);
    panels_.view_fill(d.id, std::move(laid.text), std::move(laid.off), std::move(laid.style), line, 0);
}

Doc* RefactorFeature::here(bool say) {
    Doc* d = docs_.front_doc();
    if (d && d->refactor) return d;
    if (say) status_.notify("No preview of changes in front: a rename, a code action or Replace in files opens one");
    return nullptr;
}

void RefactorFeature::toggle_at(Doc& d, u64 line) {
    RefactorTab& t = *d.refactor;
    if (line >= t.rows.size()) return;
    const RefactorRow& r = t.rows[line];
    if (line > 0 && (r.file < 0 || (r.change < 0 && r.box == ~0u))) return status_.notify("No change on this line");
    refactor_toggle(t.plan, r.file, r.change);
    lay(d, -1);
}

void RefactorFeature::toggle() {
    if (Doc* d = here(true)) toggle_at(*d, d->ed.buf.line_of(d->ed.cursor()));
}

void RefactorFeature::toggle_all() {
    if (Doc* d = here(true)) refactor_toggle(d->refactor->plan, -1, -1), lay(*d, -1);
}

bool RefactorFeature::click(u64 off) {
    Doc* d = here(false);
    if (!d) return false;
    const u64 line = d->ed.buf.line_of(std::min(off, d->ed.buf.size())), col = off - d->ed.buf.line_start(line);
    const std::vector<RefactorRow>& rows = d->refactor->rows;
    if (line >= rows.size() || rows[line].box == ~0u || col < rows[line].box || col > rows[line].box + 3) return false;  // (the place is the nearest between two characters: past the "]" for its right half)
    d->ed.move_to(off, false);
    toggle_at(*d, line);
    return true;
}

bool RefactorFeature::key(const SDL_KeyboardEvent& k) {
    Doc* d = here(false);
    if (!d) return false;
    RefactorTab& t = *d->refactor;
    const bool bracket = std::exchange(t.bracket, false);
    const bool enter = k.key == SDLK_RETURN || k.key == SDLK_KP_ENTER;
    if (enter && (k.mod & kPrimaryMod) && !(k.mod & (SDL_KMOD_ALT | SDL_KMOD_SHIFT))) {
        panels_.key_taken();
        make();
        return true;
    }
    const bool shift = k.mod & SDL_KMOD_SHIFT;
    const bool right = k.key == SDLK_RIGHTBRACE || (shift && k.key == SDLK_RIGHTBRACKET), left = k.key == SDLK_LEFTBRACE || (shift && k.key == SDLK_LEFTBRACKET);
    if ((k.mod & (SDL_KMOD_CTRL | SDL_KMOD_GUI | SDL_KMOD_ALT)) || (shift && !right && !left)) return false;
    if (workspace_.config().modal) {
        docs_.vim_attach();
        if (!input_.vim_normal_bare()) return false;
    }
    const u64 line = d->ed.buf.line_of(d->ed.cursor());
    auto file_shown = [&](i64 to) {  // (its changes in view with it)
        d->ed.move_to(d->ed.buf.line_start(static_cast<u64>(to)), false);
        docs_.cursor_shown();
        layout_.scroll_line_third(static_cast<u64>(to));
    };
    if (right || left) {
        if (const i64 to = refactor_file_row(t.rows, static_cast<size_t>(line), right); to >= 0) file_shown(to);
        else status_.notify(right ? "The last file" : "The first file");
    } else if (k.key == SDLK_X || k.key == SDLK_SPACE) {
        toggle_at(*d, line);
    } else if (k.key == SDLK_A) {
        toggle_all();
    } else if (k.key == SDLK_C && bracket) {  // (]c: gone to already)
    } else if (k.key == SDLK_RIGHTBRACKET || k.key == SDLK_LEFTBRACKET) {
        t.bracket = true;
        const bool on = k.key == SDLK_RIGHTBRACKET;
        i64 to = -1;
        auto change = [&](size_t r) { return t.rows[r].box != ~0u && !t.rows[r].listed && (t.rows[r].change >= 0 || t.plan.files[static_cast<size_t>(t.rows[r].file)].kind != PlanFile::kText); };
        // (From a row of the list: that file's first.)
        const size_t after = line < t.rows.size() && t.rows[line].listed ? static_cast<size_t>(std::max<i64>(0, refactor_file_row(t.rows, static_cast<size_t>(line), true))) : static_cast<size_t>(line) + 1;
        for (size_t r = after; on && r < t.rows.size() && to < 0; ++r)
            if (change(r)) to = static_cast<i64>(r);
        for (size_t r = std::min<size_t>(static_cast<size_t>(line), t.rows.size()); !on && r-- > 0 && to < 0;)
            if (change(r)) to = static_cast<i64>(r);
        if (to < 0) {
            status_.notify(on ? "The last change" : "The first change");
        } else {
            d->ed.move_to(d->ed.buf.line_start(static_cast<u64>(to)) + t.rows[static_cast<size_t>(to)].box, false);
            docs_.cursor_shown();
        }
    } else if (enter) {
        if (line < t.rows.size() && t.rows[line].listed) {
            if (const i64 to = refactor_file_row(t.rows, static_cast<size_t>(line), true); to >= 0) file_shown(to);
        } else if (line < t.rows.size() && t.rows[line].file >= 0) {
            const PlanFile& f = t.plan.files[static_cast<size_t>(t.rows[line].file)];
            if (f.kind == PlanFile::kMake) {
                status_.notify("The file is not there yet");
            } else {
                u32 at = t.rows[line].line;
                if (at == ~0u) at = f.changes.empty() ? 0 : f.changes.front().line;
                const std::string path = f.kind == PlanFile::kText ? f.at : f.path;
                docs_.go_to(path, at + 1, 1);
            }
        }
    } else {
        return false;
    }
    panels_.key_taken();
    status_.redraw();
    return true;
}

void RefactorFeature::make() {
    Doc* d = here(true);
    if (!d) return;
    std::shared_ptr<RefactorTab> t = d->refactor;
    const LspWorkspaceEdit e = refactor_ticked(*t->ask.edit, t->plan);
    if (e.empty()) return status_.notify("Nothing is ticked");
    // (The changes are about the texts shown: a file changed since is not guessed at.)
    std::vector<std::string> since;
    for (const PlanFile& f : t->plan.files) {
        if (f.kind == PlanFile::kDelete && f.on && !f.before.empty())
            if (std::string now, why; text_now(f.path, &now, &why) && now != f.before) since.push_back(leaf(f.path) + " (changed since)");
        if (f.kind != PlanFile::kText || plan_file_state(f) == 0) continue;
        std::string now, why;
        if (!text_now(f.at, &now, &why)) since.push_back(leaf(f.at) + " (" + why + ")");
        else if (now != f.before) since.push_back(leaf(f.at) + " (changed since)");
    }
    if (!since.empty()) return status_.notify("Nothing changed, as the preview is out of date: " + session_.files_said(since) + ". Untick it, or ask again", 1);
    const u64 id = d->id, from = t->from;
    if (!make_edit(t->ask, e)) return;
    t->settled = true;
    docs_.close_tab(id);
    if (from && from != id && docs_.find_doc(from)) docs_.show_doc(from);
    if (t->ask.then) t->ask.then(true);
}

bool RefactorFeature::make_edit(const RefactorAsk& ask, const LspWorkspaceEdit& e) {
    if (!ask.moved_to.empty() && fs_kind(ask.moved_to) == 0) return status_.notify("Nothing changed: " + leaf(ask.moved_to) + " is no longer where it was moved", 1), false;
    std::string said;
    const bool ok = code_.lsp_apply(e, &said, {ask.what, ask.save, true, ask.moved_from, ask.moved_to});
    if (ok) said.insert(std::min(said.find(';'), said.size()), ask.note);  // (after how much changed)
    status_.notify(ask.done + ": " + said, ok ? 0 : 1);
    return ok;
}

// The tab going with nothing made (its server, waiting to hear, told so).
void RefactorFeature::forget(const Doc& d) {
    if (!d.refactor || std::exchange(d.refactor->settled, true) || !d.refactor->ask.then) return;
    tasks_.main_queue().post([then = d.refactor->ask.then] { then(false); });
}

void RefactorFeature::offer(const std::string& prompt, const std::string& head, RefactorAsk ask) {
    size_t edits = 0, made = 0, moved = 0, gone = 0;
    const LspWorkspaceEdit& e = *ask.edit;
    for (const LspFileEdit& f : e.files) edits += f.edits.size();
    for (const LspFileOp& op : e.ops) (op.kind == LspFileOp::kCreate ? made : op.kind == LspFileOp::kRename ? moved : gone) += 1;
    std::string first = head + ": " + std::to_string(edits) + (edits == 1 ? " edit in " : " edits in ") + std::to_string(e.files.size()) + (e.files.size() == 1 ? " file" : " files");
    for (const auto& [n, done] : {std::pair<size_t, const char*>{made, "made"}, {moved, "renamed"}, {gone, "deleted"}})
        if (n) first += ", " + std::to_string(n) + (n == 1 ? " file " : " files ") + done;
    std::vector<std::string> items = {first + ask.note};
    const std::string* root = workspace_.open_folder();
    // (Each open file it changes, as its text is now: the change is about
    // that text, and is not made to one typed in since.)
    std::vector<std::pair<u64, u64>> revs;
    for (const LspFileEdit& f : e.files) {
        items.push_back(short_path(f.path, root) + "  " + std::to_string(f.edits.size()) + (f.edits.size() == 1 ? " edit" : " edits"));
        if (const Doc* d = session_.edit_doc(f.path)) revs.emplace_back(d->id, d->ed.revision());
    }
    status_.choose(prompt, std::move(items), [this, ask = std::move(ask), revs](int i) {
        if (i > 0) return show(ask, static_cast<size_t>(i) - 1);
        for (const auto& [id, rev] : revs)
            if (const Doc* d = docs_.find_doc(id); !d || d->ed.revision() != rev) return status_.notify("Nothing changed: the text changed meanwhile", 1);
        const bool ok = make_edit(ask, *ask.edit);
        if (ask.then) ask.then(ok);
    });
    status_.find_ask_footer("on a file: its changes first");
}

void RefactorFeature::files_moved(std::vector<std::pair<std::string, std::string>> moves) {
    std::erase_if(moves, [](const auto& m) { return m.first == m.second; });
    if (moves.empty()) return;
    std::vector<LspWorkspaceEdit> answers = code_.lsp_files_moved(moves);
    code_.notes_moved(moves);  // (notes: the links to them follow at once, appnotelinks.cpp)
    const NoteFolders& folders = workspace_.notes_folders();
    const bool among_notes = std::ranges::all_of(moves, [&](const auto& m) { return !folders.place(m.first).empty() && !folders.place(m.second).empty(); });
    const NoteFolders notes = among_notes ? folders : NoteFolders();
    std::string root;
    if (const std::string* open = workspace_.open_folder(); open && in_folder(moves.front().second, *open)) root = *open;
    // (Python's project: its interpreter's, else found by its files.)
    std::string python;
    const bool here = !is_remote(moves.front().second);
    if (here)
        if (const std::optional<PyFound> py = python_.python_known(up(moves.front().second)); py) python = py->root;
    Texts open;
    for (const Doc* d : docs_.open_docs())
        if (!d->ed.path.empty() && d->title.empty() && !d->loading && !d->read_only && d->ed.modified() && d->ed.buf.size() <= kSourceMost)
            open[is_remote(d->ed.path) ? d->ed.path : full_path(d->ed.path)] = d->ed.buf.text(0, d->ed.buf.size());
    FinderOptions how;
    how.ignore = workspace_.config().search_ignore;
    how.gitignore = workspace_.config().search_gitignore;
    ++busy_;
    session_.copy_thread([this, moves = std::move(moves), answers = std::move(answers), notes, root, python, here, open = std::move(open), how](std::stop_token stop) {
        const std::function<bool()> stopped = [&stop] { return stop.stop_requested(); };
        LspWorkspaceEdit includes, imports, links;
        includes.utf16 = imports.utf16 = links.utf16 = false;
        const std::string top = root.empty() ? project_root_of(moves.front().second) : root;
        MovedProject project(top, moves, how, stopped);
        include_edits(project, open, stopped, &includes);
        link_edits(project, notes, open, stopped, &links);
        if (here) python_edits(python.empty() ? python_project_root(up(moves.front().second)) : python, moves, open, stopped, &imports);
        if (stopped()) return;
        // (A language's own server knows best what names a file.)
        auto edit = std::make_shared<LspWorkspaceEdit>();
        edit->utf16 = false;
        const bool uses = edits_join(edit.get(), server_edits(answers, moves, notes, open));
        const bool c = edits_join(edit.get(), std::move(includes)), py = edits_join(edit.get(), std::move(imports)), doc = edits_join(edit.get(), std::move(links));
        std::erase_if(edit->files, [](const LspFileEdit& f) { return f.edits.empty(); });
        std::ranges::stable_sort(edit->files, {}, &LspFileEdit::path);
        std::vector<std::string> kinds;
        for (const auto& [any, name] : {std::pair{c, "#includes"}, {py || uses, "imports"}, {doc, "links"}})
            if (any) kinds.emplace_back(name);
        std::string what;
        for (size_t i = 0; i < kinds.size(); ++i) what += (i == 0 ? "" : i + 1 == kinds.size() ? " and " : ", ") + kinds[i];
        tasks_.main_queue().post([this, moves, edit, what] {
            --busy_;
            if (edit->empty()) return;
            RefactorAsk ask;
            ask.title = "The " + what + " after the move";
            ask.what = "the " + what + " after a move";
            ask.done = what.starts_with('#') ? "I" + what.substr(2) : what;  // ("Includes and imports updated")
            ask.done[0] = static_cast<char>(std::toupper(static_cast<unsigned char>(ask.done[0])));
            ask.done += " updated";
            ask.edit = edit;
            ask.moved_from = moves.front().first, ask.moved_to = moves.front().second;
            const std::string prompt = moves.size() > 1 ? "Files were moved" : leaf(moves.front().first) == leaf(moves.front().second) ? leaf(moves.front().first) + " was moved" : leaf(moves.front().first) + " was renamed";
            const std::string head = "Update the " + what;
            if (!status_.find_open()) return offer(prompt, head, std::move(ask));
            // (Something else is being typed in the box: a message that waits, not the list over it.)
            status_.notify_act(prompt + ": its " + what + " can follow", 0, "Show", [this, prompt, head, ask] { offer(prompt, head, ask); });
        });
    });
}

}  // namespace blit
