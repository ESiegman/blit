// The Tcl console (native-fpga.md 8.2, 8.3): a session of an FPGA tool's
// Tcl shell (tclsession.hpp: `vivado -mode tcl`, `yosys -C`, Radiant's
// `radiantc`, or `tclsh`) kept running in the project's folder, here or on
// its machine, and a tab of what was sent and what came back, drawn as the
// debug console is: the lines above, and the line typed on at the bottom
// (Enter sends it; Up and Down go through what was typed before; Tab
// completes a command's name from the session's `info commands`). What a
// command came to is shown as what it is:
//   - a list of design objects (what get_cells, get_nets, get_ports,
//     get_pins or get_clocks gave) a line each: Enter on one goes to its
//     place in the sources (a Vivado cell's FILE_NAME and LINE_NUMBER,
//     asked of the session; else the HDL path map's place for its name);
//   - a report (what a report_ command printed, with tables in it) opened
//     in the Report view as well;
//   - anything else as text, an error in the error ink.
// "Send the lines to the Tcl console" sends a .tcl file's lines (those
// selected, or the cursor's line) as one command.
// Ctrl+C ("Interrupt the Tcl command") stops the running command and keeps
// the session, where the tool can do that.
#include <SDL3/SDL.h>

#include <dirent.h>
#include <memory>
#include <sys/stat.h>
#include <unistd.h>

#include <algorithm>
#include <atomic>
#include <cstdio>
#include <cstring>
#include <map>

#include "amdtools.hpp"
#include "apptcl.hpp"
#include "doc.hpp"
#include "flash.hpp"
#include "fsio.hpp"
#include "grid.hpp"
#include "highlight.hpp"
#include "keymods.hpp"
#include "lsp.hpp"
#include "missing.hpp"
#include "remote.hpp"
#include "shell.hpp"
#include "tclsession.hpp"
#include "timingpaths.hpp"
#include "vim.hpp"
#include "wake.hpp"

