// What App keeps of a source file's tools outside the language servers
// (theirs are LspFeature's, applsp.cpp): its language's formatter program
// (format.programs, before a save or by the key), a C or C++ file with no
// compile command said once, and Vim's Ctrl-X keys (the path completion
// they start is the completion list's: LspFeature::complete_path).
#include <algorithm>
#include <condition_variable>
#include <array>
#include <cctype>
#include <cmath>
#include <cstdio>
#include <cstring>
#include <filesystem>
#include <set>
#include <span>
#include <unordered_set>

#include <sys/stat.h>

#include <SDL3/SDL.h>

#include "app.hpp"
#include "appcommands.hpp"
#include "applsp.hpp"
#include "appemb.hpp"
#include "appremote.hpp"
#include "appdiag.hpp"
#include "appdocs.hpp"
#include "appasm.hpp"
#include "appclang.hpp"
#include "appcmake.hpp"
#include "appspell.hpp"
#include "appnotebook.hpp"
#include "appnotes.hpp"
#include "apppytools.hpp"
#include "appupdate.hpp"
#include "apppython.hpp"
#include "apphdl.hpp"
#include "apppins.hpp"
#include "applibrary.hpp"
#include "appreport.hpp"
#include "appfwlibs.hpp"
#include "appnumber.hpp"
#include "strutil.hpp"
#include "render.hpp"
#include "remotewatch.hpp"
#include "watch.hpp"
#include "debugger.hpp"
#include "fwlibs.hpp"
#include "cmakeproj.hpp"
#include "bazel.hpp"
#include "git.hpp"
#include "trust.hpp"
#include "lsp.hpp"
#include "projenv.hpp"
#include "signatures.hpp"
#include "engine.hpp"
#include "install.hpp"
#include "fsio.hpp"
#include "grammars.hpp"
#include "json.hpp"
#include "look.hpp"
#include "missing.hpp"
#include "notecells.hpp"
#include "remote.hpp"
#include "textbox.hpp"
#include "utf8.hpp"
#include "vim.hpp"

