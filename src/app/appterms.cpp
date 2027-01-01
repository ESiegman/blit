// The terminals (appterm.hpp; termtabs.hpp has what they show and are
// asked): the engine of their tabs and the rest of blit lent to it (Host);
// a new shell's environment; the serial, link and stream tabs among them;
// bytes, stops and waits; their lines, prompts, links, pastes and
// broadcasts; keys and text to the one in front. A feature of its own,
// through AppCore.
#include <SDL3/SDL.h>

#include <algorithm>
#include <cctype>
#include <functional>
#include <optional>

#include "appterm.hpp"
#include "build.hpp"
#include "buildscan.hpp"
#include "cmakeproj.hpp"
#include "config.hpp"
#include "doc.hpp"
#include "forward.hpp"
#include "fsio.hpp"
#include "keymods.hpp"
#include "linktab.hpp"
#include "projenv.hpp"
#include "remote.hpp"
#include "serialtab.hpp"
#include "termblocks.hpp"
#include "termtabs.hpp"
#include "trust.hpp"
#include "uri.hpp"

namespace blit {

void diff_text(std::string_view was, std::string_view now, std::string* text, std::vector<u32>* off, std::vector<u8>* style, i64* first);  // (apphistory.cpp)

struct TermsFeature::Host final : TermTabs::Host {
    TermsFeature& f;
    TermTabs tabs;

    Host(TermsFeature& feature) : f(feature), tabs(*this, feature.frame_.renderer()) {}