namespace blit {

namespace {

constexpr std::string_view kPrompt = "% ";
constexpr const char* kSessionEnded = "the session has ended";
constexpr size_t kMostLines = 20000, kMostHistory = 500;

// The tools a session can be of: its name, the program, and its words.
struct TclTool {
    std::string_view name, program, args;
};
constexpr TclTool kTclTools[] = {
    {"Vivado", "vivado", "-mode tcl -nojournal -nolog -notrace"},
    {"yosys", "yosys", "-C"},
    {"Radiant", "radiantc", ""},
    {"tclsh", "tclsh", ""},
};

// The shell line that runs it: from the PATH, else (Vivado) the newest where
// AMD installs it; else says it is not there (exit 127).
std::string tool_line(const TclTool& t) {
    const std::string prog(t.program), args(t.args);
    std::string find = "p=$(command -v " + prog + " 2>/dev/null)";
    if (prog == "vivado")
        find += "; [ -n \"$p\" ] || p=$(/bin/sh -c " + sh_quote(amd_newest({"Vivado"}, "bin/vivado")) + ")";
    return find + "; [ -n \"$p\" ] || { echo 'blit: " + prog + " is not installed' >&2; exit 127; }; exec \"$p\"" + (args.empty() ? "" : " " + args);
}

// What a command gives that is a list of design objects, and of which kind.
std::string objects_of(std::string_view cmd) {
    const size_t a = cmd.find_first_not_of(" \t");
    if (a == std::string_view::npos) return {};
    cmd = cmd.substr(a);
    for (const std::string_view k : {"get_cells", "get_nets", "get_ports", "get_pins", "get_clocks"})
        if (cmd.starts_with(k) && (cmd.size() == k.size() || cmd[k.size()] == ' ')) return std::string(k.substr(4));
    return {};
}

bool is_report(std::string_view cmd, std::string_view output) {
    const size_t a = cmd.find_first_not_of(" \t");
    return a != std::string_view::npos && cmd.substr(a).starts_with("report_") && (output.find("\n+-") != std::string_view::npos || output.starts_with("+-"));
}

}  // namespace

struct TclFeature::TclUi {
    struct Said {
        std::string text;
        u8 style = 0;        // 0 plain, 2 an error, 3 the prompt's, 4 quieter (the program's own)
        std::string object;  // a design object's name (Enter goes to it), and its kind ("cells")
        std::string kind;
    };
    std::unique_ptr<TclSession> session;
    std::string tool, program, dir;
    u64 doc = 0;
    std::vector<Said> lines;
    size_t filled = 0;  // how many of them its tab has (0: all of it is to be made again)
    std::string input;
    size_t at = 0;
    std::vector<std::string> history;
    size_t hist = 0;
    std::string draft;
    bool typing = true;
    struct Asked {
        std::string cmd;
        std::function<void(const TclEvent&)> quiet;  // (blit's own question: its answer to this, not the tab)
        u64 sent_ns = 0;
        size_t shown = 0;  // (the lines it printed shown as they came: its answer's output has them first)
    };
    std::string prompt = std::string(kPrompt);  // (as last shown: "running 0:35  " while a command runs)
    u64 stopped = 0;            // the command last interrupted ("stopping 0:35  " till it ends)
    bool asking_stop = false;   // whether the tool takes an interrupt is being asked
    // The command running, the tab's or blit's own (they run in turn; 0: none).
    u64 running() const { return asked.empty() ? 0 : asked.begin()->first; }
    i64 clock_shown = -1;
    // When the command the tab waits for was sent (0: none; blit's own quiet questions not counted).
    u64 running_since() const {
        u64 since = 0;
        for (const auto& [id, a] : asked)
            if (!a.quiet && (!since || a.sent_ns < since)) since = a.sent_ns;
        return since;
    }
    std::map<u64, Asked> asked;
    std::vector<std::string> commands;  // (info commands, once asked)
    bool asked_commands = false;
    u32 reports = 0;
    // The reports (.rpt) in the session's folder when a command was typed,
    // by their time: those a command then wrote (report_timing_summary
    // -file, a sourced build script's) told once it has answered.
    std::map<std::string, i64> rpts;
    // Builds run in the session for a task (the warm vivado below): each's
    // log, which the task's stand-in prints as it grows, by its command's id.
    struct Warm {
        FILE* log = nullptr;
        std::string base;  // the spool's path for it, without .log or .done
    };
    std::map<u64, Warm> warm;
};

// The tools, each marked where its session is running, or where it is not
// installed (here: on another machine it is said when it is started). `lines`:
// sent to the one chosen, once it has started; with none chosen, or one that
// does not start, to none.
void TclFeature::open(const std::string& lines) {
    if (!tclui_) tclui_ = std::make_shared<TclUi>();
    const TclUi& u = *tclui_;
    const bool running = u.session && !u.session->ended();
    const std::string root = workspace_.build_root();
    std::vector<std::string> names, notes;
    for (const TclTool& t : kTclTools) {
        names.emplace_back(t.name);
        bool here = is_remote(root) || !Lsp::find_program(std::string(t.program)).empty();
        if (!here && t.program == "vivado") here = !vivado_installed("").empty();
        notes.push_back(running && u.tool == t.name ? (u.running_since() ? "running a command" : "running") : here ? "" : "not installed");
    }
    status_.choose("Open a Tcl console", std::move(names), [this, lines](int i) {
        if (i < 0 || static_cast<size_t>(i) >= std::size(kTclTools)) return;
        if (may_start(static_cast<size_t>(i)) && start(static_cast<size_t>(i)) && !lines.empty()) command(lines);
    });
    status_.find_notes(std::move(notes));
}

std::string routed_checkpoint(const std::string& root) {
    std::string dcp = root + "/build/post_route.dcp";
    if (fs_kind(dcp) == 1) return dcp;
    dcp.clear();
    for (const std::string& f : files_under(root, {"_routed.dcp"}, 4, 16)) dcp = f;
    return dcp;
}

// "Open the routed checkpoint in the Tcl console": the build's routed
// design opened in Vivado's session, for timing
// closure at the console.
void TclFeature::open_checkpoint() {
    const std::string root = workspace_.build_root();
    const auto go = [this, root](const std::string& dcp) {
        if (dcp.empty()) return status_.notify("No routed checkpoint (build/post_route.dcp, or a run's *_routed.dcp) in the project: build it first", 1);
        if (root != workspace_.build_root() || !may_start(0) || !start(0)) return;  // (Vivado's: kept where it runs)
        const std::string rel = dcp.starts_with(root + "/") ? dcp.substr(root.size() + 1) : dcp;
        command("open_checkpoint " + tcl_quote(rel));
    };
    if (!is_remote(root)) return go(routed_checkpoint(root));
    tasks_.job([go, root](std::stop_token) -> std::function<void()> { return [go, dcp = routed_checkpoint(root)] { go(dcp); }; });  // (asked of the other machine)
}

// There is one session: another tool's, or one in another folder, ends the
// one there is, asked first where that is Vivado's (what it has open is
// lost), or busy. False: it is to be kept.
bool TclFeature::may_start(size_t which) {
    if (!tclui_ || !tclui_->session || tclui_->session->ended()) return true;
    const TclUi& u = *tclui_;
    const std::string tool(kTclTools[which].name);
    const bool elsewhere = u.dir != workspace_.build_root();
    if ((u.tool == tool && !elsewhere) || (u.tool != "Vivado" && !u.running_since())) return true;
    return status_.confirm("End the " + u.tool + " session" + (elsewhere ? " in " + u.dir : std::string()) + (u.running_since() ? ", which is running a command," : "") + " to start " +
                               (u.tool == tool ? std::string("one here") : tool + "'s") + "? What it has open (a design, a checkpoint) is lost.",
                           "End it", "Cancel", false);
}

// A session of the tool started in the project's folder (one already
// running, of the same tool, is kept), and its tab shown with the keyboard.
// False, and said why, where it does not start.
bool TclFeature::start(size_t which) {
    const TclTool& t = kTclTools[which];
    if (!tclui_) tclui_ = std::make_shared<TclUi>();
    TclUi& u = *tclui_;
    const std::string root = workspace_.build_root();
    if (u.session && (u.tool != t.name || u.dir != root || u.session->ended())) {
        u.session->stop();
        u.session.reset();
        session_gone();
    }
    if (!u.session) {
        u.session = std::make_unique<TclSession>();
        std::string err;
        if (!u.session->start({"/bin/sh", "-c", tool_line(t)}, root, [] { post_wake(Wake::kTcl); }, &err)) {
            u.session.reset();
            return status_.notify(err, 1), false;
        }
        u.tool = std::string(t.name), u.program = std::string(t.program), u.dir = root;
        u.commands.clear();
        u.stopped = 0, u.asking_stop = false;  // (its commands' ids start again)
        u.asked_commands = false;
        std::string host, there;
        split_remote(root, &host, &there);
        // (The folder here as it is shown elsewhere: "~" for the home folder.)
        std::string where = there.empty() ? root : there;
        if (const char* home = SDL_getenv("HOME"); there.empty() && home && *home && (where == home || where.starts_with(std::string(home) + "/"))) where = "~" + where.substr(std::strlen(home));
        u.lines.push_back({t.name + std::string(" on ") + machine_name(host) + ", in " + where, 4, {}, {}});
    }
    tab();
    return true;
}

// Its tab: in the terminals' split (made, or brought back), unless moved elsewhere.
void TclFeature::tab() {
    TclUi& u = *tclui_;
    layout_.dock_tab(&u.doc, "Tcl: " + u.tool);
    u.typing = true;
    fill(true);
    status_.redraw();
}

// The tab's text made to say its lines, then the line typed on: what is new
// put after the lines it has (u.filled), or, with none, all of it.
void TclFeature::fill(bool to_input) {
    if (!tclui_) return;
    TclUi& u = *tclui_;
    if (u.lines.size() > kMostLines + kMostLines / 4) {  // (now and then, as all of it is made again)
        u.lines.erase(u.lines.begin(), u.lines.end() - kMostLines);
        u.filled = 0;
    }
    Doc* d = u.doc ? docs_.find_doc(u.doc) : nullptr;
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
    // (While a command runs: for how long, in the prompt's place.)
    u.prompt = std::string(kPrompt);
    u.clock_shown = -1;
    if (const u64 since = u.running_since()) {
        const u64 s = (now_ns() - since) / 1'000'000'000ull;
        u.clock_shown = static_cast<i64>(s);
        u.prompt = (u.stopped && u.stopped == u.running() ? "stopping " : "running ") + std::to_string(s / 60) + ":" + (s % 60 < 10 ? "0" : "") + std::to_string(s % 60) + "  ";
    }
    auto from = [&](size_t first) {
        for (size_t i = first; i < u.lines.size(); ++i) {
            add(u.lines[i].text, u.lines[i].style);
            add("\n", 0);
        }
        add(u.prompt, 3);
        add(u.input, 0);
    };
    d->style_bits[2] = kInkDiagnostic << kCellInkShift;
    const i64 line = to_input || on_line ? static_cast<i64>(u.lines.size()) : -1;
    const size_t had = std::exchange(u.filled, u.lines.size());
    if (had && had <= u.lines.size()) {
        from(had);
        if (panels_.view_tail(d->id, had, text, off, style, line, u.prompt.size() + u.at)) return;
        text.clear(), off.clear(), style.clear();
    }
    from(0);
    panels_.view_fill(d->id, std::move(text), std::move(off), std::move(style), line, u.prompt.size() + u.at);
}

// The line typed on, again, alone.
void TclFeature::show_line() {
    TclUi& u = *tclui_;
    Doc* d = u.doc ? docs_.find_doc(u.doc) : nullptr;
    if (!d) return;
    Editor& ed = d->ed;
    if (ed.buf.line_count() != u.lines.size() + 1) return fill(true);
    const u64 start = ed.buf.line_start(ed.buf.line_count() - 1) + u.prompt.size();
    if (start > ed.buf.size()) return fill(true);
    ed.replace(start, ed.buf.size(), u.input);
    ed.mark_saved();
    if (d->marks) d->marks->end = ed.buf.size();
    ed.move_to(start + u.at, false);
    layout_.tab_cursor_shown(d->id);
    status_.redraw();
}

// A command to the session; its answer goes in the tab (or, quiet, to `quiet` alone).
u64 TclFeature::send(const std::string& cmd, std::function<void(const TclEvent&)> quiet) {
    if (!tclui_ || !tclui_->session || tclui_->session->ended()) {
        TclEvent none;
        none.result = kSessionEnded;
        if (quiet) quiet(none);
        return 0;
    }
    TclUi& u = *tclui_;
    const u64 id = u.session->send(cmd);
    u.asked[id] = {cmd, std::move(quiet), now_ns(), 0};
    return id;
}

// The lines typed, sent.
void TclFeature::run_input() {
    TclUi& u = *tclui_;
    const std::string line = u.input;
    u.input.clear();
    u.at = 0;
    u.draft.clear();
    if (line.find_first_not_of(" \t") == std::string::npos) return fill(true);
    if (u.history.empty() || u.history.back() != line) u.history.push_back(line);
    if (u.history.size() > kMostHistory) u.history.erase(u.history.begin());
    u.hist = u.history.size();
    command(line);
}

void TclFeature::command(const std::string& cmd) {
    TclUi& u = *tclui_;
    std::string first = cmd.substr(0, cmd.find('\n'));
    if (first.size() < cmd.size()) first += " \xE2\x80\xA6";  // (a command of several lines: its first, and an ellipsis)
    u.lines.push_back({std::string(kPrompt) + first, 3, {}, {}});
    if (!u.session || u.session->ended()) u.lines.push_back({"The session has ended: open the Tcl console again", 2, {}, {}});
    else {
        // (The reports there were looked at before it is sent: a quick one wrote
        // its report before a look after. Not while another typed before it is
        // still to answer: what that one writes is told from the look before it.)
        if (std::ranges::none_of(u.asked, [](const auto& a) { return !a.second.quiet; })) u.rpts = reports(u.dir);
        send(cmd);
    }
    fill(true);
}

// The reports in a session's folder (here; to a depth of 4: a project's
// runs), by their times.
std::map<std::string, i64> TclFeature::reports(const std::string& dir) {
    std::map<std::string, i64> out;
    if (dir.empty() || is_remote(dir)) return out;
    for (const std::string& f : files_under(dir, {".rpt"}, 4, 400))
        if (struct stat st {}; ::stat(f.c_str(), &st) == 0) {
#if defined(__APPLE__)
            out[f] = static_cast<i64>(st.st_mtimespec.tv_sec) * 1'000'000'000 + st.st_mtimespec.tv_nsec;
#else
            out[f] = static_cast<i64>(st.st_mtim.tv_sec) * 1'000'000'000 + st.st_mtim.tv_nsec;
#endif
        }
    return out;
}

// What a command typed in the console made of timing: report_timing's paths
// in its output, and the reports it wrote (a timing one's paths in the
// Timing tab, each named in the console, Enter opening it).
void TclFeature::reports_taken(const std::string& cmd, const std::string& output) {
    TclUi& u = *tclui_;
    bool timed = false;
    if (std::vector<TimingPath> paths = timing_paths(output); !paths.empty()) {
        hdl_tools_.timing_show(std::move(paths), "Tcl console: " + cmd.substr(0, cmd.find('\n')), u.dir);
        u.lines.push_back({"(its paths in the Timing tab)", 4, {}, {}});
        timed = true;
    }
    if (u.dir.empty() || is_remote(u.dir)) return;
    const std::map<std::string, i64> now = reports(u.dir);
    std::vector<std::string> made;
    for (const auto& [f, t] : now)
        if (const auto was = u.rpts.find(f); was == u.rpts.end() || was->second != t) made.push_back(f);
    u.rpts = now;
    for (const std::string& f : made) {
        const std::string rel = f.starts_with(u.dir + "/") ? f.substr(u.dir.size() + 1) : f;
        std::string text;
        if (!timed && f.find("timing") != std::string::npos && fs_read(f, &text, 64u << 20))
            if (std::vector<TimingPath> paths = timing_paths(text); !paths.empty()) {
                hdl_tools_.timing_show(std::move(paths), rel, u.dir);
                timed = true;
                u.lines.push_back({"wrote " + rel + " (its paths in the Timing tab)", 4, f, "file"});
                continue;
            }
        u.lines.push_back({"wrote " + rel, 4, f, "file"});
    }
}

// The session gone, on its own or ended by blit, which it says nothing of:
// what waited for it told so. A build under way in it has failed, and what
// blit itself had asked is not to be answered now.
void TclFeature::session_gone() {
    TclUi& u = *tclui_;
    for (const auto& [id, wb] : std::exchange(u.warm, {})) {
        std::fprintf(wb.log, "ERROR: the Vivado session ended\n");
        std::fclose(wb.log);
        std::string err;
        (void)fs_write(wb.base + ".done", "1\n", &err);  // (a marker for the log's reader)
    }
    TclEvent none;
    none.result = kSessionEnded;
    for (const auto& [id, a] : std::exchange(u.asked, {}))
        if (a.quiet) a.quiet(none);
}

// What the session said: its answers in the tab, as what they are.
void TclFeature::sync() {
    if (!tclui_ || !tclui_->session) return;
    warm_take();
    TclUi& u = *tclui_;
    bool changed = false;
    for (TclEvent& e : u.session->poll()) {
        if (e.kind == TclEvent::kLine) {  // (a line as it came: a warm build's goes to its log; a command typed's in the tab)
            if (const auto w = u.warm.find(e.id); w != u.warm.end()) {
                std::fputs(e.text.c_str(), w->second.log);
                std::fputc('\n', w->second.log);
                std::fflush(w->second.log);
            } else if (const auto a = u.asked.find(e.id); a != u.asked.end() && !a->second.quiet) {
                u.lines.push_back({std::move(e.text), 0, {}, {}});
                ++a->second.shown;
                changed = true;
            }
            continue;
        }
        if (e.kind == TclEvent::kText) {
            u.lines.push_back({std::move(e.text), 4, {}, {}});
            changed = true;
            continue;
        }
        if (e.kind == TclEvent::kEnded) {
            std::string why = e.text;
            while (!why.empty() && (why.back() == '\n' || why.back() == ' ')) why.pop_back();
            std::string host, there;
            split_remote(u.dir, &host, &there);
            if (why.ends_with(" is not installed")) why = not_installed(u.program, host);
            u.lines.push_back({"The session has ended" + (why.empty() ? std::string() : ": " + why), 2, {}, {}});
            changed = true;
            session_gone();
            continue;
        }
        const auto it = u.asked.find(e.id);
        if (it == u.asked.end()) continue;
        TclUi::Asked a = std::move(it->second);
        u.asked.erase(it);
        if (a.quiet) {
            a.quiet(e);
            continue;
        }
        changed = true;
        auto put = [&](std::string_view text, u8 style) {
            for (size_t at = 0; at <= text.size();) {
                const size_t nl = std::min(text.find('\n', at), text.size());
                u.lines.push_back({std::string(text.substr(at, nl - at)), style, {}, {}});
                at = nl + 1;
            }
        };
        // (its output, less the lines shown as they came)
        std::string_view output = e.output;
        for (size_t k = 0; k < a.shown && !output.empty(); ++k) {
            const size_t nl = output.find('\n');
            output = nl == std::string_view::npos ? std::string_view() : output.substr(nl + 1);
        }
        if (!output.empty()) put(output, 0);
        if (!e.ok) {
            put(e.result, 2);
            continue;
        }
        if (const std::string kind = objects_of(a.cmd); !kind.empty() && !e.result.empty()) {
            const std::vector<std::string> objects = tcl_list(e.result);
            for (const std::string& o : objects) u.lines.push_back({o, 0, o, kind});
            u.lines.push_back({std::to_string(objects.size()) + " " + kind.substr(0, kind.size() - (objects.size() == 1 ? 1 : 0)), 4, {}, {}});
        } else if (!e.result.empty()) {
            put(e.result, 0);
        }
        // (timing: its paths in the Timing tab; the reports it wrote, named)
        if (!a.quiet) reports_taken(a.cmd, e.output);
        // (a report: in the Report view too)
        if (is_report(a.cmd, e.output)) {
            std::string err;
            const std::string dir = cache_dir() + "/reports";
            const std::string name = a.cmd.substr(a.cmd.find_first_not_of(" \t"));
            const std::string file = dir + "/" + name.substr(0, std::min(name.find(' '), name.size())) + "-" + std::to_string(++u.reports) + ".rpt";
            if (fs_mkdirs(dir, &err) && fs_write(file, e.output, &err)) {
                // (in a split of the text's, not the console's: the console keeps the keyboard)
                layout_.open_file_aside(file, u.doc);
                u.lines.push_back({"(opened as a report)", 4, {}, {}});
            }
        }
    }
    if (changed) fill(false);
}

// Enter on a design object: its place in the sources.
void TclFeature::object_go(const std::string& name, const std::string& kind) {
    TclUi& u = *tclui_;
    if (kind == "file") {  // (a report a command wrote)
        docs_.open_file(name.c_str());
        return;
    }
    if (u.tool == "Vivado" && kind == "cells") {
        const std::string cell = "[lindex [get_cells -quiet " + tcl_quote(name) + "] 0]";
        send("list [get_property -quiet FILE_NAME " + cell + "] [get_property -quiet LINE_NUMBER " + cell + "]", [this, name](const TclEvent& e) {
            const std::vector<std::string> w = tcl_list(e.result);
            if (!e.ok || w.size() < 2 || w[0].empty()) return hdl_tools_.hdl_go_path(name);
            std::string host, there;
            const std::string path = split_remote(tclui_->dir, &host, &there) ? tclui_->dir.substr(0, tclui_->dir.size() - there.size()) + w[0] : w[0];
            docs_.go_to(path, static_cast<u32>(std::max(1, std::atoi(w[1].c_str()))), 0);
        });
        return;
    }
    hdl_tools_.hdl_go_path(name);
}

// Tab: the command's name completed from the session's commands (asked once).
void TclFeature::complete() {
    TclUi& u = *tclui_;
    if (!u.asked_commands) {
        u.asked_commands = true;
        send("lsort [info commands]", [this](const TclEvent& e) {
            if (!tclui_ || !e.ok) return;
            tclui_->commands = tcl_list(e.result);
            complete();
        });
        return;
    }
    const std::string typed = u.input.substr(0, u.at);
    const size_t word = typed.find_last_of(" \t[;") == std::string::npos ? 0 : typed.find_last_of(" \t[;") + 1;
    const std::string part = typed.substr(word);
    if (part.empty()) return;
    std::vector<std::string> all;
    for (const std::string& c : u.commands)
        if (c.starts_with(part)) all.push_back(c);
    if (all.empty()) return;
    auto take = [this, word](const std::string& s) {
        TclUi& v = *tclui_;
        v.input = v.input.substr(0, word) + s + v.input.substr(v.at);
        v.at = word + s.size();
        show_line();
    };
    if (all.size() == 1) return take(all[0] + " ");
    std::string common = all[0];
    for (const std::string& c : all)
        while (!c.starts_with(common)) common.pop_back();
    if (common.size() > part.size()) return take(common);
    status_.choose("Complete", all, [all, take](int i) {
        if (i >= 0 && static_cast<size_t>(i) < all.size()) take(all[static_cast<size_t>(i)]);
    });
}

bool TclFeature::is_tab(const Doc& d) const { return tclui_ && tclui_->doc && d.id == tclui_->doc; }

// Keys in the console: on the line typed on, they edit it; Enter on an
// object's line goes to it. The editor's shortcuts and Esc stay the
// editor's; with Vim's keys, Esc leaves the line until i or a comes back.
bool TclFeature::key(const SDL_KeyboardEvent& k) {
    if (!docs_.front_doc() || !is_tab(*docs_.front_doc())) return false;
    TclUi& u = *tclui_;
    const Editor& ed = docs_.front_doc()->ed;
    const bool primary = k.mod & kPrimaryMod, ctrl = k.mod & SDL_KMOD_CTRL, alt = k.mod & SDL_KMOD_ALT, shift = k.mod & SDL_KMOD_SHIFT;
    if ((k.key >= SDLK_F1 && k.key <= SDLK_F12) || (k.key >= SDLK_F13 && k.key <= SDLK_F24)) return false;
    if (k.key == SDLK_ESCAPE) {
        if (workspace_.config().modal) u.typing = false;
        return false;
    }
    const u64 line = ed.buf.line_of(ed.cursor());
    const bool on_line = line + 1 >= ed.buf.line_count() && !ed.has_selection();
    // Ctrl+C: what runs interrupted (a selection is copied, as anywhere).
    if (ctrl && !alt && !shift && k.key == SDLK_C && !ed.has_selection()) {
        interrupt();
        return true;
    }
    if (primary && !alt && !shift && k.key == SDLK_V) {  // pasted on the line, its lines kept (sent as one command)
        std::string text = input_.clip_get();
        u.typing = true;
        u.input.insert(u.at, text);
        u.at += text.size();
        show_line();
        return true;
    }
    if (primary || ctrl) return false;
    const bool enter = k.key == SDLK_RETURN || k.key == SDLK_KP_ENTER;
    if (enter && !on_line && line < u.lines.size() && !u.lines[line].object.empty()) {
        object_go(u.lines[line].object, u.lines[line].kind);
        return true;
    }
    if (workspace_.config().modal && !u.typing) {
        if (!enter) return false;
        u.typing = true;
        show_line();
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
        case SDLK_KP_ENTER: run_input(); return true;
        case SDLK_UP:
        case SDLK_DOWN:
            if (shift || !on_line) return false;
            if (k.key == SDLK_UP && u.hist > 0) {
                if (u.hist >= u.history.size()) u.draft = u.input;
                u.input = u.history[--u.hist];
            } else if (k.key == SDLK_DOWN && u.hist < u.history.size()) {
                u.input = ++u.hist < u.history.size() ? u.history[u.hist] : u.draft;
            }
            u.at = u.input.size();
            break;
        case SDLK_LEFT:
        case SDLK_RIGHT:
        case SDLK_HOME:
        case SDLK_END:
            if (shift || !on_line) return false;
            u.at = k.key == SDLK_HOME ? 0 : k.key == SDLK_END ? u.input.size() : k.key == SDLK_LEFT ? (alt ? word(u.at) : back(u.at)) : on(u.at);
            break;
        case SDLK_BACKSPACE: {
            const size_t from = alt ? word(u.at) : back(u.at);
            u.input.erase(from, u.at - from);
            u.at = from;
            break;
        }
        case SDLK_DELETE: u.input.erase(u.at, on(u.at) - u.at); break;
        case SDLK_TAB: complete(); return true;
        case SDLK_PAGEUP:
        case SDLK_PAGEDOWN: return false;
        default: return !alt || kPrimaryMod == SDL_KMOD_GUI;
    }
    show_line();
    return true;
}

bool TclFeature::text(const char* text) {
    if (!docs_.front_doc() || !is_tab(*docs_.front_doc())) return false;
    TclUi& u = *tclui_;
    const std::string_view t = text;
    if (workspace_.config().modal && !u.typing) {
        if (!(t == "i" || t == "a" || t == "A" || t == "I") || !input_.vim_idle()) return false;
        u.typing = true;
        if (t == "I") u.at = 0;
        if (t == "A") u.at = u.input.size();
        show_line();
        return true;
    }
    std::string s(t);
    for (char& c : s)
        if (c == '\n' || c == '\r' || c == '\t') c = ' ';
    u.input.insert(u.at, s);
    u.at += s.size();
    show_line();
    return true;
}

// "Send the lines to the Tcl console": those selected, or the cursor's line (the cursor then to the next), as one command.
void TclFeature::send_lines() {
    if (docs_.front_doc()->term || is_tab(*docs_.front_doc())) return;
    std::string code = docs_.front_selection(true);
    while (!code.empty() && (code.back() == '\n' || code.back() == ' ')) code.pop_back();
    if (code.empty()) return;
    if (!tclui_ || !tclui_->session || tclui_->session->ended()) return open(code);  // (none yet: which tool asked, and sent once it has started)
    command(code);
}

bool TclFeature::vivado() {
    if (tclui_ && tclui_->session && !tclui_->session->ended() && tclui_->tool == "Vivado" && tclui_->dir == workspace_.build_root()) return true;
    if (!may_start(0)) return false;
    layout_.focus_kept([this] { start(0); });  // (kTclTools[0]: Vivado; the keyboard back where it was)
    return tclui_ && tclui_->session && tclui_->tool == "Vivado";
}

// The running command stopped, and the session with what it has open kept:
// SIGINT, as a terminal's Ctrl+C. Vivado catches it; a program that does not
// (tclsh) would end, so what it catches is asked first, where it runs, on a
// worker.
void TclFeature::interrupt() {
    if (!tclui_ || !tclui_->session || tclui_->session->ended()) return status_.notify("No Tcl session");
    TclUi& u = *tclui_;
    const u64 id = u.running(), pid = u.session->pid();
    if (!id) return status_.notify("The Tcl session is not running a command");
    if (!pid) return status_.notify(u.tool + " is still starting: its command can be interrupted once it is up", 1);
    if (std::exchange(u.asking_stop, true)) return;
    tasks_.job([this, ui = std::weak_ptr<TclUi>(tclui_), id, pid, dir = u.dir](std::stop_token stop) -> std::function<void()> {
        std::string said;
        (void)fs_run(dir, tcl_interrupt_probe(pid), &said, 10000, stop);  // (no answer reads as kUnknown)
        return [this, ui, id, pid, takes = tcl_takes_interrupt(said) == TclInterrupt::kTakes] {
            const std::shared_ptr<TclUi> v = ui.lock();
            if (!v) return;
            v->asking_stop = false;
            if (v->session && v->session->pid() == pid) interrupt_told(id, takes);
        };
    });
}

// Whether the tool takes an interrupt known: sent, if the command still runs
// (one that has ended meanwhile is not to stop the next); a tool that would
// end is ended only by a yes.
void TclFeature::interrupt_told(u64 id, bool takes) {
    TclUi& u = *tclui_;
    // (What it has said and is not taken yet: the command's end, maybe.)
    sync();
    const auto runs = [&] { return u.session && !u.session->ended() && u.running() == id; };
    if (!runs()) return;
    if (!takes) {
        if (status_.confirm(u.tool + " cannot stop a command and go on: end its session? What it has open (a design, a checkpoint) is lost.", "End it", "Cancel", false) && runs()) end();
        return;
    }
    if (!u.session->interrupt(id)) return status_.notify("Could not interrupt " + u.tool, 1);
    if (std::exchange(u.stopped, id) != id) u.lines.push_back({"(interrupted: waiting for " + u.tool + " to stop the command)", 4, {}, {}});
    fill(false);
}

void TclFeature::end() {
    if (!tclui_ || !tclui_->session) return status_.notify("No Tcl session");
    tclui_->session->stop();
    tclui_->session.reset();
    session_gone();
    tclui_->lines.push_back({"Ended", 4, {}, {}});
    fill(false);
}

// ---------------------------------------------------------------- warm builds
//
// A Vivado build run by a task (vivado -mode batch -source build.tcl, by
// itself or from make) can run in the Tcl console's session, which has
// Vivado loaded already, in place of a fresh vivado each time
// (blit.opt.fpga.warm_build). The task's command gets a folder before its
// PATH with a stand-in `vivado` (written to blit's cache): a batch run with
// -source asks blit for the session by a file in a spool folder (the
// folder, the script, the -tclargs), then prints the build's log as blit
// writes it and ends as the build did; any other run of it, or one blit
// does not take within 5 seconds, is the real vivado's. So the task's
// terminal, its problems, its progress (buildprogress.cpp) and its results
// are as for any build.

namespace {

constexpr std::string_view kWarmVivado = R"SH(#!/bin/sh
# blit's stand-in for vivado while a task may build in the Tcl console's
# warm Vivado session (blit.opt.fpga.warm_build): a batch run with -source
# is handed to that session and its log printed as it grows; anything else
# is the real vivado's (this folder taken off the PATH).
me=$(cd "$(dirname "$0")" && pwd)
PATH=$(printf '%s' ":$PATH:" | sed "s#:$me:#:#g; s#^:##; s#:\$##")
export PATH
batch=; src=; args=; tcl=; prev=
for a in "$@"; do
    if [ -n "$tcl" ]; then args="$args$a
"; continue; fi
    case "$prev" in -mode) [ "$a" = batch ] && batch=1 ;; -source) src=$a ;; esac
    [ "$a" = -tclargs ] && tcl=1
    prev=$a