namespace blit {

// The file in front formatted by its language's program (format.programs):
// its text on the program's input, the program's output in its place as one
// undo step, only what changed replaced (the cursor and marks stay put).
// False if its language has no program. Waited for here: a save that is
// not asked for by a key (one before a build, saving all as blit quits),
// whose file must be written when it returns, waits 2 s at most and is
// written unformatted after that (Cmd+S and :w do not wait: format_soon).
bool App::format_with_program() {
    Doc& d = *pane_->doc;
    EngineSpec spec;
    if (!format_program_spec(d, &spec)) return false;
    const std::string program = spec.argv[0], host = spec.host;
    spec.timeout_ms = spec.timeout_ms ? std::min(spec.timeout_ms, 2'000u) : 2'000u;
    EngineSaid said = engine_say(std::move(spec), {});
    if (said.exit.timed_out) return notify(program + " took too long to format it: saved unformatted", 1), true;
    format_program_take(d, said.exit, std::move(said.out), said.err, program, host);
    return true;
}

// The program for the document's language and how it is run (false: it
// has none, or is in a folder of notes that may not run anything), its text
// on its input: on its machine, from its folder.
bool App::format_program_spec(const Doc& d, EngineSpec* spec, const LspCell* cell) {
    if (!d.ed.path.empty() && !notes().may_run(full_path(d.ed.path))) return false;
    const std::string lang = cell ? cell->language : file_language();
    const auto it = cfg_.format_programs.find(lang);
    // (VHDL with none set: VSG's fixes where it is installed here, on a copy
    // of the text, as vsg changes a file in place; what it cannot fix is
    // left, and is no failure)
    std::vector<std::string> vsg;
    if ((it == cfg_.format_programs.end() || it->second.empty()) && lang == "vhdl" && !is_remote(full_path(d.ed.path)) && !Lsp::find_program("vsg").empty())
        vsg = {"sh", "-c", "d=$(mktemp -d) && cat > \"$d/f.vhd\" && { vsg -f \"$d/f.vhd\" --fix >/dev/null 2>&1; cat \"$d/f.vhd\"; rm -rf \"$d\"; }"};
    if (vsg.empty() && (it == cfg_.format_programs.end() || it->second.empty())) return false;
    const std::vector<std::string>& program = vsg.empty() ? it->second : vsg;
    std::string host, there;
    const std::string full = full_path(d.ed.path);
    const bool remote = split_remote(full, &host, &there);
    // (A cell's code as a file of its language beside the note: a program may go by the name.)
    const std::string file = (remote ? there : full) + (cell ? "." + Syntax::file_ending(lang, cfg_.grammars) : std::string());
    std::vector<std::string> argv;
    for (std::string w : program) {
        for (size_t at = w.find("{file}"); at != std::string::npos; at = w.find("{file}", at + file.size())) w.replace(at, 6, file);
        argv.push_back(std::move(w));
    }
    spec->host = host;
    spec->argv = std::move(argv);
    spec->cwd = file.empty() ? std::string() : parent_of(file);
    spec->input = d.ed.buf.text(0, d.ed.buf.size());
    if (cell) spec->input = cell_code_held(spec->input, *cell);
    spec->timeout_ms = 10'000;
    return true;
}

// What the program gave back, put in (or why not, said).
void App::format_program_take(Doc& d, const EngineExit& ex, std::string out, const std::string& err, const std::string& program, const std::string& host, const LspCell* cell) {
    if (!ex.started || ex.code == 127) return notify(!ex.error.empty() ? ex.error : not_installed(program, host), 1);
    if (ex.timed_out) return notify(program + " took too long to format it", 1);
    if (ex.code != 0) {
        std::string why = err.empty() ? out : err;
        while (!why.empty() && why.back() == '\n') why.pop_back();
        if (const size_t nl = why.rfind('\n'); nl != std::string::npos) why = why.substr(nl + 1);
        return notify(program + " could not format it" + (why.empty() ? std::string() : ": " + why), 2);
    }
    // (lines came a line at a time: the file's last newline as it was)
    const std::string was = d.ed.buf.text(0, d.ed.buf.size());
    if (cell) {
        CellChange change;
        if (!cell_code_unheld(was, *cell, &out)) return notify(program + " lost a line that includes another block: left as it was", 1);
        if (!cell_replaced(was, *cell, out, &change)) return;
        out = was;
        out.replace(change.from, change.to - change.from, change.text);
    } else if (!was.ends_with('\n') && out.ends_with('\n')) {
        out.pop_back();
    }
    if (out == was) return;
    if (format_changed_ && format_only_changed(d, out)) return;
    size_t pre = 0;
    while (pre < out.size() && pre < was.size() && out[pre] == was[pre]) ++pre;
    size_t post = 0;
    while (post < out.size() - pre && post < was.size() - pre && out[out.size() - 1 - post] == was[was.size() - 1 - post]) ++post;
    d.ed.replace(pre, was.size() - post, std::string_view(out).substr(pre, out.size() - pre - post));
    dirty_ = true;
}

// The file in front formatted by its program off the main thread, the
// window going on meanwhile (the status bar says "formatting…"), and then
// saved if asked (Cmd+S, :w, with format.on_save). Typed into meanwhile,
// the program's text is of a text that is no longer there: the file is
// saved as it is now, unformatted. Asked again meanwhile for what the one
// on its way does not do (the changed lines only, or all of them; another
// text), that is done after it, and the file saved after the last. False
// if its language has no program.
bool App::format_soon(bool then_save, bool changed_only) {
    Doc& d = *pane_->doc;
    FormatAsk ask{changed_only, -1};
    // (In a note's cell, asked for by itself: that cell. A save formats the note, not its cells.)
    if (const LspCell* c = then_save ? nullptr : front_cell()) ask.cell = static_cast<int>(c - doc_cells(d).data());
    const auto it = formatting_.find(d.id);
    if (it == formatting_.end()) {
        if (!format_start(d, ask)) return false;
        if (then_save) formatting_[d.id].save_asked(d);
        return true;
    }
    EngineSpec spec;
    if (!format_program_spec(d, &spec, ask.cell < 0 ? nullptr : &doc_cells(d)[static_cast<size_t>(ask.cell)])) return false;
    Formatting& f = it->second;
    if (then_save) f.save_asked(d);
    const auto covers = [&](const FormatAsk& a) { return a == ask || (a.cell < 0 && !a.changed_only); };
    if (!(covers(f.now) && f.rev == d.ed.revision()) && std::ranges::none_of(f.next, covers)) f.next.push_back(ask);
    return true;
}

// The program for `ask` started on the document as it is now (false: none);
// its text taken when it ends, then what was asked for since, then the save.
bool App::format_start(Doc& d, const FormatAsk& ask) {
    std::optional<LspCell> cell;
    if (ask.cell >= 0) {
        const std::vector<LspCell>& cells = doc_cells(d);
        if (static_cast<size_t>(ask.cell) >= cells.size()) return false;
        cell = cells[static_cast<size_t>(ask.cell)];
    }
    EngineSpec spec;
    if (!format_program_spec(d, &spec, cell ? &*cell : nullptr)) return false;
    const u64 id = d.id, rev = d.ed.revision();
    Formatting& f = formatting_[id];
    f.now = ask, f.rev = rev;
    ++remote_gen_;  // (the status bar says "formatting…")
    dirty_ = true;
    const std::string program = spec.argv[0], host = spec.host;
    const bool changed_only = ask.changed_only;
    auto out = std::make_shared<std::string>(), err = std::make_shared<std::string>();
    auto self = std::make_shared<std::shared_ptr<Engine>>();
    *self = Engine::run(
        std::move(spec), [out, err](std::string_view line, Engine::Stream st) { (st == Engine::kErr ? *err : *out).append(line).push_back('\n'); },
        // (Through the handle: it holds itself, and may end once the App has gone.)
        [this, handle = main_.handle(), out, err, self, id, rev, changed_only, program, host, cell](const EngineExit& x) {
            handle.post([this, out, err, self, id, rev, changed_only, program, host, cell, x] {
                std::erase(host_runs_, *self);
                self->reset();  // (it held itself, through this)
                ++remote_gen_;
                dirty_ = true;
                Pane* where = nullptr;
                size_t at = 0;
                Doc* doc = find_doc(id, &where, &at);
                if (!doc || !where) return void(formatting_.erase(id));
                // (The document in front of its split for now, as a
                // save takes the one in front: the view as it was after.)
                Pane* const focused = pane_;
                Doc* const front = where->doc;
                pane_ = where, where->doc = doc;
                const bool same = doc->ed.revision() == rev;
                if (same) {
                    format_changed_ = changed_only;
                    format_program_take(*doc, x, std::move(*out), *err, program, host, cell ? &*cell : nullptr);
                    format_changed_ = false;
                }
                bool more = false;
                for (Formatting& now = formatting_[id]; !more && !now.next.empty();) {
                    const FormatAsk next = now.next.front();
                    now.next.erase(now.next.begin());
                    more = format_start(*doc, next);
                }
                if (!more) {
                    const Formatting asked = formatting_[id];
                    const bool save_after = asked.save;
                    formatting_.erase(id);
                    if (save_after && !same) notify("Changed while " + program + " formatted it: saved unformatted", 1);
                    if (save_after) {
                        format_saving_ = true;  // (formatted already: not again)
                        doc->save_over = asked.over, doc->save_read_only = asked.read_only;
                        save();
                        if (Doc* const now = find_doc(id)) now->save_over = now->save_read_only = false;
                        format_saving_ = false;
                    }
                }
                if (std::ranges::any_of(panes_, [&](const std::unique_ptr<Pane>& p) { return p.get() == where; }) && where->doc == doc) where->doc = front;
                if (std::ranges::any_of(panes_, [&](const std::unique_ptr<Pane>& p) { return p.get() == focused; })) pane_ = focused;
            });
        });
    host_runs_.push_back(*self);
    return true;
}

bool App::formatting(u64 doc) const { return formatting_.contains(doc); }

// Cmd+S, :w: the file in front saved, formatted first by its program
// (format.on_save) without the window waiting for it.
void App::save_key() {
    if ((cfg_.format_on_save || cfg_.lsp_format_on_save) && !pane_->doc->ed.path.empty() && !pane_->doc->read_only && pane_->doc->title.empty() &&
        format_soon(true, cfg_.format_changed_lines))
        return;
    save();
}

// The indentation a server is to format the file in front with (its
// tabSize and insertSpaces): the file's own, as the status bar has it (a
// level's width, not how wide a tab is drawn), and tabs or spaces as it
// is indented.
std::pair<u32, bool> App::format_indent() {
    Doc& d = *pane_->doc;
    const u32 step = indent_step();
    bool tabs = d.indent_tabs;
    if (!d.indent_chosen && d.indent_rev == ~0ull) d.ed.guess_indent(&tabs);  // (the width from the settings: tabs or spaces as the text has them)
    return {tabs ? std::max<u32>(1, d.ed.tab_width) : step, !tabs};
}

// "Format the changed lines": the whole file formatted (by its language's
// program, else its server), and only what touches the lines changed since
// the last commit taken. A file with no committed version is all new.
void App::format_changed() {
    if (format_soon(false, true)) return;  // (its language's program, off the main thread)
    format_changed_ = true;
    lsp().lsp_format_lines(~0ull, ~0ull);
    if (!lsp().format_pending()) format_changed_ = false;
}

bool App::format_only_changed(Doc& d, const std::string& formatted) {
    format_changed_ = false;
    if (!d.hunks_base) return false;
    const std::string was = d.ed.buf.text(0, d.ed.buf.size());
    const std::vector<LineEdit> edits = changed_line_edits(*d.hunks_base, was, formatted);
    if (!edits.empty()) line_edits_make(d, edits);
    return true;
}

// A formatter's edits of whole lines (from the first to the last) made as
// one step that undo takes back, the cursor staying where it was.
void App::line_edits_make(Doc& d, const std::vector<LineEdit>& edits) {
    Editor& ed = d.ed;
    u64 cur = ed.cursor();
    ed.begin_group();
    for (auto x = edits.rbegin(); x != edits.rend(); ++x) {  // (from the end: each edit's place stays as it was)
        ed.replace(x->start, x->end, x->text);
        if (x->end <= cur) cur = cur + x->text.size() - (x->end - x->start);
        else if (x->start < cur) cur = x->start + std::min<u64>(x->text.size(), cur - x->start);
    }
    ed.end_group();
    ed.move_to(std::min(cur, ed.buf.size()), false);
    for (const std::unique_ptr<Pane>& p : panes_) p->cache_rev = ~0ull;
    if (cfg_.modal) vim_attach();
    dirty_ = true;
}

// A C or C++ source clangd has: whether a compile_commands.json it would
// find has its command, looked at on a thread; said once if not (a file
// missing from one, once for that file; none there, once for the project),
// since clangd then guesses its flags and its errors may not be the
// build's. A header is left alone: clangd takes one's from a source.
int compile_command_known(const std::string& file, const std::string& root, std::string* db);

struct App::CdbUi {
    std::set<std::string> asked, projects;
    u64 gen = 0;  // (one more as a database appears: what was found before it is no longer so)
    // (Looked at one after another: many files opened at once, a session's, want the same database read once.)
    struct Look {
        std::string path, root, project;
    };
    std::vector<Look> next;
    bool looking = false;
};

void App::cdb_check(const std::string& path) {
    if (sig_header(path)) return;
    if (!cdb_) cdb_ = std::make_shared<CdbUi>();
    if (!cdb_->asked.insert(path).second) return;
    // (A file opened alone: its project is the folder above it that has a
    // database, as clangd looks for one, else its repository's.)
    std::string root = panel_root() ? *panel_root() : std::string();
    const std::string project = root;  // (none: the file opened alone, its flags looked for up to /)
    if (root.empty()) {
        std::string repo;
        int up = 0;
        for (std::string dir = parent_of(path); !dir.empty() && up < 8; dir = parent_of(dir), ++up) {
            if (fs_kind(dir + "/compile_commands.json") == 1 || fs_kind(dir + "/build/compile_commands.json") == 1) {
                root = dir;
                break;
            }
            if (repo.empty() && (fs_kind(dir + "/.git") != 0 || fs_kind(dir + "/.jj") != 0)) repo = dir;
            if (parent_of(dir) == dir) break;
        }
        if (root.empty()) root = repo.empty() ? parent_of(path) : repo;
    }
    cdb_->next.push_back({path, root, project});
    cdb_next();
}

// The next file waiting to be looked at, if none is.
void App::cdb_next() {
    CdbUi& waiting = *cdb_;
    if (waiting.looking || waiting.next.empty()) return;
    const CdbUi::Look look = std::move(waiting.next.front());
    waiting.next.erase(waiting.next.begin());
    waiting.looking = true;
    cpp_job([path = look.path, root = look.root, project = look.project, gen = waiting.gen](const std::stop_token&) -> std::function<void(App&)> {
        const auto nothing = [](App& app) {
            app.cdb_->looking = false;
            app.cdb_next();
        };
        std::string db;
        const int known = compile_command_known(path, root, &db);
        if (known == 1) return nothing;
        if (known < 0 && bazel_workspace(root) && !folder_held_back(root)) return nothing;  // (made of what Bazel says; it says so if it cannot: appbazel.cpp)
        // (clangd has its flags another way: a compile_flags.txt, or a
        // .clangd that names where its database is, as blit's own templates
        // write, beside the file or in a folder above it in the project.)
        for (std::string dir = parent_of(path); !dir.empty(); dir = parent_of(dir)) {
            if (fs_kind(dir + "/compile_flags.txt") == 1) return nothing;
            std::string conf, why;
            if (fs_kind(dir + "/.clangd") == 1 && fs_read_whole(dir + "/.clangd", &conf, &why, 1u << 20, {}) && conf.find("CompilationDatabase") != std::string::npos) return nothing;
            if (dir == project || parent_of(dir) == dir) break;  // (up to the project's folder; a file outside it, or alone, up to /)
        }
        const std::string name = path.substr(path.rfind('/') + 1);
        std::string said = known == 0 ? "No compile command for " + name + " in " + db + ": clangd guesses its flags"
                                      : "No compile_commands.json for " + name + " (nor in a build folder): clangd guesses its flags";
        // (A Makefile's project: the Build tab's task that writes one.)
        if (known < 0)
            for (const char* mk : {"/Makefile", "/makefile", "/GNUmakefile"})
                if (fs_kind(root + mk) == 1) {
                    said += " (the Build tab's compile_commands.json task writes one)";
                    break;
                }
        return [nothing, none = known < 0, root, gen, said = std::move(said)](App& app) {
            nothing(app);
            CdbUi& ui = *app.cdb_;
            if (none && (gen != ui.gen || !ui.projects.insert(root).second)) return;  // (once for a project)
            app.notify(said, 1);
        };
    });
}

// A compilation database that has appeared (a build wrote one): the
// messages that said a file had none are taken away (they are not true
// now), and each file is asked about again as it is opened.
void App::cdb_forget() {
    unnotify_starting("No compile_commands.json for ");
    unnotify_starting("No compile command for ");
    if (!cdb_) return;
    ++cdb_->gen;
    cdb_->asked.clear();
    cdb_->projects.clear();
}

// Ctrl-X in Vim's Insert mode, then what to complete: Ctrl-F a path,
// Ctrl-N or Ctrl-P the words (as the list has them). Any other key goes
// on as typed.
bool App::ctrl_x_key(const SDL_KeyboardEvent& k) {
    if (!cfg_.modal || vim_->mode() != Vim::kInsert) return ctrl_x_ = false;
    if (k.key == SDLK_LCTRL || k.key == SDLK_RCTRL || k.key == SDLK_LSHIFT || k.key == SDLK_RSHIFT || k.key == SDLK_LALT || k.key == SDLK_RALT || k.key == SDLK_LGUI ||
        k.key == SDLK_RGUI)
        return false;
    const bool ctrl = (k.mod & SDL_KMOD_CTRL) && !(k.mod & (SDL_KMOD_ALT | SDL_KMOD_GUI | SDL_KMOD_SHIFT));
    if (std::exchange(ctrl_x_, false)) {
        if (ctrl && k.key == SDLK_F) return lsp().complete_path(), true;
        if (ctrl && (k.key == SDLK_N || k.key == SDLK_P)) return lsp().request_completion(0), true;
        return false;
    }
    if (ctrl && k.key == SDLK_X && !pane_->doc->read_only) {
        ctrl_x_ = true;
        notify("-- ^X mode (^F a path, ^N the words)");
        return true;
    }
    return false;
}

BLIT_COMMANDS(Source, 690) {
    cmds.own("Format the lines changed since the last commit", {}, [this] { format_changed(); });
    cmds.own("Install the grammar for this file's language", {}, [this] { grammar_install(); });
    cmds.own("Highlight this large file anyway", {}, [this] { syntax_force(); });
}

}  // namespace blit