    TabLooks looks() override { return f.panels_.tab_looks(); }
    void clipboard_set(const std::string& text) override { f.input_.clip_set(text); }
    std::string clipboard_get() override { return f.input_.clip_get(); }
    void primary_set(const std::string& text) override { f.input_.primary_set(text); }
    bool primary_get(std::string* text) override { return f.input_.primary_get(text); }
    void clipboard_from_program(const std::string& text) override {
        const std::string& how = f.workspace_.config().term_osc52;
        if (how == "off") return;
        size_t chars = 0;
        for (const char c : text) chars += (static_cast<unsigned char>(c) & 0xC0) != 0x80;
        const std::string size = std::to_string(chars) + (chars == 1 ? " character" : " characters");
        if (how == "ask") {
            const bool was = f.status_.answering(true);  // (it waits for the answer: shown while presenting too)
            f.status_.notify_act("A program in the terminal wants to set the clipboard (" + size + ", terminal.osc52)", 1, "Allow", [this, text] { f.input_.clip_put(text); });
            f.status_.answering(was);
            return;
        }
        f.input_.clip_put(text);
        f.status_.notify("A program in the terminal set the clipboard (" + size + "; terminal.osc52 says whether it may)");
    }
    u64 find_key(u64 doc) override { return f.terms_.find_term_key(doc); }
    void find_lit(u64 doc, u64 first, u32 rows, u32 cols, bool alt, std::vector<TermLit>* out) override { f.terms_.find_term_lit(doc, first, rows, cols, alt, out); }
    void go_to(const std::string& path, u32 line, u32 col) override { f.docs_.go_to(path, line, col); }
    std::string map_path(const std::string& path) override { return f.debug_.path_mapped(path); }
    bool waves_open() override { return f.hdl_tools_.wave_any(); }
    bool go_to_time(const TextPlace& time) override { return f.hdl_tools_.wave_go_time(time); }
    void open_link(const std::string& uri, const std::string& dir) override { f.open_uri(uri, dir); }
    bool paste_ask(const TermView& v, const std::string& text) override {
        if (!f.workspace_.config().term_paste_confirm) return false;
        f.paste_ask(TermTabs::doc(v), text);
        return true;
    }
    void broadcast(const TermView& from, std::string_view bytes) override { f.broadcast_to(from, bytes); }
    bool command_times() override { return f.workspace_.config().term_command_times; }
    u64 fold_over() override { return static_cast<u64>(std::max(0, f.workspace_.config().term_fold_over)); }
    void broadcast_key(const TermView& from, const TermKey& k) override {
        f.each_broadcast(from, [&](TermView& to) { TermTabs::send_key(to, k); });
    }
    size_t scrollback() override { return static_cast<size_t>(f.workspace_.config().term_scrollback); }
    int predict() override { return f.workspace_.config().term_predict == "off" ? 0 : f.workspace_.config().term_predict == "on" ? 2 : 1; }
};

TermsFeature::TermsFeature(BufferAccess& docs, PanelHost& panels, TaskRunner& tasks, Status& status, Workspace& workspace, BuildAccess& build,
                           DebugAccess& debug, HdlAccess& hdl_tools, TermAccess& terms, FrameAccess& frame, LayoutAccess& layout, InputAccess& input,
                           SessionAccess& session)
    : docs_(docs), panels_(panels), tasks_(tasks), status_(status), workspace_(workspace), build_(build), debug_(debug), hdl_tools_(hdl_tools),
      terms_(terms), frame_(frame), layout_(layout), input_(input), session_(session) {}
TermsFeature::~TermsFeature() = default;

TermTabs& TermsFeature::tabs() {
    if (!host_) host_ = std::make_shared<Host>(*this);
    return host_->tabs;
}
void TermsFeature::gone() { host_.reset(); }

// What a new terminal's shell is given besides what its login shell sets,
// each later one over those before (each turned off by its setting): the
// project's environment (its .blit/env, direnv's .envrc, mise's), the
// active CMake configuration's preset's "environment", the folder's .env
// file, and the run configuration the Run button runs (its env, with its
// envFile and the environment chosen). Those the folder's own files set
// wait until the folder is trusted (trust.hpp). The venv is activated after (App::term_open).
std::vector<std::string> TermsFeature::env(const std::string& dir) {
    const Config& cfg = workspace_.config();
    std::vector<std::string> env;
    auto put = [&](const std::vector<std::string>& more) {
        for (const std::string& e : more) {
            const size_t eq = e.find('=');
            if (eq == std::string::npos || eq == 0) continue;
            std::erase_if(env, [&](const std::string& had) { return had.size() > eq && had[eq] == '=' && had.compare(0, eq, e, 0, eq) == 0; });
            env.push_back(e);
        }
    };
    if (cfg.term_env_project) put(project_env(dir, 0).vars);
    const std::string top = layout_.panel_root_dir();
    const bool in_top = !top.empty();
    const std::string root = in_top && (dir == top || dir.starts_with(top + "/")) ? top : dir;
    // (What the folder's own files set is put in once the folder is trusted, as
    // .blit/env is: until then it is left out, and said once.)
    std::vector<std::string> out;
    auto from_folder = [&](const char* what, bool may, const std::vector<std::string>& more) {
        if (more.empty()) return;
        if (may) put(more);
        else out.emplace_back(what);
    };
    if (!is_remote(root)) {  // (another machine's files are not read for a shell to start: a round trip each)
        const bool may = !folder_held_back(root);
        if (cfg.term_env_preset)
            if (const std::string preset = cmake_preset_of_dir(root, cmake_active(root)); !preset.empty()) from_folder("its CMake preset's", may, cmake_preset_env(root, preset));
        if (std::string text; cfg.term_env_file && fs_kind(root + "/.env") == 1 && fs_read(root + "/.env", &text, 1u << 20)) from_folder(".env's", may, dotenv_parse(text, env));
    }
    if (cfg.term_env_run)
        if (const BuildTask* rc = build_.run_config(); rc && in_top && root == top) from_folder("its run configuration's", !rc->foreign || folder_trusted(root), rc->env);
    if (!out.empty() && held_said_.insert(root).second) {
        std::string named;
        for (size_t i = 0; i < out.size(); ++i) named += (i == 0 ? "" : i + 1 == out.size() ? " and " : ", ") + out[i];
        status_.notify(root + " is not trusted, so its terminals start without the variables of its own files (" + named + "): \"Trust this folder\" lets them have those", 1);
    }
    return env;
}

std::shared_ptr<SerialTab> TermsFeature::serial(const Doc& d) { return d.term ? TermTabs::serial(*d.term) : nullptr; }
std::shared_ptr<LinkTab> TermsFeature::link(const Doc& d) { return d.term ? TermTabs::link(*d.term) : nullptr; }
std::shared_ptr<StreamTab> TermsFeature::stream(const Doc& d) { return d.term ? TermTabs::stream(*d.term) : nullptr; }

// Every board stream's tab, hidden ones too.
std::vector<std::pair<Doc*, std::shared_ptr<LinkTab>>> TermsFeature::links() {
    std::vector<std::pair<Doc*, std::shared_ptr<LinkTab>>> out;
    layout_.each_tab_any([&](Doc& d) {
        if (d.term)
            if (std::shared_ptr<LinkTab> l = TermTabs::link(*d.term)) out.emplace_back(&d, std::move(l));
    });
    return out;
}

// Every serial monitor's tab, hidden ones too.
std::vector<std::pair<Doc*, std::shared_ptr<SerialTab>>> TermsFeature::serials() {
    std::vector<std::pair<Doc*, std::shared_ptr<SerialTab>>> out;
    layout_.each_tab_any([&](Doc& d) {
        if (d.term)
            if (std::shared_ptr<SerialTab> s = TermTabs::serial(*d.term)) out.emplace_back(&d, std::move(s));
    });
    return out;
}

// A serial tab with work under way off the main thread that ends: line
// changes, speeds or breaks asked for and not yet done, or what came of
// them not yet said (App::busy_now, what the tests' settle waits for).
bool TermsFeature::lines_busy() {
    bool busy = false;
    layout_.each_tab_any([&](Doc& d) {
        if (d.term)
            if (const std::shared_ptr<SerialTab> s = TermTabs::serial(*d.term); s && s->busy()) busy = true;
    });
    return busy;
}

std::vector<Doc*> TermsFeature::all() {
    std::vector<Doc*> out;
    layout_.each_tab_any([&](Doc& d) {
        if (d.term) out.push_back(&d);
    });
    return out;
}

// A terminal tab by its id, in the hidden split too.
Doc* TermsFeature::doc(u64 id) {
    Doc* d = layout_.find_doc_any(id);
    return d && d->term ? d : nullptr;
}

size_t TermsFeature::busy_count() {
    size_t n = 0;
    std::string what;
    layout_.each_tab_any([&](Doc& d) {  // (one an agent keeps running there is asked about apart: remote_quit_jobs)
        if (d.term && !TermTabs::lasting(*d.term) && TermTabs::busy_with(*d.term, &what)) ++n;
    });
    return n;
}

// Bytes to a terminal's program (a serial tab's device: a file sent to it),
// as typing goes: what it takes now, the rest as it can.
void TermsFeature::send(const Doc& d, std::string_view bytes) {
    if (d.term && hardware_tab(*d.term) && !status_.hardware_armed("send to the " + (d.title.empty() ? std::string("serial port") : d.title) + " tab")) return;
    if (d.term) tabs().send(*d.term, bytes);
}

// A serial port's tab, a board's stream or a link to a device: what is sent
// or typed there goes to hardware (Status::hardware_armed).
bool TermsFeature::hardware_tab(const TermView& v) { return TermTabs::serial(v) || TermTabs::link(v) || TermTabs::stream(v); }

void TermsFeature::send_file(const Doc& d, std::string_view bytes) {
    if (d.term && status_.hardware_armed("send a file to the serial port")) TermTabs::send_file(*d.term, bytes);
}

bool TermsFeature::send_paced(const Doc& d, const std::string& name, std::string_view text, const LineWait& wait) {
    return !d.term || !TermTabs::serial(*d.term) || !status_.hardware_armed("send a file to the serial port") || TermTabs::send_lines(*d.term, name, text, wait);
}

size_t TermsFeature::file_stop(const Doc& d) { return d.term ? TermTabs::file_stop(*d.term) : 0; }

// (One in the hidden terminals' split too, as with stop: its program runs all the same.)
i64 TermsFeature::pid(u64 doc_id) {
    const Doc* d = doc(doc_id);
    return d ? TermTabs::pid(*d->term) : 0;
}

std::string TermsFeature::tty(u64 doc_id) {
    const Doc* d = doc(doc_id);
    return d ? TermTabs::tty(*d->term) : std::string();
}

void TermsFeature::let_go(u64 doc_id) {
    if (const Doc* d = doc(doc_id)) TermTabs::let_go(*d->term);
}

// A command's program ended from here (the Run button's Stop): its tab
// stays, with what it wrote, and says it was stopped when it has ended.
void TermsFeature::stop(u64 doc, bool hard) {
    Doc* d = layout_.find_doc_any(doc);  // (the terminals' split hidden too)
    if (d && d->term) tabs().stop(*d->term, hard);
}

// ---------------------------------------------------------------- its lines as text

bool TermsFeature::lines(const Doc& d, TermLines* out, size_t most) { return d.term && TermTabs::lines(*d.term, out, most); }

void TermsFeature::view_line(const Doc& d, u64 line) {
    if (!d.term) return;
    TermTabs::view_line(*d.term, line);
    status_.redraw();
}

// For the tests' driver: a terminal tab's screen, as JSON members (its
// size, its rows as text), after a comma.
std::string TermsFeature::state_json(const Doc& d) { return d.term ? TermTabs::state_json(*d.term) : std::string(); }

// The terminal in front (else one on show) as a tab of text: what it
// keeps as it is now, for reading, Vim's keys and all. (Taken once: it does
// not follow the terminal.)
void TermsFeature::lines_tab() {
    Doc* const front = docs_.front_doc();
    Doc* from = front && front->term ? front : nullptr;
    layout_.each_split([&](Pane*, Doc& d, int, int, int, int) {
        if (!from && d.term) from = &d;
    });
    if (!from) return status_.notify("No terminal to take the lines of");
    TermLines got;
    lines(*from, &got);
    const std::string title = from->title + " (lines)";
    Doc* d = layout_.new_doc_after(front->id);
    if (!d) return;
    d->title = title;
    d->read_only = true;
    d->ed.open_bytes({}, got.text);
    d->ed.mark_saved();
    d->ed.move_to(d->ed.buf.line_start(d->ed.buf.line_count() - 1), false);  // (at the last line, as the terminal is at its bottom)
    docs_.show_doc(d->id);
    panels_.panel_focus(false);
    docs_.cursor_shown();
    status_.redraw();
}

// "Read the terminal's report as problems": what the terminal in front (or
// the one given) printed, read as a build's output is (a sanitizer's
// report, its stacks; a compiler's errors), into the Problems tab under its
// name, in place of what it gave before.
void TermsFeature::report_problems(u64 id) {
    Doc* const front = docs_.front_doc();
    Doc* from = id ? doc(id) : front && front->term ? front : nullptr;  // (the one given, in the hidden split too, or none: never another's)
    layout_.each_split([&](Pane*, Doc& d, int, int, int, int) {
        if (!from && !id && d.term) from = &d;
    });
    if (!from || !from->term) return status_.notify("No terminal to read a report from");
    TermLines got;
    lines(*from, &got);
    std::string dir = TermTabs::cwd_now(*from->term);
    if (dir.empty()) dir = TermTabs::folder(*from->term);
    // (On another machine, on a worker: a file MATLAB's errors may name is looked for there.)
    const bool there = is_remote(dir);
    auto read = [there, dir = std::move(dir), text = std::move(got.text)] {
        BuildScan scan = there ? BuildScan(dir) : BuildScan(dir, [](const std::string& p) { return fs_kind(p) == 1; });
        if (there) scan.look_with([](const std::string& p) { return fs_kind(p) == 1; });
        scan.feed(text);
        scan.finish();
        return std::move(scan.found());
    };
    auto give = [this, title = from->title](std::vector<BuildProblem> found) {
        if (found.empty()) return status_.notify("Nothing in " + title + "'s lines reads as a problem", 1);
        const size_t n = found.size();
        build_.build_given("Terminal: " + title, "terminal", std::move(found));
        status_.notify(std::to_string(n) + (n == 1 ? " problem" : " problems") + " from " + title + ", in the Problems tab");
    };
    if (!there) return give(read());
    tasks_.remote_errand([read, give](std::stop_token) -> std::function<void()> { return [give, found = read()] { give(found); }; });
}

// ---------------------------------------------------------------- its shell's commands

void TermsFeature::prompt(int by) {
    Doc* const d = docs_.front_doc();
    if (!d->term) return status_.notify("The prompts are a terminal's: none is in front");
    std::string why;
    if (!TermTabs::prompt_step(*d->term, by, &why) && !why.empty()) status_.notify(why);
    status_.redraw();
}

void TermsFeature::select_output() {
    Doc* const d = docs_.front_doc();
    if (!d->term) return status_.notify("A command's output is a terminal's: none is in front");
    std::string why;
    if (!TermTabs::select_output(*d->term, &why)) status_.notify(why);
    status_.redraw();
}

// ---------------------------------------------------------------- its commands as blocks

// The terminal in front, else the one last used, brought to the front; null (said) where none is open.
TermView* TermsFeature::asked_terminal() {
    Doc* const d = terms_.term_front_or_last();
    if (!d) status_.notify("A command's output is a terminal's: none is open");
    return d ? d->term.get() : nullptr;
}

void TermsFeature::fold() {
    TermView* const v = asked_terminal();
    std::string why;
    if (v && !TermTabs::fold(*v, &why)) status_.notify(why);
    status_.redraw();
}

void TermsFeature::fold_long() {
    TermView* const v = asked_terminal();
    if (!v) return;
    const u64 over = host_->fold_over(), n = TermTabs::fold_long(*v, over);
    status_.notify(n ? "Folded " + std::to_string(n) + (n == 1 ? " output" : " outputs")
                     : "No output to fold is longer than " + (over ? std::to_string(over) + " lines (terminal.fold_over)" : std::string("the terminal")));
    status_.redraw();
}

void TermsFeature::unfold_all() {
    TermView* const v = asked_terminal();
    if (v && !TermTabs::unfold_all(*v)) status_.notify("No output is folded in this terminal");
    status_.redraw();
}

namespace {

// A command's line as a title has it: its first line, not too long.
std::string title_of(const std::string& line) {
    const size_t nl = line.find('\n');
    if (line.empty()) return "command";
    return text_cut(line.substr(0, nl), 40) + (nl != std::string::npos && nl <= 40 ? "\xE2\x80\xA6" : "");
}

}  // namespace

void TermsFeature::filter() {
    TermView* const v = asked_terminal();
    if (!v) return;
    TermBlock b;
    std::string why;
    if (!TermTabs::block(*v, &b, &why)) return status_.notify(why);
    if (b.text.empty()) return status_.notify("That command printed nothing");
    filter_ask(TermTabs::doc(*v), b.id, b.filter, {});
}

// What the lines shown of a command are to have, asked; `wrong`: why the one typed is no filter.
void TermsFeature::filter_ask(u64 doc_id, u64 command, const std::string& typed, const std::string& wrong) {
    status_.ask("Lines with (a text, /pattern/, error and not size=0)", typed, [this, doc_id, command](const std::string& s) {
        Doc* const d = doc(doc_id);
        std::string why;
        if (!s.empty() && !TermFilter::make(s, &why)) return filter_ask(doc_id, command, s, why);
        if (d && !TermTabs::filter(*d->term, command, s, &why)) status_.notify(why, 1);
        status_.redraw();
    });
    if (!wrong.empty()) status_.find_ask_footer(wrong, true);
}

// A read-only tab titled `title`, shown in a split with text (one made
// beside the terminal, where every split has a terminal in front), the
// keyboard left where it is.
Doc* TermsFeature::tab_aside(const std::string& title) {
    Pane* into = nullptr;
    for (const auto& [split, front] : layout_.front_splits())
        if (!into && !front->term && split != layout_.dock_pane()) into = split;
    Doc* const d = into ? layout_.new_doc_in(into) : layout_.new_doc_beside();
    if (!d) return nullptr;
    d->title = title;
    d->read_only = true;
    return d;
}

void TermsFeature::pin() {
    TermView* const v = asked_terminal();
    if (!v) return;
    TermBlock b;
    std::string why;
    if (!TermTabs::block(*v, &b, &why)) return status_.notify(why);
    if (b.text.empty()) return status_.notify("That command printed nothing");
    std::erase_if(pins_, [&](const Pinned& p) { return !layout_.find_doc_any(p.doc); });
    const std::string name = title_of(b.line);
    const auto had = std::ranges::count(pins_, b.line, &Pinned::line);
    Doc* const d = tab_aside("Pinned: " + name + (had ? " (" + std::to_string(had + 1) + ")" : ""));
    if (!d) return;
    d->ed.open_bytes({}, b.text);
    d->ed.mark_saved();
    pins_.push_back({d->id, TermTabs::doc(*v), b.id, 0, b.line});
    status_.notify("Pinned what " + name + " printed" + (b.running ? " so far" : b.took_ns ? " (it took " + term_took_text(b.took_ns) + ")" : "") + (b.cut ? "; its start has gone from the history (terminal.scrollback)" : "") +
                   ": run it again, then Compare the command's output with the pinned one");
    status_.redraw();
}

// The pin: the one in front, else the last one of the same command, else
// the last. What it is compared with: the command asked about, if that is
// another run of it; else the last other run of it; else (another command
// altogether, gone to) the command asked about.
void TermsFeature::compare_pinned() {
    std::erase_if(pins_, [&](const Pinned& p) { return !layout_.find_doc_any(p.doc); });
    if (pins_.empty()) return status_.notify("No output is pinned: Pin the command's output first");
    const u64 front = docs_.front_id();
    TermView* const v = asked_terminal();
    if (!v) return;
    TermBlock b;
    std::string why;
    if (!TermTabs::block(*v, &b, &why)) return status_.notify(why);
    size_t at = pins_.size();
    for (size_t i = pins_.size(); i-- > 0 && at == pins_.size();)
        if (pins_[i].doc == front || pins_[i].diff == front) at = i;
    for (size_t i = pins_.size(); i-- > 0 && at == pins_.size();)
        if (pins_[i].line == b.line) at = i;
    if (at == pins_.size()) at = pins_.size() - 1;
    Pinned& p = pins_[at];
    const u64 here = TermTabs::doc(*v), own = p.term == here ? p.id : 0;
    if (b.line != p.line || b.id == own)
        if (TermBlock again; TermTabs::block_like(*v, p.line, own, &again)) b = std::move(again);
    if (b.id == own && own) return status_.notify(title_of(p.line) + " has not run again in this terminal since it was pinned");
    const Doc* const was = layout_.find_doc_any(p.doc);
    if (!was) return;
    const std::string name = title_of(b.line), old = was->ed.buf.text(0, was->ed.buf.size());
    const std::string took = b.took_ns ? " (it took " + term_took_text(b.took_ns) + ")" : std::string();
    if (old == b.text) return status_.notify("The same as pinned, line for line: " + name + took);
    std::string text;
    std::vector<u32> off;
    std::vector<u8> style;
    i64 first = 0;
    diff_text(old, b.text, &text, &off, &style, &first);
    const std::string title = name + " (against the pinned)";
    Doc* tab = p.diff ? layout_.find_doc_any(p.diff) : nullptr;
    if (!tab) tab = tab_aside(title);
    if (!tab) return;
    tab->title = title;
    p.diff = tab->id;
    panels_.view_fill(tab->id, std::move(text), std::move(off), std::move(style), std::max<i64>(0, first), 0);
    layout_.tab_revealed(tab->id);
    frame_.theme_pick();
    if (b.running || b.cut) status_.notify(b.running ? name + " is still running: compared with what it has printed so far" : "The start of what " + name + " printed has gone from the history (terminal.scrollback)");
    status_.redraw();
}

// Cmd+click on a link a program put on its text: a file's (file://, on the
// machine the terminal is on) opened in a split with text; a web page's or
// mail's, by the system's opener; another kind, the same once allowed.
void TermsFeature::open_uri(const std::string& uri, const std::string& dir) {
    if (uri.starts_with("file://")) {
        std::string path = file_uri_path(uri);
        if (path.empty()) return;
        std::string host, there;
        if (split_remote(dir, &host, &there)) path = dir.substr(0, dir.size() - there.size()) + path;
        docs_.go_to(path, 0, 0);
        return;
    }
    // A local address on another machine (a server run in a terminal there):
    // reached here first, then opened at the forward's port.
    if (std::string host, there; split_remote(dir, &host, &there) && (uri.starts_with("http://") || uri.starts_with("https://")))
        if (const std::vector<PrintedPort> ports = blit::ports_printed(uri); ports.size() == 1 && uri.find(ports[0].url) == 0 && !ports[0].url.empty())
            return session_.forward_browse(host, ports[0].port, uri);
    panels_.open_link_outside(uri);
}

// ---------------------------------------------------------------- pasting, broadcasting

// Several lines pasted into a shell that would run each as it comes: asked
// first, as a list to choose from (the paste waits; nothing else does).
void TermsFeature::paste_ask(u64 id, const std::string& text) {
    std::string_view body = text;
    while (!body.empty() && (body.back() == '\n' || body.back() == '\r')) body.remove_suffix(1);
    const size_t n = static_cast<size_t>(std::ranges::count(body, '\n')) + 1;
    std::vector<std::string> items = {"Paste the " + std::to_string(n) + " lines", "Paste them as one line", "Cancel"};
    status_.choose("Paste " + std::to_string(n) + " lines into the terminal? Each runs as it comes", std::move(items), [this, id, text](int i) {
        Doc* d = doc(id);
        if (!d || (i != 0 && i != 1)) return;
        std::string t = text;
        if (i == 1) {  // (one line: the line breaks as spaces, none at the end)
            while (!t.empty() && (t.back() == '\n' || t.back() == '\r')) t.pop_back();
            std::string one;
            for (size_t k = 0; k < t.size(); ++k) {
                if (t[k] == '\r' && k + 1 < t.size() && t[k + 1] == '\n') continue;
                one += t[k] == '\n' || t[k] == '\r' ? ' ' : t[k];
            }
            t = std::move(one);
        }
        tabs().paste_text(*d->term, t);
        status_.redraw();
    });
}

void TermsFeature::broadcast(int how) {
    auto shell = [](const TermView& v) { return !TermTabs::ended(v) && !TermTabs::keep(v) && !TermTabs::follow(v) && !TermTabs::stream(v); };
    if (how == 0) {
        Doc* d = terms_.term_front_or_last();
        if (!d) return status_.notify("Broadcasting is a terminal's: none is open");
        TermView& v = *d->term;
        TermTabs::set_broadcast(v, !TermTabs::broadcasting(v));
    } else {
        for (Doc* d : all()) TermTabs::set_broadcast(*d->term, how > 0 && shell(*d->term));
    }
    size_t n = 0;
    for (Doc* d : all()) n += TermTabs::broadcasting(*d->term) ? 1 : 0;
    status_.notify(n == 0 ? std::string("No terminal broadcasts what is typed")
                 : n == 1 ? std::string("Typing broadcast: 1 terminal (turn it on in another to type into both)")
                          : "Typing broadcast to " + std::to_string(n) + " terminals");
    status_.redraw();
}

void TermsFeature::broadcast_to(const TermView& from, std::string_view bytes) {
    each_broadcast(from, [&](TermView& to) { tabs().send(to, bytes); });
}

// The terminals that what is typed in `from` goes to as well: one that is
// hardware's only where typing there itself would (hardware_tab).
void TermsFeature::each_broadcast(const TermView& from, const std::function<void(TermView&)>& to) {
    std::optional<bool> armed;
    for (Doc* d : all()) {
        TermView& v = *d->term;
        if (&v == &from || !TermTabs::broadcasting(v) || TermTabs::ended(v)) continue;
        if (hardware_tab(v)) {
            if (!armed) armed = status_.hardware_armed("type into a serial port");
            if (!*armed) continue;
        }
        to(v);
    }
    status_.redraw();
}

// ---------------------------------------------------------------- keys and text

bool TermsFeature::key(const SDL_KeyboardEvent& k) {
    Doc* const d = docs_.front_doc();
    if (!d->term) return false;
    if (hardware_tab(*d->term) && !status_.hardware_armed("type into a serial port")) return true;
    switch (tabs().key(*d->term, k, input_.command_sending())) {
        case TermTabs::Key::kNotMine: return false;
        case TermTabs::Key::kTook: return true;
        case TermTabs::Key::kChanged: status_.redraw(); return true;
        case TermTabs::Key::kTookKey: drop_text_ = true; return true;
    }
    return false;
}

bool TermsFeature::spare_key(const SDL_KeyboardEvent& k) {
    Doc* const d = docs_.front_doc();
    if (!d->term || !tabs().spare_key(*d->term, k)) return false;
    drop_text_ = true;
    status_.redraw();
    return true;
}

// (Whichever is in front by now: the one told of its press knows it.)
void TermsFeature::key_up(const SDL_KeyboardEvent& k) {
    if (!host_) return;
    for (Doc* d : all()) tabs().key_up(*d->term, k);
}

bool TermsFeature::text(const char* text) {
    if (drop_text_) {  // (a key the terminal took as itself, or Ctrl+`: its text is not typed, wherever the keyboard went)
        drop_text_ = false;
        return true;
    }
    Doc* const d = docs_.front_doc();
    if (!d->term) return false;
    if (hardware_tab(*d->term) && !status_.hardware_armed("type into a serial port")) return true;
    if (tabs().text(*d->term, text)) status_.redraw();
    if (TermTabs::guessing(*d->term)) guess_due_ns_ = now_ns() + 1'600'000'000ull;  // (a frame then: guesses with no echo go)
    return true;
}

int TermsFeature::guess_wait_ms() const {
    if (!guess_due_ns_) return -1;
    const u64 now = now_ns();
    return guess_due_ns_ <= now ? 0 : static_cast<int>((guess_due_ns_ - now) / 1'000'000 + 1);
}

// ---------------------------------------------------------------- for the tests

// The screen of the terminal in front, its non-empty rows joined by "|", and the cursor.
std::string TermsFeature::dump() {
    Doc* const d = docs_.front_doc();
    return d->term ? tabs().dump(*d->term) : "no terminal";
}

std::string TermsFeature::drawn_dump() {
    Doc* const d = docs_.front_doc();
    return d->term ? TermTabs::drawn_dump(*d->term) : "no terminal";
}

std::string TermsFeature::dim_dump() {
    Doc* const d = docs_.front_doc();
    return d->term ? TermTabs::dim_dump(*d->term) : "no terminal";
}

std::string TermsFeature::blocks_dump() {
    Doc* const d = docs_.front_doc();
    return d->term ? tabs().blocks_dump(*d->term) : "no terminal";
}

std::string TermsFeature::marks_dump() {
    Doc* const d = docs_.front_doc();
    return d->term ? TermTabs::marks_dump(*d->term) : "no terminal";
}

// Waits (10 s at most) until the screen of the terminal in front shows this text.
bool TermsFeature::wait(const std::string& text) {
    Doc* const d = docs_.front_doc();
    if (!d->term) return false;
    const std::shared_ptr<TermView> v = d->term;
    return tasks_.settle_until([&] { return TermTabs::shows(*v, text); }, 10'000);
}

bool TermsFeature::wait_last(const std::string& text) {
    Doc* const d = docs_.front_doc();
    if (!d->term) return false;
    const std::shared_ptr<TermView> v = d->term;
    return tasks_.settle_until([&] { return TermTabs::last_row_is(*v, text); }, 10'000);
}

// The tests: the program in the foreground of the terminal in front (the
// one its keys go to, past its shell) is `text` (its words begin so): a
// Ctrl+C typed then is that program's, not the shell's still starting it.
bool TermsFeature::wait_front(const std::string& text) {
    Doc* const d = docs_.front_doc();
    if (!d->term) return false;
    const std::shared_ptr<TermView> v = d->term;
    return tasks_.settle_until(
        [&] {
            std::string what;
            return TermTabs::busy_with(*v, &what) && what.starts_with(text);
        },
        10'000);
}

// The tests: no guess left in the terminal in front (predictive echo):
// each echoed, or gone with none in time (three times the last echo's
// time, which on a busy machine is more than any fixed wait allows for).
bool TermsFeature::wait_unguessed() {
    Doc* const d = docs_.front_doc();
    if (!d->term) return false;
    const std::shared_ptr<TermView> v = d->term;
    return tasks_.settle_until([&] { return !TermTabs::guessing(*v); }, 30'000);
}

std::vector<TermView*> TermsFeature::on_show() {
    std::vector<TermView*> out;
    layout_.each_split([&](Pane*, Doc& d, int, int, int, int) {
        if (d.term) out.push_back(d.term.get());
    });
    return out;
}

// Cmd+click on the first place this text shows in a terminal on show (in
// front in its split), its first letter, as a real click would be: on the
// screen, else in the history, scrolled to the top of the view. A new size
// held while it settles (termtabs.cpp's layout) is waited for first: the
// lines are where they are once it has, as a person sees them.
bool TermsFeature::click_text(const std::string& text) {
    tasks_.settle_until([&] { return !tabs().held_until(); }, 2'000);
    const float density = frame_.density();
    for (TermView* const v : on_show()) {
        float x = 0, y = 0;
        if (!tabs().text_at(*v, text, &x, &y)) continue;
        SDL_Event e{};
        e.type = SDL_EVENT_MOUSE_BUTTON_DOWN;
        e.button.button = SDL_BUTTON_LEFT;
        e.button.clicks = 1;
        e.button.x = x / density;
        e.button.y = y / density;
        const SDL_Keymod was = SDL_GetModState();
        SDL_SetModState(kPrimaryMod);
        input_.handle_event(e);
        e.type = SDL_EVENT_MOUSE_BUTTON_UP;
        input_.handle_event(e);
        SDL_SetModState(was);
        return true;
    }
    return false;
}

}  // namespace blit