done
spool=$BLIT_VIVADO_SPOOL
if [ -z "$batch" ] || [ -z "$src" ] || [ -z "$spool" ] || [ ! -d "$spool" ]; then exec vivado "$@"; fi
job="${spool:?}/$$"
{ printf '%s\n%s\n' "$PWD" "$src"; printf '%s' "$args"; } >"$job.tmp" && mv "$job.tmp" "$job.req"
i=0
while [ ! -e "$job.log" ]; do
    sleep 0.1
    i=$((i + 1))
    if [ $i -ge 50 ] && mv "$job.req" "$job.gone" 2>/dev/null; then
        rm -f -- "$job.gone"
        echo "blit: the Tcl console's Vivado did not take the build: vivado -mode batch"
        exec vivado "$@"
    fi
done
echo "blit: building in the Tcl console's Vivado session"
off=0
while :; do
    end=0
    [ -e "$job.done" ] && end=1
    size=$(wc -c <"$job.log" | tr -d ' ')
    if [ "$size" -gt "$off" ]; then
        tail -c +$((off + 1)) "$job.log" | head -c $((size - off))
        off=$size
    fi
    [ $end = 1 ] && break
    # (blit itself gone, the process its spool is named after: nothing writes the rest)
    if ! kill -0 "${spool##*-}" 2>/dev/null && [ ! -e "$job.done" ]; then
        echo "ERROR: blit has ended, and the Vivado session with it"
        rm -f -- "$job.log"
        exit 1
    fi
    sleep 0.2
