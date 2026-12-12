// What blit shows of the MATLAB it keeps running (appmatlab.cpp), its
// workspace kept between them:
//   - the command window: a tab of what was sent and what came back, drawn
//     as the Tcl console is, the line typed on at the bottom after MATLAB's
//     prompt (>> , or K>> when its debugger has stopped). Enter runs the
//     line; Up and Down go through the lines typed before that start with
//     what is typed (MATLAB's own way), kept in blit's cache between
//     sessions; Ctrl+C interrupts what runs (SIGINT: MATLAB stays). At K>>
//     dbstep, dbcont, dbquit, dbup and dbdown are MATLAB's own, and every
//     other line runs in the frame the debugger is in;
//   - the workspace's variables in a table tab (name, size, class, and the
//     smallest, largest and mean of numbers), listed again after each
//     command or section; Enter opens one (as a MAT-file of it: a matrix's
//     rows and columns, a struct's fields and a cell's cells to go into,
//     an N-D array's slice, asked for; strings, tables and datetimes as
//     what blit's MAT-file view reads);
//   - the path (addpath, rmpath, saved in the project's startup.m), and
//     the project's functions that shadow MATLAB's (which -all);
//   - stopping on errors, warnings, NaN or Inf (dbstop if ...);
//   - which MATLAB (a release, pinned for the project);
//   - figures: panned and zoomed in the Plots tab, drawn again by MATLAB at
//     the new limits; exported at a size and resolution (print);
//   - a script published (HTML, PDF) and a live script imported as one;
//   - a system's step, Bode and pole-zero plots, a filter's response or a
//     signal's spectrum, drawn by MATLAB into the Plots tab;
//   - a failed test's values compared (matlabsession.hpp's matlab_test_diff).
#include <SDL3/SDL.h>

#include <algorithm>

#include "app.hpp"
#include "archive.hpp"
#include "fsio.hpp"
#include "grid.hpp"
#include "highlight.hpp"
#include "json.hpp"
#include "keymods.hpp"
#include "matlab.hpp"
#include "matfile.hpp"
#include "matlabsession.hpp"
#include "matlabui.hpp"
#include "remote.hpp"
#include "mlx.hpp"
#include "table.hpp"
#include "vim.hpp"

