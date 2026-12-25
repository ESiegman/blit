// Modal editing, App's part: Vim's engine wired to the clipboard and the
// syntax trees, what Vim asks for after keys (save, close, another split,
// gf, the diagnostics, :ls, :b, :cd, :windo ...). The rest, keys on their
// way to Vim, the bottom line and the matches lit, is VimFeature's
// (appvim.hpp, appvimfeature.cpp).
#include <algorithm>
#include <cmath>
#include <cstring>

#include <SDL3/SDL.h>

#include "app.hpp"
#include "appnotelive.hpp"
#include "appvim.hpp"
#include "appfind.hpp"
#include "applsp.hpp"
#include "appgit.hpp"
#include "appremote.hpp"
#include "appdocs.hpp"
#include "applibrary.hpp"
#include "appcodenotes.hpp"
#include "appdired.hpp"
#include "appnotelinks.hpp"
#include "appdatagen.hpp"
#include "appscriptdocs.hpp"
#include "appscratchpad.hpp"
#include "builds.hpp"
#include "fsio.hpp"
#include "git.hpp"
#include "grammars.hpp"
#include "lsp.hpp"
#include "safewrite.hpp"
#include "scripthooks.hpp"
#include "engine.hpp"
#include "vim.hpp"
#include "wake.hpp"
#include "filelist.hpp"
#include "buildscan.hpp"
#include "look.hpp"
#include "remote.hpp"
#include "scriptdoc.hpp"
#include "textbox.hpp"
#include "utf8.hpp"