done
code=$(cat "$job.done")
rm -f -- "$job.log" "$job.done"
exit "${code:-1}"
)SH";

std::atomic<bool> g_warm_timer{false};
std::string g_warm_spool;  // (set once, before the timer starts: read on its thread)

// Whether the spool has a request in it.
bool warm_asked(const std::string& spool) {
    DIR* d = ::opendir(spool.c_str());
    if (!d) return false;
    bool any = false;
    while (const dirent* e = ::readdir(d))
        if (std::string_view(e->d_name).ends_with(".req")) any = true;
    ::closedir(d);
    return any;
}

}  // namespace

// For a task's command about to start in `dir`: the folder with the
// stand-in before its PATH and the spool in its environment, where its
// builds can use the warm session ("auto": a Vivado session is running
// here; "always": one started, where the command or the Makefile names
// vivado). False: the task runs as it is.
bool TclFeature::warm(const std::string& dir, const std::string& command, std::vector<std::string>* path_before, std::vector<std::string>* env) {
    if (workspace_.config().fpga_warm_build == "never" || is_remote(dir)) return false;
    const bool running = vivado_running();
    if (!running) {
        if (workspace_.config().fpga_warm_build != "always" || is_remote(workspace_.build_root())) return false;
        std::string make;
        const bool names = command.find("vivado") != std::string::npos ||
                           ((command.starts_with("make") || command.find(" make") != std::string::npos) && fs_read(dir + "/Makefile", &make, 1 << 20) &&
                            make.find("vivado") != std::string::npos);
        if (!names || !vivado()) return false;
    }
    std::string err, had;
    const std::string base = cache_dir() + "/vivado-warm", bin = base + "/bin", spool = base + "/spool-" + std::to_string(::getpid());
    if (!fs_mkdirs(bin, &err) || !fs_mkdirs(spool, &err)) return false;
    if (!fs_read(bin + "/vivado", &had) || had != kWarmVivado) {
        if (!fs_write(bin + "/vivado", kWarmVivado, &err)) return false;
        ::chmod((bin + "/vivado").c_str(), 0755);
    }
    path_before->push_back(bin);
    env->push_back("BLIT_VIVADO_SPOOL=" + spool);
    // (The spool looked at five times a second, on SDL's timer thread, from
    // now on: a request wakes the main loop.)
    if (!g_warm_timer.exchange(true)) {
        g_warm_spool = spool;
        SDL_AddTimer(
            200,
            [](void*, SDL_TimerID, Uint32 ms) -> Uint32 {
                if (warm_asked(g_warm_spool)) post_wake(Wake::kTcl);
                return ms;
            },
            nullptr);
    }
    return true;
}