namespace blit {

namespace {

constexpr size_t kMostLines = 20000, kMostHistory = 1000;

std::string history_file() { return cache_dir() + "/matlab/history"; }

// A CSV field: quoted when it has to be.
std::string csv_field(std::string_view s) {
    if (s.find_first_of(",\"\n\r") == std::string_view::npos) return std::string(s);
    std::string out = "\"";
    for (const char c : s) out += c == '"' ? std::string("\"\"") : std::string(1, c);
    return out + "\"";
}

std::string trimmed_line(std::string s) {
    while (!s.empty() && (s.back() == '\n' || s.back() == '\r' || s.back() == ' ' || s.back() == '\t')) s.pop_back();
    const size_t a = s.find_first_not_of(" \t");
    return a == std::string::npos ? std::string() : s.substr(a);
}

// A table shared with what it came from (a MAT-file's variable, opened).
class SharedSource final : public TableSource {
public:
    explicit SharedSource(std::shared_ptr<TableSource> s) : s_(std::move(s)) {}
    const std::vector<TableColumn>& columns() const override { return s_->columns(); }
    u64 rows() const override { return s_->rows(); }
    void row(u64 r, std::vector<std::string>& out) const override { s_->row(r, out); }
    std::string cell(u64 r, u32 c) const override { return s_->cell(r, c); }
    std::shared_ptr<TableSource> open_row(u64 r, std::string* where) const override { return s_->open_row(r, where); }

private:
    std::shared_ptr<TableSource> s_;
};

}  // namespace

// The lines typed before (this blit's, or another's): read once.
void App::matlab_read_history(MatlabUi& u) {
    if (u.history_read) return;
    u.history_read = true;
    std::string text;
    if (fs_read(history_file(), &text, 4u << 20))
        for (size_t at = 0; at < text.size();) {
            size_t nl = text.find('\n', at);
            if (nl == std::string::npos) nl = text.size();
            if (nl > at) u.history.push_back(text.substr(at, nl - at));
            at = nl + 1;
        }
    u.hist = u.history.size();
}

// ---------------------------------------------------------------- the command window

bool App::matlab_console_doc(const Doc& d) const { return matlabui_ && matlabui_->doc && d.id == matlabui_->doc; }

// Its tab: in the terminals' split (made, or brought back), unless moved
// elsewhere, with the keyboard; MATLAB started if it is not running.
void App::matlab_console() {
    MatlabUi& u = matlab_ui();
    matlab_read_history(u);
    Pane* const from = pane_;
    Pane* where = nullptr;
    size_t at = 0;
    Doc* d = u.doc ? find_doc(u.doc, &where, &at) : nullptr;
    if (!d) {
        Pane* const dock = dock_show(from);
        where = dock ? dock : from;
        pane_ = where;
        at = where->docs.size();
        d = add_doc(at);
        d->read_only = true;
        d->no_numbers = true;
        u.doc = d->id;
        pane_ = from;
        const std::string program = matlab_program();
        std::string host, there;
        if (split_remote(build_root(), &host, &there)) {  // (the project's machine's MATLAB, through blit's agent there)
            u.lines.push_back({"MATLAB on " + host + (u.ready ? "" : std::string(MatlabUi::kStartingNote)), 4, {}});
        } else if (program.empty()) {
            u.lines.push_back({"No MATLAB on this machine (blit looks on the PATH, in /Applications, /usr/local/MATLAB, /opt/MATLAB and ~/MATLAB)", 2, {}});
        } else {
            const std::string root = program.substr(0, program.size() - 11);
            std::string name = root.substr(root.find_last_of('/') + 1);  // ("MATLAB_R2026b.app" on a Mac: R2026b)
            if (name.starts_with("MATLAB_")) name.erase(0, 7);
            if (name.ends_with(".app")) name.resize(name.size() - 4);
            u.lines.push_back({"MATLAB " + name + ", in " + root + (u.ready ? "" : std::string(MatlabUi::kStartingNote)), 4, {}});
        }
    }
    d->title = "MATLAB";
    pane_ = where;
    tab_show(at);
    pane_ = from;
    place_panes(px_w_, px_h_);
    focus_pane(where);
    panel_focus(false);
    u.typing = true;
    matlab_console_fill(true);
    // (Started now, if it is not running: it is ready sooner.)
    if (!u.interactive && u.waiting.empty() && u.running.empty() && (!matlab_program().empty() || is_remote(build_root()))) matlab_eval("", {});
    dirty_ = true;
}

// The tab's text made again: its lines, then the prompt and the line typed on.
void App::matlab_console_fill(bool to_input) {
    if (!matlabui_) return;
    MatlabUi& u = *matlabui_;
    if (u.lines.size() > kMostLines) u.lines.erase(u.lines.begin(), u.lines.end() - static_cast<std::ptrdiff_t>(kMostLines));
    Doc* d = u.doc ? find_doc(u.doc) : nullptr;
    if (!d) return;
    const bool on_line = d->ed.buf.line_of(d->ed.cursor()) + 1 >= d->ed.buf.line_count();
    std::string text;
    std::vector<u32> off;
    std::vector<u8> style;
    auto add = [&](std::string_view s, u8 st) {
        off.push_back(static_cast<u32>(text.size()));
        style.push_back(st);
        text += s;
    };
    for (const MatlabUi::Said& s : u.lines) {
        add(s.text, s.style);
        add("\n", 0);
    }
    const std::string prompt = u.debugging ? "K>> " : ">> ";
    add(prompt, 3);
    add(u.input, 0);
    d->style_bits[2] = kInkDiagnostic << kCellInkShift;
    debug_tab_fill(*d, std::move(text), std::move(off), std::move(style), to_input || on_line ? static_cast<i64>(u.lines.size()) : -1, prompt.size() + u.cur);
}

// The line typed on, again, alone.
void App::matlab_console_line() {
    MatlabUi& u = matlab_ui();
    Pane* where = nullptr;
    Doc* d = u.doc ? find_doc(u.doc, &where) : nullptr;
    if (!d) return;
    Editor& ed = d->ed;
    const size_t prompt = u.debugging ? 4 : 3;
    if (ed.buf.line_count() != u.lines.size() + 1) return matlab_console_fill(true);
    const u64 start = ed.buf.line_start(ed.buf.line_count() - 1) + prompt;
    if (start > ed.buf.size()) return matlab_console_fill(true);
    ed.replace(start, ed.buf.size(), u.input);
    ed.mark_saved();
    if (d->marks) d->marks->end = ed.buf.size();
    ed.move_to(start + u.cur, false);
    if (where && where->doc == d) {
        Pane* const keep = pane_;
        pane_ = where;
        scroll_to_cursor();
        pane_ = keep;
    }
    dirty_ = true;
}

// (Its prompt changed: >> or K>>.)
void App::matlab_console_state() {
    if (matlabui_ && matlabui_->doc) matlab_console_fill(false);
}

void App::matlab_console_said(const std::string& text, u8 style, const std::string& link) {
    MatlabUi& u = matlab_ui();
    if (!u.doc) return;
    std::string_view t = text;
    if (t.ends_with('\n')) t.remove_suffix(1);
    for (size_t at = 0; at <= t.size();) {
        const size_t nl = std::min(t.find('\n', at), t.size());
        u.lines.push_back({std::string(t.substr(at, nl - at)), style, link});
        at = nl + 1;
    }
    matlab_console_fill(false);
}

// A line run in MATLAB, shown after the prompt (unless not `shown`: blit's
// own, a viewer's code is shown); at K>> a debugger's command as it is.
void App::matlab_command(const std::string& line, bool shown, std::function<void(int status)> ended) {
    MatlabUi& u = matlab_ui();
    const std::string code = trimmed_line(line);
    if (shown) {
        std::string first = code.substr(0, code.find('\n'));
        if (first.size() < code.size()) first += " \xE2\x80\xA6";  // (several lines: the first, and an ellipsis)
        u.lines.push_back({(u.debugging ? "K>> " : ">> ") + first, 3, {}});
        matlab_console_fill(true);
    }
    if (code.empty()) return;
    if (code == "clc") {
        u.lines.clear();
        return matlab_console_fill(true);
    }
    if (code == "exit" || code == "quit") {
        matlab_stop();
        u.lines.push_back({"MATLAB ended (the next command starts another)", 4, {}});
        return matlab_console_fill(true);
    }
    auto each = [this, ended = std::move(ended)](const MatlabSaid& e) {
        MatlabUi& m = matlab_ui();
        switch (e.kind) {
            case MatlabSaid::kText: matlab_console_said(e.text, 0); break;
            case MatlabSaid::kError: matlab_console_said(e.text, 2); break;
            case MatlabSaid::kFigure: {
                std::string title;
                fs_read(e.text.substr(0, e.text.size() - 4) + ".title", &title);
                matlab_console_said("(" + (title.empty() ? std::string("a figure") : title) + ": in the Plots tab)", 4, e.text);
                break;
            }
            case MatlabSaid::kEnd:
                if (e.status == 130) matlab_console_said("Interrupted", 2);
                m.vars_due = true;
                if (ended) ended(e.status);
                break;
            default: break;
        }
    };
    if (u.debugging && matlab_debug_command(code)) matlab_raw(code, each);
    else matlab_eval(code, each);
}

// A line entered in the command window: kept in its history (the file's,
// for the next blit too), then run.
void App::matlab_console_enter(const std::string& typed) {
    MatlabUi& u = matlab_ui();
    matlab_read_history(u);
    if (const std::string t = trimmed_line(typed); !t.empty()) {
        if (u.history.empty() || u.history.back() != t) {
            u.history.push_back(t);
            if (u.history.size() > kMostHistory) u.history.erase(u.history.begin());
            std::string all, err;
            for (const std::string& h : u.history)
                if (h.find('\n') == std::string::npos) all += h + "\n";
            if (!fs_mkdirs(cache_dir() + "/matlab", &err) || !fs_write(history_file(), all, &err)) notify("MATLAB's command history is not kept: " + err, 1);
        }
    }
    u.hist = u.history.size();
    matlab_command(typed);
}

// Keys in the command window: on the line typed on, they edit it; Enter on
// a figure's line shows it. The editor's shortcuts and Esc stay the
// editor's; with Vim's keys, Esc leaves the line until i or a comes back.
bool App::matlab_console_key(const SDL_KeyboardEvent& k) {
    if (!pane_->doc || !matlab_console_doc(*pane_->doc)) return false;
    MatlabUi& u = *matlabui_;
    const Editor& ed = pane_->doc->ed;
    const bool primary = k.mod & kPrimaryMod, ctrl = k.mod & SDL_KMOD_CTRL, alt = k.mod & SDL_KMOD_ALT, shift = k.mod & SDL_KMOD_SHIFT;
    if ((k.key >= SDLK_F1 && k.key <= SDLK_F12) || (k.key >= SDLK_F13 && k.key <= SDLK_F24)) return false;
    // Ctrl+C: what runs interrupted (a selection is copied, as anywhere).
    if (ctrl && !alt && !shift && k.key == SDLK_C && !ed.has_selection()) {
        matlab_interrupt();
        return true;
    }
    if (k.key == SDLK_ESCAPE) {
        if (cfg_.modal) u.typing = false;
        return false;
    }
    const u64 line = ed.buf.line_of(ed.cursor());
    const bool on_line = line + 1 >= ed.buf.line_count() && !ed.has_selection();
    if (primary && !alt && !shift && k.key == SDLK_V) {  // pasted on the line, its lines kept (run as one)
        std::string text;
        if (char* c = SDL_GetClipboardText()) {
            text = c;
            SDL_free(c);
        }
        u.typing = true;
        u.input.insert(u.cur, text);
        u.cur += text.size();
        u.hist = u.history.size();
        matlab_console_line();
        return true;
    }
    if (primary || ctrl) return false;
    const bool enter = k.key == SDLK_RETURN || k.key == SDLK_KP_ENTER;
    if (enter && !on_line && line < u.lines.size() && !u.lines[line].link.empty()) {
        const std::string link = u.lines[line].link;
        if (link.ends_with(".png")) open_path(link.c_str());
        return true;
    }
    if (cfg_.modal && !u.typing) {
        if (!enter) return false;
        u.typing = true;
        matlab_console_line();
        return true;
    }
    auto back = [&](size_t at) {
        while (at > 0 && (static_cast<u8>(u.input[--at]) & 0xC0) == 0x80) {
        }
        return at;
    };
    auto on = [&](size_t at) {
        if (at < u.input.size()) ++at;
        while (at < u.input.size() && (static_cast<u8>(u.input[at]) & 0xC0) == 0x80) ++at;
        return at;
    };
    auto word = [&](size_t at) {
        while (at > 0 && u.input[at - 1] == ' ') --at;
        while (at > 0 && u.input[at - 1] != ' ') --at;
        return at;
    };
    switch (k.key) {
        case SDLK_RETURN:
        case SDLK_KP_ENTER: {
            const std::string typed = u.input;
            u.input.clear();
            u.cur = 0;
            matlab_console_enter(typed);
            return true;
        }
        case SDLK_UP:
        case SDLK_DOWN: {
            if (shift || !on_line) return false;
            // (Only the lines that start with what was typed before the first Up.)
            if (u.hist >= u.history.size()) u.prefix = u.input;
            if (k.key == SDLK_UP) {
                size_t i = u.hist;
                while (i > 0 && !u.history[i - 1].starts_with(u.prefix)) --i;
                if (i == 0) return true;  // (none earlier: the line stays)
                u.hist = i - 1;
                u.input = u.history[u.hist];
            } else {
                size_t i = u.hist + 1;
                while (i < u.history.size() && !u.history[i].starts_with(u.prefix)) ++i;
                u.hist = std::min(i, u.history.size());
                u.input = u.hist < u.history.size() ? u.history[u.hist] : u.prefix;
            }
            u.cur = u.input.size();
            break;
        }
        case SDLK_LEFT:
        case SDLK_RIGHT:
        case SDLK_HOME:
        case SDLK_END:
            if (shift || !on_line) return false;
            u.cur = k.key == SDLK_HOME ? 0 : k.key == SDLK_END ? u.input.size() : k.key == SDLK_LEFT ? (alt ? word(u.cur) : back(u.cur)) : on(u.cur);
            break;
        case SDLK_BACKSPACE: {
            const size_t from = alt ? word(u.cur) : back(u.cur);
            u.input.erase(from, u.cur - from);
            u.cur = from;
            u.hist = u.history.size();
            break;
        }
        case SDLK_DELETE:
            u.input.erase(u.cur, on(u.cur) - u.cur);
            u.hist = u.history.size();
            break;
        case SDLK_TAB: return true;
        case SDLK_PAGEUP:
        case SDLK_PAGEDOWN: return false;
        default: return !alt || kPrimaryMod == SDL_KMOD_GUI;
    }
    matlab_console_line();
    return true;
}

bool App::matlab_console_text(const char* text) {
    if (!pane_->doc || !matlab_console_doc(*pane_->doc)) return false;
    MatlabUi& u = *matlabui_;
    const std::string_view t = text;
    if (cfg_.modal && !u.typing) {
        if (!(t == "i" || t == "a" || t == "A" || t == "I") || vim_->mode() != Vim::kNormal || vim_->pending() || !vim_->showcmd().empty()) return false;
        u.typing = true;
        if (t == "I") u.cur = 0;
        if (t == "A") u.cur = u.input.size();
        matlab_console_line();
        return true;
    }
    std::string s(t);
    for (char& c : s)
        if (c == '\n' || c == '\r' || c == '\t') c = ' ';
    u.input.insert(u.cur, s);
    u.cur += s.size();
    u.hist = u.history.size();
    matlab_console_line();
    return true;
}

// "Run the lines in MATLAB": those selected, or the cursor's line (the
// cursor then to the next), in the command window, as one command.
void App::matlab_send_lines() {
    Editor& ed = pane_->doc->ed;
    if (pane_->doc->term || matlab_console_doc(*pane_->doc)) return;
    u64 lo = ed.sel_min(), hi = ed.sel_max();
    const bool chosen = cfg_.modal ? vim_selection(&lo, &hi) : ed.has_selection();
    if (!chosen) {
        const u64 line = ed.buf.line_of(ed.cursor());
        lo = ed.buf.line_start(line), hi = ed.line_end(line);
        if (line + 1 < ed.buf.line_count()) {
            ed.move_to(ed.buf.line_start(line + 1), false);
            scroll_to_cursor();
        }
    }
    const std::string code = trimmed_line(ed.buf.text(lo, hi - lo));
    if (code.empty()) return;
    Pane* const keep = pane_;
    matlab_console();
    focus_pane(keep);
    matlab_command(code);
}

std::string App::matlab_console_dump() const {
    if (!matlabui_) return "no command window";
    const MatlabUi& u = *matlabui_;
    std::string out = u.debugging ? "K>>" : ">>";
    for (const MatlabUi::Said& s : u.lines) out += " | " + std::string(s.style == 2 ? "!" : s.style == 4 ? "~" : "") + s.text;
    return out + " | > " + u.input;
}

// It has stopped in its debugger (K>>): where, asked, said, and the file shown at the line.
void App::matlab_stopped() {
    matlab_question("stack", {}, [this](const std::string& json, const std::string&) {
        json::Doc doc;
        if (!doc.parse(json)) return;
        const json::Value frames = doc.root()["frames"];
        const size_t at = static_cast<size_t>(std::max<i64>(1, doc.root()["current"].integer(1))) - 1;
        if (at >= frames.size()) return;
        const json::Value f = frames.at(at);
        MatlabUi& m = matlab_ui();
        m.where = std::string(f["name"].str()) + " (line " + std::to_string(f["line"].integer()) + ")";
        matlab_console_said("Stopped in " + m.where + ": dbstep, dbcont, dbquit; dbup and dbdown choose the frame commands run in", 4,
                            std::string(f["file"].str()) + ":" + std::to_string(f["line"].integer()));
        if (const std::string file = matlab_here(std::string(f["file"].str())); !file.empty() && fs_kind(file) == 1) {
            Pane* const keep = pane_;
            matlab_main_pane();
            go_to_place(file, static_cast<u32>(std::max<i64>(1, f["line"].integer())), 0);
            if (m.doc) {  // (the keyboard back on the command window, where it was)
                Pane* where = nullptr;
                if (find_doc(m.doc, &where) && where == keep) focus_pane(keep);
            }
        }
    });
}

// Where blit's MATLAB opens what it shows (a file the debugger stopped in,
// the workspace): beside the command window, not in its split.
void App::matlab_main_pane() {
    MatlabUi& u = matlab_ui();
    if (!(u.doc && pane_->doc && matlab_console_doc(*pane_->doc)) && pane_ != dock_pane()) return;
    for (const std::unique_ptr<Pane>& p : panes_)
        if (p.get() != dock_pane() && !p->floating) {
            pane_ = p.get();
            return;
        }
}

// ---------------------------------------------------------------- the workspace

void App::matlab_workspace() {
    MatlabUi& u = matlab_ui();
    u.vars_asked = true;
    matlab_question("vars", {}, [this](const std::string& json, const std::string& why) {
        matlab_ui().vars_asked = false;
        if (!why.empty()) return notify("MATLAB's workspace: " + why, 1);
        matlab_workspace_shown(json);
    });
}

void App::matlab_workspace_shown(const std::string& json) {
    MatlabUi& u = matlab_ui();
    json::Doc doc;
    if (!doc.parse(json)) return notify("MATLAB's workspace: not read", 1);
    json::Value rows = doc.root();
    std::string csv = "Name,Size,Class,Min,Max,Mean,Value\n";
    u.sizes.clear();
    size_t n = 0;
    auto each = [&](json::Value r) {
        std::string line;
        for (const char* k : {"name", "size", "class", "min", "max", "mean", "value"}) line += (line.empty() ? "" : ",") + csv_field(r[k].str());
        csv += line + "\n";
        u.sizes[std::string(r["name"].str())] = std::string(r["size"].str());
        ++n;
    };
    if (rows.is_object()) each(rows);  // (jsonencode of one row's cell: the row alone)
    else
        for (const json::Value r : rows) each(r);
    const std::string name = "Workspace (" + std::to_string(n) + ")";
    auto make = [csv = std::move(csv)](std::stop_token stop, std::function<void()>, std::string* why) -> std::unique_ptr<TableSource> {
        return CsvSource::from_bytes(csv, "workspace.csv", stop, {}, why);
    };
    auto enter = [this](const std::string& var) { matlab_value(var); };
    Doc* there = u.vars_doc ? find_doc(u.vars_doc) : nullptr;
    if (there && there->table) return void(table_open_source(name, std::move(make), std::move(enter), there->id));
    Pane* const keep = pane_;
    matlab_main_pane();
    table_open_source(name, std::move(make), std::move(enter));
    u.vars_doc = pane_->doc->id;
    if (keep != pane_) focus_pane(keep);
}

// A variable opened: written by MATLAB as a MAT-file of it (an N-D array's
// slice, asked for first), opened as a table.
void App::matlab_value(const std::string& name, const std::string& slice) {
    MatlabUi& u = matlab_ui();
    const auto it = u.sizes.find(name);
    const std::string size = it == u.sizes.end() ? std::string() : it->second;
    if (slice.empty() && std::ranges::count(size, 'x') >= 2) {
        std::string typed = ":,:";
        for (size_t k = 2; k <= static_cast<size_t>(std::ranges::count(size, 'x')); ++k) typed += ",1";
        return find_choose(kFindInput, "Slice of " + name + " (" + size + "), as MATLAB indexes it", typed, [this, name](const std::string& s) {
            if (!trimmed_line(s).empty()) matlab_value(name, trimmed_line(s));
        });
    }
    notify("Asking MATLAB for " + name + (slice.empty() ? "" : "(" + slice + ")") + "\xE2\x80\xA6");
    matlab_question("value", {name, slice}, [this, name, slice](const std::string& json, const std::string& why) {
        if (!why.empty()) return notify("MATLAB could not give it: " + why, 1);
        json::Doc doc;
        if (!doc.parse(json)) return;
        const std::string path = matlab_here(std::string(doc.root()["path"].str())), dims(doc.root()["size"].str()), cls(doc.root()["class"].str());
        if (path.empty()) return notify("MATLAB could not give it", 1);
        // (The variable itself, opened: its rows and columns, or a struct's fields and a cell's cells as a tree, Enter going in and Backspace out.)
        auto make = [path](std::stop_token, std::function<void()>, std::string* reason) -> std::unique_ptr<TableSource> {
            std::string bytes;
            if (!fs_read(path, &bytes, 2ull << 30)) return *reason = "MATLAB's MAT-file of it could not be read", nullptr;
            auto file = std::make_shared<MatFile>();
            if (!mat_read(bytes, file.get(), reason)) return nullptr;
            std::shared_ptr<TableSource> list = mat_table(file), into;
            std::string where;
            if (list->rows() == 1) into = list->open_row(0, &where);
            return std::make_unique<SharedSource>(into ? into : list);
        };
        table_open_source(name + (slice.empty() ? "" : "(" + slice + ")") + " " + dims + " " + cls, std::move(make));
    });
}

// ---------------------------------------------------------------- the path

void App::matlab_path() {
    matlab_question("path", {}, [this](const std::string& json, const std::string& why) {
        if (!why.empty()) return notify("MATLAB's path: " + why, 1);
        json::Doc doc;
        if (!doc.parse(json)) return;
        MatlabUi& u = matlab_ui();
        const std::string root = build_root(), mroot = u.program.size() > 11 ? u.program.substr(0, u.program.size() - 11) : std::string();
        std::vector<std::string> initial;
        for (const json::Value p : doc.root()["initial"]) initial.emplace_back(p.str());
        std::string csv = "Folder,Whose\n";
        size_t n = 0;
        for (const json::Value p : doc.root()["path"]) {
            const std::string f(p.str());
            if (f.empty()) continue;
            const char* whose = !root.empty() && (f == root || f.starts_with(root + "/")) ? "the project's"
                                : std::ranges::find(initial, f) == initial.end()                ? "added"
                                : !mroot.empty() && f.starts_with(mroot + "/")                  ? "MATLAB's"
                                                                                                : "";
            csv += csv_field(f) + "," + whose + "\n";
            ++n;
        }
        auto make = [csv = std::move(csv)](std::stop_token stop, std::function<void()>, std::string* reason) -> std::unique_ptr<TableSource> {
            return CsvSource::from_bytes(csv, "path.csv", stop, {}, reason);
        };
        auto enter = [this](const std::string& folder) {
            find_choose_item(folder, {"Remove it from the path (rmpath)", "Move it to the top (addpath)", "Save the path in the project's startup.m"}, [this, folder](int i) {
                if (i == 0) matlab_command("rmpath(" + matlab_quote(folder) + ")");
                if (i == 1) matlab_command("addpath(" + matlab_quote(folder) + ")");
                if (i == 2) return matlab_path_save();
                if (i == 0 || i == 1) matlab_path();
            });
        };
        Doc* there = u.path_doc ? find_doc(u.path_doc) : nullptr;
        const std::string name = "MATLAB path (" + std::to_string(n) + ")";
        if (there && there->table) return void(table_open_source(name, std::move(make), std::move(enter), there->id));
        table_open_source(name, std::move(make), std::move(enter));
        u.path_doc = pane_->doc->id;
    });
}

void App::matlab_path_add() {
    const std::string root = build_root();
    find_choose(kFindInput, "Folder to add to MATLAB's path (addpath)", root.empty() ? default_workdir() + "/" : root + "/", [this](const std::string& typed) {
        std::string f = trimmed_line(typed);
        while (f.size() > 1 && f.ends_with('/')) f.pop_back();
        if (f.empty()) return;
        if (fs_kind(f) != 2) return notify("No such folder: " + f, 1);
        matlab_command("addpath(" + matlab_quote(matlab_there(f)) + ")");
        if (matlabui_ && matlabui_->path_doc && find_doc(matlabui_->path_doc)) matlab_path();
    });
}

// The path as it is now, against what MATLAB started with: what was added
// (in its order) and taken away, written to the project's startup.m (which
// MATLAB runs when it starts in the project's folder, as blit's does),
// between blit's lines, in place of what blit wrote there before.
void App::matlab_path_save() {
    const std::string root_here = build_root();
    if (root_here.empty()) return notify("No project folder here to keep MATLAB's path for", 1);
    matlab_question("path", {}, [this, root_here, root = matlab_there(root_here)](const std::string& json, const std::string& why) {
        if (!why.empty()) return notify("MATLAB's path: " + why, 1);
        json::Doc doc;
        if (!doc.parse(json)) return;
        std::vector<std::string> now, initial;
        for (const json::Value p : doc.root()["path"]) now.emplace_back(p.str());
        for (const json::Value p : doc.root()["initial"]) initial.emplace_back(p.str());
        auto where = [&](const std::string& f) {
            if (f == root) return std::string("fileparts(mfilename('fullpath'))");
            if (f.starts_with(root + "/")) return "fullfile(fileparts(mfilename('fullpath')), " + matlab_quote(f.substr(root.size() + 1)) + ")";
            return matlab_quote(f);
        };
        std::string block = "% blit: the path, as blit's path editor saved it (\\ m p)\n";
        size_t n = 0;
        for (auto it = now.rbegin(); it != now.rend(); ++it)  // (each added to the top: the last first, so that they end in order)
            if (!it->empty() && std::ranges::find(initial, *it) == initial.end()) block += "addpath(" + where(*it) + ");\n", ++n;
        for (const std::string& f : initial)
            if (!f.empty() && std::ranges::find(now, f) == now.end()) block += "rmpath(" + where(f) + ");\n", ++n;
        block += "% blit: end\n";
        std::string text, err;
        const std::string file = root_here + "/startup.m";
        fs_read(file, &text, 1u << 20);
        const size_t a = text.find("% blit: the path"), b = a == std::string::npos ? a : text.find("% blit: end\n", a);
        if (a != std::string::npos && b != std::string::npos) text.replace(a, b + 12 - a, block);
        else text += (text.empty() || text.ends_with('\n') ? "" : "\n") + block;
        if (!fs_write(file, text, &err)) return notify("startup.m not written: " + err, 1);
        notify("The path saved in startup.m (" + std::to_string(n) + " change" + (n == 1 ? "" : "s") + " from MATLAB's own)");
    });
}

// The project's functions that shadow another of the same name on the
// path (a toolbox's, a built-in): which -all of each .m's name.
void App::matlab_shadows() {
    const std::string root = build_root();
    if (root.empty()) return notify("No project folder here to look in", 1);
    notify("Asking MATLAB which of the project's functions shadow others\xE2\x80\xA6");
    matlab_question("shadows", {matlab_there(root)}, [this](const std::string& json, const std::string& why) {
        if (!why.empty()) return notify("Shadowing: " + why, 1);
        json::Doc doc;
        if (!doc.parse(json)) return;
        std::string csv = "File,Name,Shadows\n";
        size_t n = 0;
        auto each = [&](json::Value r) {
            std::string shadows;
            if (r["shadows"].is_array())
                for (const json::Value s : r["shadows"]) shadows += (shadows.empty() ? "" : "; ") + std::string(s.str());
            else shadows = std::string(r["shadows"].str());
            csv += csv_field(r["file"].str()) + "," + csv_field(r["name"].str()) + "," + csv_field(shadows) + "\n";
            ++n;
        };
        if (doc.root().is_object()) each(doc.root());
        else
            for (const json::Value r : doc.root()) each(r);
        if (n == 0) return notify("None of the project's functions shadows another");
        notify(std::to_string(n) + " of the project's functions shadow" + (n == 1 ? "s" : "") + " another of the same name", 1);
        auto make = [csv = std::move(csv)](std::stop_token stop, std::function<void()>, std::string* reason) -> std::unique_ptr<TableSource> {
            return CsvSource::from_bytes(csv, "shadows.csv", stop, {}, reason);
        };
        MatlabUi& u = matlab_ui();
        Doc* there = u.shadow_doc ? find_doc(u.shadow_doc) : nullptr;
        const std::string name = "Shadowing (" + std::to_string(n) + ")";
        auto enter = [this](const std::string& file) { open_path(matlab_here(file).c_str()); };
        if (there && there->table) return void(table_open_source(name, std::move(make), std::move(enter), there->id));
        table_open_source(name, std::move(make), std::move(enter));
        u.shadow_doc = pane_->doc->id;
    });
}

// ---------------------------------------------------------------- its debugger, its release

void App::matlab_stop_on(int what) {
    MatlabUi& u = matlab_ui();
    bool& on = what == 0 ? u.stop_error : what == 1 ? u.stop_warning : u.stop_naninf;
    on = !on;
    const char* cond = what == 0 ? "error" : what == 1 ? "warning" : "naninf";
    const char* named = what == 0 ? "an error" : what == 1 ? "a warning" : "NaN or Inf";
    matlab_raw(std::string(on ? "dbstop" : "dbclear") + " if " + cond, {});
    notify(std::string("MATLAB ") + (on ? "stops" : "no longer stops") + " at " + named + " (dbstop if " + cond + ")");
}

// The MATLABs installed here, to choose the project's from: pinned in its
// .blit/init.lua (blit.opt.matlab.release), and MATLAB started again with it.
void App::matlab_release_pick() {
    const char* path = SDL_getenv("PATH");
    const char* home = SDL_getenv("HOME");
    const std::vector<MatlabInstall> all = matlab_installs(path ? path : "", home ? home : "");
    if (all.empty()) return notify("No MATLAB found (on the PATH, in /Applications, /usr/local/MATLAB, /opt/MATLAB, ~/MATLAB)", 1);
    std::vector<std::string> items;
    const std::string pinned = matlab_pinned();
    for (const MatlabInstall& m : all)
        items.push_back(m.release + "  " + m.root + (m.on_path ? "  (the PATH's)" : "") + (m.release == pinned || m.root == pinned ? "  (pinned)" : ""));
    items.push_back("Unpin: the PATH's, else the newest");
    find_choose_item("MATLAB for the project", std::move(items), [this, all](int i) {
        if (i < 0) return;
        const bool unpin = static_cast<size_t>(i) >= all.size();
        // (A release's name where it has one that is only its: else its folder.)
        std::string pin;
        if (!unpin) {
            const MatlabInstall& m = all[static_cast<size_t>(i)];
            pin = m.release != "MATLAB" && std::ranges::count_if(all, [&](const MatlabInstall& o) { return o.release == m.release; }) == 1 ? m.release : m.root;
        }
        const std::string root = build_root();
        if (!root.empty() && !is_remote(root)) {
            std::string text, err;
            const std::string file = root + "/.blit/init.lua";
            fs_read(file, &text, 1u << 20);
            std::string kept;
            for (size_t at = 0; at < text.size();) {
                size_t nl = text.find('\n', at);
                if (nl == std::string::npos) nl = text.size();
                const std::string l = text.substr(at, nl - at);
                at = nl + 1;
                if (!l.starts_with("blit.opt.matlab.release")) kept += l + "\n";
            }
            if (!unpin) kept += "blit.opt.matlab.release = \"" + pin + "\"\n";
            (void)fs_mkdirs(root + "/.blit", &err);  // (what is made in it says if this failed)
            if (!fs_write(file, kept, &err)) notify(".blit/init.lua not written: " + err, 1);
        }
        cfg_.matlab_release = pin;
        matlab_tick();
        notify(unpin ? std::string("MATLAB unpinned: the PATH's, else the newest") : "MATLAB " + pin + " for the project (in .blit/init.lua)");
    });
}

void App::matlab_restart() {
    MatlabUi& u = matlab_ui();
    const bool had = u.job != 0;
    matlab_stop();
    u.failed = 0;
    if (u.doc) matlab_console_said(had ? "MATLAB ended: another starts" : "MATLAB starts", 4);
    matlab_eval("", {});  // (started at once)
}

// ---------------------------------------------------------------- figures

// The Plots tab has asked a figure for new limits (NAME.in): one of this
// MATLAB's, it is asked to read them and draw it again.
void App::matlab_figure_asked(long pid) {
    if (!matlabui_ || pid <= 0 || pid != matlabui_->pid || !matlabui_->ready) return;
    MatlabUi& u = *matlabui_;
    if (u.figures_asked) return;  // (one asked is enough: it reads every line added)
    u.figures_asked = true;
    matlab_question("figures", {}, [this](const std::string&, const std::string& why) {
        matlab_ui().figures_asked = false;
        if (!why.empty() && why != "interrupted") notify("MATLAB did not draw the figure again: " + why, 1);
    });
}

// "Export the figure…": the Plots tab's figure at a size and resolution
// (MATLAB's own: drawn again by print, as a PNG, SVG or PDF); a figure of
// no MATLAB's, its picture copied as it is.
void App::matlab_export_figure() {
    std::string name, path, title;
    long pid = 0;
    if (!plots_current(&name, &pid, &path, &title)) return notify("No figure in the Plots tab", 1);
    struct Preset {
        const char* label;
        const char* fmt;
        int w, h, dpi;
    };
    static constexpr Preset kPresets[] = {
        {"PNG, 800 x 600, for the screen (96 dpi)", "png", 800, 600, 96},
        {"PNG, 1600 x 1200, for print (300 dpi)", "png", 1600, 1200, 300},
        {"PNG, 3:2 slide, 1920 x 1280 (144 dpi)", "png", 1920, 1280, 144},
        {"SVG, 800 x 600", "svg", 800, 600, 96},
        {"PDF, 6 x 4.5 in (one column)", "pdf", 432, 324, 72},
        {"PDF, 3.5 x 2.6 in (half a column)", "pdf", 252, 187, 72},
    };
    const bool ours = matlabui_ && pid > 0 && pid == matlabui_->pid && matlabui_->ready;
    if (!ours) {
        const std::string root = build_root();
        return find_choose(kFindInput, "Save the figure's picture as", (root.empty() ? default_workdir() : root) + "/" + (title.empty() ? std::string("figure") : title) + ".png",
                           [this, path](const std::string& to) {
                               std::string bytes, err;
                               if (!fs_read(path, &bytes, 256u << 20) || !fs_write(trimmed_line(to), bytes, &err)) return notify("Not saved: " + err, 1);
                               notify("Saved " + trimmed_line(to));
                           });
    }
    std::vector<std::string> items;
    for (const Preset& p : kPresets) items.emplace_back(p.label);
    find_choose_item("Export the figure (MATLAB draws it)", std::move(items), [this, name, title](int i) {
        if (i < 0 || static_cast<size_t>(i) >= std::size(kPresets)) return;
        const Preset p = kPresets[static_cast<size_t>(i)];
        std::string base = title.empty() ? std::string("figure") : title;
        for (char& c : base)
            if (c == '/' || c == ':' || c == '\\') c = '_';
        const std::string root = build_root();
        find_choose(kFindInput, std::string("Export as ") + p.fmt, (root.empty() ? default_workdir() : root) + "/" + base + "." + p.fmt, [this, name, p](const std::string& to) {
            const std::string file = trimmed_line(to);
            if (file.empty()) return;
            matlab_question("export", {name, matlab_there(file), p.fmt, std::to_string(p.w), std::to_string(p.h), std::to_string(p.dpi)}, [this, file](const std::string&, const std::string& why) {
                if (!why.empty()) return notify("Not exported: " + why, 1);
                notify("Exported " + file);
            });
        });
    });
}

// ---------------------------------------------------------------- live scripts

// "Publish the script…": the .m in front (its %% sections, its comments as
// text) run and written by MATLAB's publish, as HTML or PDF, into its
// folder's html/ (publish's own place); a PDF opened.
void App::matlab_publish(const std::string& format) {
    const Doc& d = *pane_->doc;
    if (d.ed.path.empty() || !d.ed.path.ends_with(".m")) return notify("Publish: a MATLAB script (.m) here, saved", 1);
    if (d.ed.modified()) return notify("Save the script first: MATLAB publishes the file", 1);
    if (std::string host, there; split_remote(d.ed.path, &host, &there) && !split_remote(build_root(), &host, &there))
        return notify("Publish: the script is on another machine, and blit's MATLAB runs on this one (open its project there)", 1);
    const std::string file = matlab_there(full_path(d.ed.path)), out = parent_of(file) + "/html";
    notify("MATLAB publishes " + file.substr(file.rfind('/') + 1) + " as " + (format == "pdf" ? "PDF" : "HTML") + "\xE2\x80\xA6");
    matlab_question("publish", {file, format, out}, [this, format](const std::string& json, const std::string& why) {
        if (!why.empty()) return notify("Not published: " + why, 1);
        json::Doc doc;
        if (!doc.parse(json)) return;
        const std::string path(doc.root()["path"].str());
        notify("Published: " + path);
        if (format == "pdf") open_path(matlab_here(path).c_str());  // (blit's own view of it; the HTML's for a browser, said where)
    });
}

// "Import the live script as a .m": the .mlx in front written beside it as
// a plain-text script (NAME.m): its code, its headings as %% sections, its
// text as % comments (publish's markup), and the outputs it was saved with
// (their text) as comments after.
void App::matlab_import_mlx() {
    const Doc& d = *pane_->doc;
    if (!d.mlx || d.ed.path.empty()) return notify("Import: a live script (.mlx) here", 1);
    const std::string from = full_path(d.ed.path), to = from.substr(0, from.size() - 4) + ".m";
    if (fs_kind(to) != 0) return notify(to.substr(to.rfind('/') + 1) + " is there already: not written over", 1);
    std::string bytes, script, why, err;
    if (!fs_read(from, &bytes, 256u << 20)) return notify("Not read: " + from, 1);
    if (!mlx_import(std::move(bytes), &script, &why)) return notify("Not imported: " + why, 1);
    if (!fs_write(to, script, &err)) return notify("Not written: " + err, 1);
    open_path(to.c_str());
    notify("Imported as " + to.substr(to.rfind('/') + 1));
}

// "Save the live script as plain text (.m)…": the .mlx in front written as
// MATLAB's plain-text live script (mlx_live_m: R2025a's Live Code format),
// to a name asked for (NAMELive.m first: the same name as the .mlx's would
// shadow it on MATLAB's path), and opened, to edit as text. MATLAB opens
// it in the Live Editor.
void App::matlab_mlx_live() {
    const Doc& d = *pane_->doc;
    if (!d.mlx || d.ed.path.empty()) return notify("Save as plain text: a live script (.mlx) here", 1);
    const std::string from = full_path(d.ed.path);
    find_choose(kFindInput, "Save the live script as plain text (.m)", from.substr(0, from.size() - 4) + "Live.m", [this, from](const std::string& typed) {
        if (typed.empty()) return;
        std::string to = full_path(typed);
        if (!to.ends_with(".m")) to += ".m";
        if (fs_kind(to) != 0) return notify(to.substr(to.rfind('/') + 1) + " is there already: not written over", 1);
        std::string bytes, script, why, err;
        if (!fs_read(from, &bytes, 256u << 20)) return notify("Not read: " + from, 1);
        if (!mlx_live_m(std::move(bytes), &script, &why)) return notify("Not saved: " + why, 1);
        if (!fs_write(to, script, &err)) return notify("Not written: " + err, 1);
        open_path(to.c_str());
        notify("Saved as " + to.substr(to.rfind('/') + 1) + ", a plain-text live script (MATLAB R2025a or later opens it in the Live Editor)");
    });
}

// ---------------------------------------------------------------- control and DSP viewers

// A variable of the workspace chosen, and drawn by MATLAB into the Plots
// tab: an LTI system's step response, Bode plot and poles and zeros
// (Control System Toolbox's step, bode, pzmap); a filter's frequency
// response (freqz: a digitalFilter, a dfilt, a struct of b and a, or SOS
// rows) or a signal's spectrum (pspectrum, at fs or Fs if the workspace
// has one). The code is run in the command window, as typed there.
void App::matlab_viewer(int what) {
    matlab_question("vars", {}, [this, what](const std::string& json, const std::string& why) {
        if (!why.empty()) return notify("MATLAB's workspace: " + why, 1);
        json::Doc doc;
        if (!doc.parse(json)) return;
        static constexpr std::string_view kLti[] = {"tf", "ss", "zpk", "frd", "pid", "pidstd", "genss", "uss", "idtf", "idss", "idpoly"};
        std::vector<std::string> names, items;
        auto each = [&](json::Value r) {
            const std::string_view cls = r["class"].str();
            const bool lti = std::ranges::find(kLti, cls) != std::end(kLti);
            const bool dsp = cls == "digitalFilter" || cls.starts_with("dfilt") || cls == "struct" || cls == "double" || cls == "single";
            if (what == 0 ? !lti : !dsp) return;
            names.emplace_back(r["name"].str());
            items.push_back(std::string(r["name"].str()) + "  " + std::string(r["size"].str()) + " " + std::string(cls));
        };
        if (doc.root().is_object()) each(doc.root());
        else
            for (const json::Value r : doc.root()) each(r);
        if (names.empty()) return notify(what == 0 ? "No system (tf, ss, zpk, frd) in MATLAB's workspace" : "No filter or signal in MATLAB's workspace", 1);
        find_choose_item(what == 0 ? "Plot the system's responses" : "Plot the filter's response or the signal's spectrum", std::move(items), [this, names, what](int i) {
            if (i < 0 || static_cast<size_t>(i) >= names.size()) return;
            const std::string& v = names[static_cast<size_t>(i)];
            const std::string q = matlab_quote(v);
            std::string code;
            if (what == 0) {
                code = "figure('Name', " + matlab_quote(v + ": step response") + "); step(" + v + "); figure('Name', " + matlab_quote(v + ": Bode") + "); bode(" + v +
                       "); grid on; figure('Name', " + matlab_quote(v + ": poles and zeros") + "); pzmap(" + v + "); grid on";
            } else {
                code = "blit_v_ = " + v + "; figure('Name', " + matlab_quote(v + (std::string(": response"))) + ");\n"
                       "if isa(blit_v_, 'digitalFilter') || isa(blit_v_, 'dfilt.basefilter'), freqz(blit_v_);\n"
                       "elseif isstruct(blit_v_) && isfield(blit_v_, 'b') && isfield(blit_v_, 'a'), freqz(blit_v_.b, blit_v_.a);\n"
                       "elseif isnumeric(blit_v_) && size(blit_v_, 2) == 6 && size(blit_v_, 1) > 1, freqz(blit_v_);\n"
                       "elseif isnumeric(blit_v_) && isvector(blit_v_) && numel(blit_v_) > 1, set(gcf, 'Name', " + matlab_quote(v + ": spectrum") + ");\n"
                       "  if exist('fs', 'var'), pspectrum(blit_v_, fs); elseif exist('Fs', 'var'), pspectrum(blit_v_, Fs); else, pspectrum(blit_v_); end\n"
                       "else, close(gcf); error('%s is neither a filter nor a signal (a vector)', " + q + "); end\nclear blit_v_";
            }
            Pane* const keep = pane_;
            matlab_console();
            focus_pane(keep);
            matlab_command(code);
        });
    });
}

// ---------------------------------------------------------------- a failed test's values

// A failed test's diagnostic in a tab of its own: what matlab.unittest said,
// and the values compared, the elements that differ a row each.
void App::matlab_test_diff_show(const std::string& name, const std::string& message) {
    MatlabDiff diff;
    std::string text = name + "\n\n";
    const bool values = matlab_test_diff(message, &diff);
    if (values) {
        if (!diff.rows.empty()) {
            text += "Differences (" + std::to_string(diff.rows.size() - 1) + ")" + (diff.tolerance.empty() ? "" : ", " + diff.tolerance) + "\n";
            // (Its columns lined up.)
            std::vector<std::vector<std::string>> cells;
            std::vector<size_t> w;
            for (const std::string& r : diff.rows) {
                std::vector<std::string> c;
                for (size_t a = 0; a < r.size();) {
                    const size_t b = r.find("  ", a);
                    c.push_back(r.substr(a, (b == std::string::npos ? r.size() : b) - a));
                    a = b == std::string::npos ? r.size() : b + 2;
                }
                for (size_t k = 0; k < c.size(); ++k) {
                    if (w.size() <= k) w.push_back(0);
                    w[k] = std::max(w[k], c[k].size());
                }
                cells.push_back(std::move(c));
            }
            for (const std::vector<std::string>& c : cells) {
                std::string l = "  ";
                for (size_t k = 0; k < c.size(); ++k) l += c[k] + std::string(w[k] - c[k].size() + 3, ' ');
                while (l.ends_with(' ')) l.pop_back();
                text += l + "\n";
            }
            text += "\n";
        }
        text += "Actual\n" + diff.actual + "\n\nExpected\n" + diff.expected + "\n\n";
    }
    text += std::string(values ? "What matlab.unittest said\n" : "What the report said\n") + message;
    std::string err;
    const std::string dir = cache_dir() + "/matlab/failures";
    std::string file = name;
    for (char& c : file)
        if (c == '/' || c == '\\' || c == ':') c = '_';
    file = dir + "/" + file + ".txt";
    if (!fs_mkdirs(dir, &err) || !fs_write(file, text, &err)) return notify("Not shown: " + err, 1);
    open_path(file.c_str());
    if (pane_->doc) pane_->doc->read_only = true;
}

}  // namespace blit