namespace blit {
void App::vim_create() {
    vim_->clipboard_get = [this] { return clip_get(); };
    vim_->clipboard_set = [this](const std::string& s) { clip_set(s); };
    vim_->on_yank = [this](const Vim::Register& r) { clip_note(r.text, r.linewise, r.blockwise); };  // (the clipboard history)
    vim_->on_put = [this](const Editor& ed, u64 point, const std::shared_ptr<const Vim::Register>& what, Vim::PutAgain again) {
        if (!pane_ || !pane_->doc || &pane_->doc->ed != &ed) return;
        paste_last_ = {pane_->doc->id, ed.revision(), point, [again = std::move(again)](Doc& d, const ClipEntry& e, bool fit) { again(d.ed, {e.text, e.linewise, e.blockwise}, fit); },
                       [what] { return ClipEntry{what->text, what->linewise, 0, what->blockwise}; }, {}, 0, 0};
    };
    vim_->put_other = [this](i64 by) { return paste_other(by); };
#if defined(__linux__)
    vim_->primary_get = [this]() -> std::string {
        if (!cfg_.primary_selection) return clip_get();
        char* t = SDL_GetPrimarySelectionText();
        std::string s = t ? t : "";
        SDL_free(t);
        return s;
    };
    vim_->primary_set = [this](const std::string& s) {
        if (!cfg_.primary_selection) return clip_set(s);
        SDL_SetPrimarySelectionText(s.c_str());
        primary_last_ = s;
    };
#endif
    // (Commands with a capital: the scripts', and blit's own for plugins, which make a Lua state when there is none.)
    vim_->has_user_command = [this](std::string_view name) {
        static constexpr std::string_view kPlug[] = {"PlugInstall", "PlugUpdate", "PlugList", "PlugRestore", "PlugLoad", "PlugReload", "PlugUnload", "Calc", "Generate", "Undotree", "Hex", "Scratch", "Clipboard"};
        if (std::ranges::find(kPlug, name) != std::end(kPlug)) return true;
        return script_has_command(name);
    };
    vim_->word_mate = [this](u64 at, u64* to) { return pane_ && pane_->doc && pane_->doc->syntax.active() && pane_->doc->syntax.structure().word_mate(at, to); };
    vim_->word_block = [this](u64 at, u32 count, u64* open, u64* open_end, u64* close, u64* close_end) {
        if (!pane_ || !pane_->doc || !pane_->doc->syntax.active()) return false;
        const SyntaxWords* w = pane_->doc->syntax.structure().word_block(at, count);
        if (!w) return false;
        *open = w->open, *open_end = w->open_end, *close = w->close, *close_end = w->close_end;
        return true;
    };
    vim_->scopes = [this](std::vector<Vim::Scope>* out) {
        if (!pane_ || !pane_->doc || !pane_->doc->syntax.active()) return;
        for (const SyntaxScope& s : pane_->doc->syntax.structure().scopes) out->push_back({s.start, s.end, s.name_at, s.kind});
    };
    vim_->statements = [this](u64 at, std::vector<CodeStatements>* out) {
        std::vector<SyntaxStatements> blocks;
        if (!pane_ || !pane_->doc || !pane_->doc->syntax.active() || !pane_->doc->syntax.ask_statements(pane_->doc->ed.buf, at, &blocks)) return false;
        for (const SyntaxStatements& b : blocks) {
            CodeStatements& c = out->emplace_back();
            for (const SyntaxStatements::Item& i : b.items) c.items.push_back({i.start, i.end, i.fixed});
        }
        return true;
    };
    vim_->code_around = [this](u64 at, u64* lo, u64* hi) { return code_around(at, lo, hi); };
    vim_->prose_enter = [this](Editor& ed, u64* from) { return note_live().enter(ed, from); };
    vim_->folds = [this](std::vector<std::pair<u64, u64>>* out) {
        if (pane_ && pane_->doc) fold_lines(*pane_->doc, out);
    };
    vim_->nodes_around = [this](u64 lo, u64 hi, std::vector<std::pair<u64, u64>>* out) {
        return pane_ && pane_->doc && pane_->doc->syntax.active() && pane_->doc->syntax.ask_around(pane_->doc->ed.buf, lo, hi, out);
    };
}

// What the rest of App asks of VimFeature (appvim.hpp).
void App::vim_attach() { modal().attach(); }
void App::vim_language() { modal().language(); }
bool App::vim_selection(u64* lo, u64* hi) const { return const_cast<App*>(this)->modal().selection(lo, hi); }
void App::vim_mouse() { modal().mouse(); }
int App::vim_px() const { return const_cast<App*>(this)->modal().px(); }

// A level of indentation in the document in front: a tab, or so many spaces.
std::string App::indent_unit() {
    const u32 step = indent_step();  // (first: it may guess whether the file has tabs)
    return pane_->doc->indent_tabs ? std::string("\t") : std::string(step, ' ');
}

// gf: the file named under the cursor; "path:line[:col]", as a compiler
// or a log writes it, at that line. A name that is not a whole path is
// looked for beside the file in front first (where a quoted include is
// from), then in the working folder. One that is in neither is said so,
// rather than opened as a new, empty file. (On another machine it cannot
// be looked for here: it is asked for beside the file, and said so there
// if it is not.)
void App::open_named(std::string name) {
    // In a Verilog file list (.f), a word names a path as the list says it
    // ("+incdir+rtl/inc", "-Iinc", "-F sub.f"), from the list's own folder.
    if (const std::string& me = pane_->doc->ed.path; me.ends_with(".f") || me.ends_with("verible.filelist")) {
        const std::string self = full_path(me);
        std::string host, there;
        const bool far = split_remote(self, &host, &there);
        const std::string mine = far ? there : self;
        const std::string path = filelist_path_at(name, mine.substr(0, mine.rfind('/')));
        if (path.empty()) return vim_->say(name + " names no file");
        const std::string full = far ? self.substr(0, self.size() - there.size()) + path : path;
        SDL_PathInfo info;
        if (!far && SDL_GetPathInfo(full.c_str(), &info) && info.type == SDL_PATHTYPE_DIRECTORY) return vim_->say(full + " is a folder");
        if (!far && !SDL_GetPathInfo(full.c_str(), &info)) return vim_->say("No file " + full);
        lsp().remember_place();
        open_path(full.c_str(), true);
        return;
    }
    if (!name.empty() && name[0] == '~' && SDL_getenv("HOME")) name = std::string(SDL_getenv("HOME")) + name.substr(1);
    while (name.size() > 1 && name.back() == ':') name.pop_back();
    u32 at[2] = {0, 0};
    int numbers = 0;
    for (; numbers < 2; ++numbers) {
        const size_t colon = name.rfind(':');
        if (colon == std::string::npos || colon == 0 || colon + 1 == name.size() || name.size() - colon > 9 ||
            !std::all_of(name.begin() + static_cast<std::ptrdiff_t>(colon) + 1, name.end(), [](char c) { return c >= '0' && c <= '9'; }))
            break;
        at[numbers] = static_cast<u32>(std::atoi(name.c_str() + colon + 1));
        name.resize(colon);
    }
    const u32 line = numbers == 2 ? at[1] : at[0], col = numbers == 2 ? at[0] : 0;
    // A folder and the name in it, each on its machine ("ssh://host" and the path there).
    auto join = [&](const std::string& dir) {
        std::string host, there;
        if (!split_remote(dir, &host, &there)) return tidy_path(name[0] == '/' ? name : dir + "/" + name);
        return dir.substr(0, dir.size() - there.size()) + tidy_path(name[0] == '/' ? name : there + "/" + name);
    };
    std::vector<std::string> dirs;
    const std::string here = full_path(pane_->doc->ed.path);  // (a file named from its own folder is "a.frag")
    if (const size_t slash = here.rfind('/'); slash != std::string::npos) dirs.push_back(here.substr(0, slash));
    if (name.empty()) return;
    if (name[0] != '/' || dirs.empty()) {
        const std::string* root = panel_root();
        dirs.push_back(root ? *root : default_workdir());
    }
    std::string path;
    for (const std::string& dir : dirs) {
        const std::string full = join(dir);
        SDL_PathInfo info;
        if (is_remote(full) || (SDL_GetPathInfo(full.c_str(), &info) && info.type == SDL_PATHTYPE_FILE)) {
            path = full;
            break;
        }
    }
    if (path.empty() && !is_remote(dirs.back())) path = path_mapped(name);  // (a path printed somewhere else: a container's, CI's; paths.map)
    if (path.empty()) {
        vim_->say("No file " + name);
        return;
    }
    if (line) {
        go_to_place(path, line, col);
        return;
    }
    lsp().remember_place();
    open_path(path.c_str(), true);
}

// After Vim has had keys: carry out what it asked for, follow the cursor.
void App::vim_after(u32 result) {
    (void)result;
    if (vim_->visual()) clip_primary_note();  // (Linux: what Visual mode selects is PRIMARY)
    if (vim_->mode() != Vim::kInsert && vim_->mode() != Vim::kReplace) lsp().lsp_close(LspFeature::kPopCompletion | LspFeature::kPopSignature);
    pane_->cache_rev = ~0ull;  // (the selection may have changed with the cursor where it was)
    bool scrolled = false;
    auto keep_errors = [&] {  // (what Vim said was wrong, for :messages)
        for (const std::string& e : vim_->take_errors()) keep_message(e, kError);
    };
    keep_errors();
    // A file named on the command line, as a whole path: ~ is the home
    // folder, and a relative one is from the folder worked in.
    auto typed = [this](std::string path) {
        if (path.starts_with('~') && SDL_getenv("HOME")) path = std::string(SDL_getenv("HOME")) + path.substr(1);
        if (path.empty() || script_address(path)) return path;
        if (path[0] != '/' && !is_remote(path)) {
            const std::string* root = panel_root();
            path = (root ? *root : default_workdir()) + "/" + path;
        }
        return plain_path(path);
    };
    for (const VimRequest& q : vim_->take()) {
        switch (q.kind) {
            case VimRequest::kSave: {
                if (q.n == 2) {  // :saveas, no name: asked for
                    save_as();
                    break;
                }
                // (:w!: written over what changed on disk, or a read-only
                // file, without asking; let go of after, whatever the save did.)
                const u64 id = pane_->doc->id;
                if (q.force) pane_->doc->save_over = pane_->doc->save_read_only = true;
                struct Unforce {
                    App& a;
                    u64 id;
                    ~Unforce() {
                        if (Doc* d = a.find_doc(id)) d->save_over = d->save_read_only = false;
                    }
                } unforce{*this, id};
                // (:w NAME; the file's own name, however it is typed, is a
                // plain :w. Another file that is there is written over only
                // with a "!", as in Vim; one on another machine is looked
                // for there, by its saver.)
                if (const std::string path = typed(q.arg); !path.empty() && !(has_file(*pane_->doc) && is_same_file(path, file_of(*pane_->doc)))) {
                    if (pane_->doc->hex) {
                        vim_->say("A hex view is saved to its own file: :w, with no name");
                        break;
                    }
                    if (!q.force && !is_remote(path) && fs_kind(path)) {
                        vim_->say(fs_kind(path) == 2 ? "E17: \"" + q.arg + "\" is a directory" : "E13: File exists (add ! to override)");
                        break;
                    }
                    save_named(path, id, !q.force);
                    break;
                }
                if (pane_->doc->rebase) {  // (:w in the rebase tab: the rebase, as Cmd+S starts it)
                    git().rebase_start();
                    break;
                }
                if (pane_->doc->hunk_tab) {  // (and in a hunk being edited: staged)
                    git().hunk_save();
                    break;
                }
                if (q.then_close) save();  // (:wq: written before the tab goes, formatted or not)
                else save_key();           // (:w: formatted first without waiting, with format.on_save)
                if (q.then_close && (!pane_->doc->ed.modified() || remote().saving(pane_->doc->id) || script_docs().saving(pane_->doc->id) || dired().applying(*pane_->doc))) tab_close(pane_->tab);  // (another machine's: once written)
                else if (q.then_close && (pane_->doc->disk_moved || (!is_remote(pane_->doc->ed.path) && file_read_only(full_path(pane_->doc->ed.path)) && read_only_writable(full_path(pane_->doc->ed.path))))) close_after_ask_ = pane_->doc->id;  // (asked first: closed once saved over what is on disk, or the read-only file written)
                break;
            }
            case VimRequest::kSaveAll:
                save_all();
                if (q.then_close) request_quit();
                break;
            case VimRequest::kClose: tab_close(pane_->tab, q.force, true); break;  // (:q in the last window quits, as in Vim)
            case VimRequest::kQuitAll:
                if (q.force) running_ = false;
                else request_quit();
                break;
            case VimRequest::kOpen: {
                if (q.n == 1) {  // gf
                    if (note_links().follow(pane_->doc->ed.cursor()) || code_notes().follow(pane_->doc->ed.cursor(), false)) break;  // (a link in a note, or in code to one)
                    open_named(q.arg);
                    break;
                }
                // A name that is not a whole path is taken from the working directory.
                const std::string path = typed(q.arg);
                if (script_address(path)) {  // (a document a script provides)
                    (void)open_path(path.c_str());
                    break;
                }
                // A new file is made when it is saved (its folders too, as
                // :w ++p would), but not over a folder.
                if (SDL_PathInfo info; !is_remote(path) && SDL_GetPathInfo(path.c_str(), &info) && info.type == SDL_PATHTYPE_DIRECTORY) {
                    vim_->say(path + " is a folder");
                    break;
                }
                if (!open_path(path.c_str())) break;
                if (SDL_PathInfo info; !is_remote(path) && !SDL_GetPathInfo(path.substr(0, path.rfind('/')).c_str(), &info)) vim_->say("A new file: its folder is made when it is saved");
                break;
            }
            case VimRequest::kReload: {  // :e!, as Vim has it: the file as it is on disk, what was typed in it gone
                Doc& d = *pane_->doc;
                if (!d.given.empty()) (void)script_docs().refresh(d.id, true);  // (a script's document: as the script has it)
                else if (d.ed.path.empty() || d.read_only) vim_->say("E32: No file name");
                else if (is_remote(d.ed.path)) vim_->say("Not read again: " + d.ed.path + " is on another machine");
                else if (SDL_PathInfo info; !SDL_GetPathInfo(d.ed.path.c_str(), &info) || info.type != SDL_PATHTYPE_FILE) vim_->say("No file " + d.ed.path);
                else {
                    d.disk_stamp = static_cast<i64>(info.modify_time);
                    reread(*pane_, d, nullptr);
                }
                break;
            }
            case VimRequest::kTab:
                if (q.arg == "first") tab_show(0);
                else if (q.arg == "last") tab_show(pane_->docs.size() - 1);
                else if (q.n == 0) tab_new();
                else tab_step(static_cast<int>(q.n % static_cast<i64>(pane_->docs.size())));
                break;
            case VimRequest::kDiagnostic: {
                // To the diagnostic after the cursor (or before it), going
                // round at the ends of the file as Neovim's ]d and [d do.
                std::vector<u64> at;
                if (lsp().followed() == pane_->doc)
                    for (const Diagnostic& d : lsp_->diagnostics()) at.push_back(d.start);
                if (at.empty()) {
                    vim_->say("No diagnostics in this file");
                    break;
                }
                std::sort(at.begin(), at.end());
                at.erase(std::unique(at.begin(), at.end()), at.end());
                const u64 cur = pane_->doc->ed.cursor();
                const i64 count = static_cast<i64>(at.size());
                i64 i;
                if (q.arg == "first") i = 0;
                else if (q.arg == "last") i = count - 1;
                else if (q.n > 0) i = (std::upper_bound(at.begin(), at.end(), cur) - at.begin()) + (q.n - 1);
                else i = (std::lower_bound(at.begin(), at.end(), cur) - at.begin()) + q.n;
                vim_->jump(pane_->doc->ed, at[static_cast<size_t>(((i % count) + count) % count)]);
                break;
            }
            case VimRequest::kSplit: {
                // (As Vim's: Ctrl-W v and :vsplit show the same file in the
                // new split, :vnew an empty one.)
                const std::string here = q.n < 2 && q.arg.empty() ? pane_->doc->ed.path : typed(q.arg);
                if (Pane* fresh = split_pane(pane_, q.n % 2 == 0 ? kEdgeRight : kEdgeBottom)) {
                    focus_pane(fresh);
                    add_doc(0);
                    tab_show(0);
                    if (!here.empty()) open_path(here.c_str());
                }
                break;
            }
            case VimRequest::kFocus:
                if (q.n < 4) {
                    focus_towards(static_cast<Edge>(q.n == 0 ? kEdgeLeft : q.n == 1 ? kEdgeRight : q.n == 2 ? kEdgeTop : kEdgeBottom));
                } else {  // the next split, round and round
                    for (size_t i = 0; i < panes_.size(); ++i)
                        if (panes_[i].get() == pane_) {
                            focus_pane(panes_[(i + 1) % panes_.size()].get());
                            break;
                        }
                }
                break;
            case VimRequest::kScroll: {
                const double ch = text_ch();
                pane_->target_y = std::clamp(static_cast<double>(row_of_line(static_cast<u64>(std::max<i64>(q.n, 0)))) * ch, 0.0, std::max(max_scroll_y(), 0.0));
                animating_ = true;
                scrolled = true;
                break;
            }
            case VimRequest::kFind: find_open(q.n == 0 ? kFindNames : kFindText, q.arg); break;
            case VimRequest::kEx:
                if (!qf_ex(q) && !vim_list(q)) script_ex(q);  // :lua, :set, :map, a script's command (applua.cpp)
                break;
            case VimRequest::kAlternate: modal().alternate(q.n); break;
            case VimRequest::kGlobalMark: {  // ('A: the file a capital mark is in, at it)
                u64 buffer = 0, off = 0, line = 0, col = 0;
                std::string path;
                if (q.arg.empty() || !vim_->global_mark(q.arg[0], &buffer, &off, &path, &line, &col)) break;
                if (buffer) {
                    Doc* d = find_doc(buffer);
                    if (!d || d->ed.path.empty()) break;
                    path = full_path(d->ed.path);
                    off = std::min(off, d->ed.buf.size());
                    line = d->ed.buf.line_of(off), col = off - d->ed.buf.line_start(line);
                    if (q.n == 1) {  // ('A: the line's first character that is not a blank)
                        const std::string t = d->ed.buf.text(d->ed.buf.line_start(line), d->ed.line_end(line) - d->ed.buf.line_start(line));
                        col = std::min(t.find_first_not_of(" \t"), t.size());
                    }
                }
                go_to_place(path, static_cast<u32>(line + 1), static_cast<u32>(col + 1));
                break;
            }
            case VimRequest::kShell: modal().shell(q); break;
            case VimRequest::kCmdWindow: modal().cmdwin_open(static_cast<char>(q.n), q.arg); break;
            case VimRequest::kDefinition:  // (asked for, as F12 asks: the jump comes with the answer)
                if (lsp_->ready()) lsp_->definition(pane_->doc->ed.cursor());
                else lsp().goto_definition();  // (which says why there is nobody to ask)
                break;
            case VimRequest::kHover:  // (K: in the Docs tab, the man page named; a second K on the same place, the hover there)
                if (!docs().k() && !lsp().hover_to_docs() && !doc_library().k()) lsp().show_hover(pane_->doc->ed.cursor(), true);
                break;
            case VimRequest::kLink: lsp().lsp_link(pane_->doc->ed.cursor(), q.arg, false); break;
            case VimRequest::kReferences: lsp().lsp_references(); break;
            case VimRequest::kRename: lsp().lsp_rename(); break;
            case VimRequest::kActions: lsp().lsp_actions(); break;
            case VimRequest::kPlaces: lsp().lsp_places(static_cast<Lsp::PlaceKind>(q.n)); break;
            case VimRequest::kOutline: lsp().lsp_outline(); break;
            case VimRequest::kCommand:
                for (const PaletteItem& it : palette_items())
                    if (it.title == q.arg) {
                        palette_run(it.id, RunBy::kKey);  // (a key of its own: g and a letter)
                        break;
                    }
                break;
            case VimRequest::kFold:
                if (q.n == 0) fold_close();
                else if (q.n == 1) fold_open();
                else if (q.n == 2) fold_toggle();
                else if (q.n == 5) fold_make(q.line0, q.line1);
                else if (q.n == 6 || q.n == 7) fold_unmake(q.n == 7);
                else fold_all(q.n == 3);
                break;
            case VimRequest::kFormat: lsp().lsp_format_lines(q.line0, q.line1); break;
            case VimRequest::kChange: git().change_go(q.n); break;
            case VimRequest::kBack: jump_walk(q.n ? q.n : -1); break;  // (<C-o> and <C-i>: the jumps across files, app.cpp)
            default: break;
        }
    }
    keep_errors();  // (and what the application said was wrong in doing what was asked)
    vim_attach();  // (what was asked for may have brought another document to the front)
    const bool jumped = vim_->take_jumped(), marked = vim_->take_marked();
    // (A mark's place is shown with a pulse, and so is where a long motion
    // lands (G, n, %) if that was out of view; a search still being typed is not.)
    refresh_cursor_cache();
    const double row = static_cast<double>(pane_->cur_row) * text_ch();
    const bool unseen = row < pane_->target_y || row + text_ch() > pane_->target_y + view_h();
    if (!scrolled) scroll_to_cursor(jumped);
    if (marked || (jumped && unseen && vim_->mode() != Vim::kCommand)) jump_landed();
    if (script_modes_) script_mode_seen();
    dirty_ = true;
}

// :ls (:buffers, :files), :reg (:display), :marks, :jumps.
bool App::vim_list(const VimRequest& q) {
    const std::string& name = q.name;
    auto is = [&](std::initializer_list<const char*> names) {
        for (const char* x : names)
            if (name == x) return true;
        return false;
    };
    // blit's own, for Vim's command line: :Calc EXPR, :Generate RECIPE, :Undotree, :Hex, :Scratch, :Clipboard.
    if (is({"Calc"})) return scratchpad().open(q.arg), true;
    if (is({"Generate"})) return datagen().open(q.arg), true;
    if (is({"Undotree"})) return undo_tree_show(), true;
    if (is({"Hex"})) return hex_open(q.arg), true;
    if (is({"Scratch"})) return tab_new(), true;
    if (is({"Clipboard"})) return clip_history_show(), true;
    if (is({"ls", "buffers", "files"})) {
        // The split's tabs: % the one in front, # the alternate, + changed, - not to be changed.
        std::vector<std::string> lines;
        const u64 alt = modal().alternate_of(pane_->id);
        for (size_t i = 0; i < pane_->docs.size(); ++i) {
            const Doc& d = *pane_->docs[i];
            char head[32];
            const bool front = &d == pane_->doc, other = alt && alt == d.id;
            std::snprintf(head, sizeof head, "%3zu %c%c%c ", i + 1, front ? '%' : other ? '#' : ' ', front ? 'a' : ' ', d.read_only ? '-' : d.ed.modified() ? '+' : ' ');
            std::string line = head;
            std::string shown = d.ed.path.empty() ? std::string("untitled") : d.ed.path;
            if (const std::string* root = panel_root(); root && shown.size() > root->size() + 1 && shown.starts_with(*root) && shown[root->size()] == '/') shown.erase(0, root->size() + 1);
            line += "\"" + shown + "\"";
            const u64 l = d.ed.buf.line_of(&d == pane_->doc ? d.ed.cursor() : (pane_->places.count(d.id) ? pane_->places.at(d.id).caret.cursor : d.ed.cursor()));
            line.resize(std::max<size_t>(line.size() + 2, 40), ' ');
            line += "line " + std::to_string(l + 1);
            lines.push_back(std::move(line));
        }
        modal().float_box("Buffers", std::move(lines));
        return true;
    }
    if (is({"G", "Git"})) {
        // git with what follows, in a terminal of the terminals' split, in
        // the repository's folder (its editor, for :G commit, is blit).
        const std::string dir = git().folder();
        if (dir.empty()) return notify("Not in a git repository", 1), true;
        if (Pane* dock = dock_show(pane_)) focus_pane(dock);
        term_open(dir, "git " + (q.arg.empty() ? std::string("status") : q.arg), "git " + (q.arg.empty() ? std::string("status") : q.arg));
        return true;
    }
    if (is({"b", "bu", "buf", "buffer", "sb", "sbuffer"})) {
        // :b N, the tab :ls numbers N; :b NAME, the one tab whose path has
        // NAME in it (the end of its name before the rest of its path).
        const std::string& a = q.arg;
        Doc* to = nullptr;
        if (std::all_of(a.begin(), a.end(), [](char c) { return std::isdigit(static_cast<u8>(c)); })) {
            const size_t n = std::strtoul(a.c_str(), nullptr, 10);
            if (n >= 1 && n <= pane_->docs.size()) to = pane_->docs[n - 1].get();
            else return notify("E86: Buffer " + a + " does not exist", 1), true;
        } else {
            std::vector<Doc*> named, inside;
            for (const std::shared_ptr<Doc>& d : pane_->docs) {
                const std::string shown = d->ed.path.empty() ? d->title : d->ed.path;
                const std::string base = shown.substr(shown.find_last_of('/') + 1);
                if (base == a || base.starts_with(a)) named.push_back(d.get());
                else if (shown.find(a) != std::string::npos) inside.push_back(d.get());
            }
            const std::vector<Doc*>& pick = named.empty() ? inside : named;
            if (pick.size() == 1) to = pick[0];
            else return notify(pick.empty() ? "E94: No matching buffer for " + a : "E93: More than one match for " + a, 1), true;
        }
        if (is({"sb", "sbuffer"}) && !to->ed.path.empty()) {  // (in a new split below, as :split NAME)
            const std::string path = to->ed.path;
            if (Pane* fresh = split_pane(pane_, kEdgeBottom)) {
                focus_pane(fresh);
                add_doc(0);
                tab_show(0);
                open_path(path.c_str());
                return true;
            }
        }
        for (size_t i = 0; i < pane_->docs.size(); ++i)
            if (pane_->docs[i].get() == to) tab_show(i);
        return true;
    }
    if (is({"reg", "registers", "di", "display"})) {
        modal().float_box("Registers", vim_->registers_list(q.arg));
        return true;
    }
    if (is({"marks"})) {
        modal().float_box("Marks", vim_->marks_list(pane_->doc->ed, q.arg));
        return true;
    }
    if (is({"ju", "jumps"})) {
        modal().float_box("Jumps", jump_lines());
        return true;
    }
    if (is({"changes"})) {
        modal().float_box("Changes", vim_->changes_list(pane_->doc->ed));
        return true;
    }
    if (is({"pw", "pwd"})) {  // the folder worked in (relative names are from it)
        const std::string* root = panel_root();
        notify(root ? *root : full_path("."));
        return true;
    }
    if (is({"cd", "chd", "chdir", "lcd", "lch", "lchdir", "tcd", "tch", "tchdir"})) {
        // :cd DIR: that folder worked in, as Open a folder does (a relative
        // one from the folder worked in now; none, home; -, the one before).
        static std::string before;
        const std::string* root = panel_root();
        const std::string now = root ? *root : full_path(".");
        const char* home = std::getenv("HOME");
        std::string to = q.arg;
        if (to.empty() || to == "~") to = home ? home : "";
        else if (to.starts_with("~/") && home) to = home + to.substr(1);
        else if (to == "-") to = before;
        else if (to[0] != '/' && !is_remote(to)) to = now + (now.ends_with("/") ? "" : "/") + to;
        if (!to.empty()) to = plain_path(to);
        while (to.size() > 1 && to.ends_with("/")) to.pop_back();
        SDL_PathInfo info;
        if (to.empty()) return notify(q.arg == "-" ? "E186: No previous directory" : "E472: Command failed", 1), true;
        if (!is_remote(to) && (!SDL_GetPathInfo(to.c_str(), &info) || info.type != SDL_PATHTYPE_DIRECTORY)) return notify("E344: Can't find directory \"" + q.arg + "\"", 1), true;
        before = now;
        project_open(to);
        return true;
    }
    if (is({"te", "ter", "term", "terminal"})) {  // a terminal (with a command, running it), in the terminals' split
        const std::string* root = panel_root();
        if (q.arg.empty()) return term_new(), true;
        if (Pane* dock = dock_show(pane_)) focus_pane(dock);
        term_open(root ? *root : std::string(), q.arg, q.arg);
        return true;
    }
    if (is({"mak", "make"})) {  // the build task; with arguments, make with them in a terminal
        if (q.arg.empty()) return builds().build_run(-1), true;
        const std::string* root = panel_root();
        if (Pane* dock = dock_show(pane_)) focus_pane(dock);
        term_open(root ? *root : std::string(), "make " + q.arg, "make " + q.arg);
        return true;
    }
    if (is({"windo", "wind", "bufdo", "bufd", "tabdo", "tabd"})) {
        // :windo CMD: the command in each split, on the file in front of it;
        // :bufdo (and :tabdo) in each tab of this split. Stopped by an error
        // (but not by a pattern not found), the tabs it changed taken back
        // (all or nothing); left in the last one, as Vim. Done in several
        // files, it is one change to files (appfiletx.cpp).
        if (q.arg.empty()) return notify("E471: Argument required", 1), true;
        const bool splits = name.starts_with("wind");
        std::vector<std::pair<u64, u64>> where;  // (each split's id and the file's)
        if (splits) {
            for (const std::unique_ptr<Pane>& p : panes_)
                if (p->doc && !p->doc->term) where.push_back({p->id, p->doc->id});
        } else {
            for (const std::shared_ptr<Doc>& d : pane_->docs)
                if (!d->term) where.push_back({pane_->id, d->id});
        }
        const std::string cmd = q.arg;
        std::vector<FilesUndo::Open> touched;
        std::string error;
        for (const auto& [pane_id, doc_id] : where) {
            Pane* p = nullptr;
            for (const std::unique_ptr<Pane>& x : panes_)
                if (x->id == pane_id) p = x.get();
            if (!p) continue;
            focus_pane(p);
            bool shown = false;
            for (size_t i = 0; i < pane_->docs.size(); ++i)
                if (pane_->docs[i]->id == doc_id) tab_show(i), shown = true;
            if (!shown || pane_->doc->loading) continue;
            vim_attach();
            vim_->say({});
            if (std::ranges::none_of(touched, [&](const FilesUndo::Open& o) { return o.doc == pane_->doc->id; })) touched.push_back(files_open_before(*pane_->doc));
            vim_->ex(pane_->doc->ed, cmd);
            vim_after(Vim::kHandled);
            const std::string& said = vim_->message();
            if (said.size() > 2 && said[0] == 'E' && std::isdigit(static_cast<u8>(said[1])) && !said.starts_with("E486")) {
                error = said;
                break;
            }
        }
        FilesUndo undo{FileTx{":" + name, 0, {}}, {}, {}};
        for (FilesUndo::Open& o : touched) {
            Doc* d = find_doc(o.doc);
            if (!d || d->ed.save_point() == o.before) continue;
            if (!error.empty()) {
                (void)d->ed.undo_to(o.before);
                continue;
            }
            files_open_after(o, *d);
            undo.open.push_back(std::move(o));
        }
        for (const std::unique_ptr<Pane>& p : panes_) p->cache_rev = ~0ull;
        if (!error.empty()) vim_->say(error + " (nothing changed)");
        if (undo.open.size() > 1) files_keep(std::move(undo));
        return true;
    }
    return false;
}

}  // namespace blit