// The spool's requests taken: each build sent to the session, its log begun.
void TclFeature::warm_take() {
    if (!g_warm_timer || !tclui_ || !tclui_->session || tclui_->session->ended()) return;
    TclUi& u = *tclui_;
    bool took = false;
    for (const FsEntry& f : fs_list(g_warm_spool)) {
        if (!f.name.ends_with(".req")) continue;
        const std::string base = g_warm_spool + "/" + f.name.substr(0, f.name.size() - 4);
        std::string req;
        if (!fs_read(base + ".req", &req)) continue;
        ::unlink((base + ".req").c_str());
        std::vector<std::string> w;
        for (size_t at = 0; at < req.size();) {
            const size_t nl = std::min(req.find('\n', at), req.size());
            w.push_back(req.substr(at, nl - at));
            at = nl + 1;
        }
        if (w.size() < 2) continue;
        FILE* log = std::fopen((base + ".log").c_str(), "w");
        if (!log) continue;
        std::string args = "list";
        for (size_t i = 2; i < w.size(); ++i) args += " " + tcl_quote(w[i]);
        // What the session had open closed first (a fresh vivado has
        // nothing open), the script sourced in the task's folder as batch
        // mode sources it, with its arguments; the session's folder after.
        const std::string cmd = "set ::blit_wd [pwd]; catch {close_design -quiet}; catch {close_project -quiet}; cd " + tcl_quote(w[0]) + "; set ::argv [" + args +
                                "]; set ::argc [llength $::argv]; set ::argv0 " + tcl_quote(w[1]) + "; puts " + tcl_quote("source " + w[1]) +
                                "; set ::blit_rc [catch {uplevel #0 [list source " + tcl_quote(w[1]) + "]} ::blit_m]; cd $::blit_wd; if {$::blit_rc} {error $::blit_m}";
        u.lines.push_back({"(a task's build: source " + w[1] + " in " + w[0] + ", its output in the task's tab)", 4, {}, {}});
        const u64 id = send(cmd, [this](const TclEvent& e) {
            if (!tclui_) return;
            const auto it = tclui_->warm.find(e.id);
            if (it == tclui_->warm.end()) return;
            const TclUi::Warm wb = it->second;
            tclui_->warm.erase(it);
            if (!e.ok) {
                std::string m = e.result;
                if (!m.starts_with("ERROR:")) m = "ERROR: " + m;
                std::fprintf(wb.log, "%s\n", m.c_str());
            }
            std::fclose(wb.log);
            std::string err;
            (void)fs_write(wb.base + ".done", e.ok ? "0\n" : "1\n", &err);  // (a marker for the log's reader)
            tclui_->lines.push_back({e.ok ? "(the build ended)" : "(the build failed)", static_cast<u8>(e.ok ? 4 : 2), {}, {}});
            fill(false);
        });
        if (!id) {
            std::fclose(log);
            ::unlink((base + ".log").c_str());
            continue;
        }
        u.warm[id] = {log, base};
        took = true;
    }
    if (took) fill(false);
}

bool TclFeature::vivado_there() const { return tclui_ && tclui_->session && !tclui_->session->ended() && tclui_->tool == "Vivado"; }
bool TclFeature::vivado_running() const { return tclui_ && tclui_->session && !tclui_->session->ended() && tclui_->tool == "Vivado" && !tclui_->session->remote(); }

bool TclFeature::busy() const { return tclui_ && !tclui_->asked.empty(); }

// Till the running command's time on show is a second on (-1: none runs).
int TclFeature::wait_ms() const {
    if (!tclui_ || !tclui_->doc) return -1;
    const u64 since = tclui_->running_since();
    if (!since) return tclui_->clock_shown >= 0 ? 0 : -1;  // (it has ended: the prompt back)
    const u64 ran = now_ns() - since;
    if (static_cast<i64>(ran / 1'000'000'000ull) != tclui_->clock_shown) return 0;
    return static_cast<int>((1'000'000'000ull - ran % 1'000'000'000ull) / 1'000'000ull) + 1;
}

std::string TclFeature::dump() const {
    if (!tclui_) return "no session";
    std::string out = tclui_->tool + (tclui_->session && !tclui_->session->ended() ? " running" : " ended");
    for (const TclUi::Said& s : tclui_->lines) out += " | " + std::string(s.style == 2 ? "!" : s.object.empty() ? "" : "@") + s.text;
    return out + " | " + (tclui_->running_since() ? tclui_->prompt : std::string("> ")) + tclui_->input;  // (while a command runs: for how long)
}

}  // namespace blit
