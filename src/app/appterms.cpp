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
#include "termtabs.hpp"

namespace blit {

struct TermsFeature::Host final : TermTabs::Host {
    TermsFeature& f;
    TermTabs tabs;

    Host(TermsFeature& feature) : f(feature), tabs(*this, feature.frame_.renderer()) {}

    TabLooks looks() override { return f.panels_.tab_looks(); }
    bool clipboard_set(const std::string& text) override {
        if (!f.workspace_.windowed()) return false;
        SDL_SetClipboardText(text.c_str());
        return true;
    }
    bool clipboard_from_program(const std::string& text) override {
        if (!f.workspace_.windowed()) return false;
        const std::string& how = f.workspace_.config().term_osc52;
        if (how == "off") return true;  // (nothing set)
        size_t chars = 0;
        for (const char c : text) chars += (static_cast<unsigned char>(c) & 0xC0) != 0x80;
        const std::string size = std::to_string(chars) + (chars == 1 ? " character" : " characters");
        if (how == "ask") {
            const bool was = f.status_.answering(true);  // (it waits for the answer: shown while presenting too)
            f.status_.notify_act("A program in the terminal wants to set the clipboard (" + size + ", terminal.osc52)", 1, "Allow", [text] { SDL_SetClipboardText(text.c_str()); });
            f.status_.answering(was);
            return true;
        }
        SDL_SetClipboardText(text.c_str());
        f.status_.notify("A program in the terminal set the clipboard (" + size + "; terminal.osc52 says whether it may)");
        return true;
    }
    bool clipboard_get(std::string* text) override {
        if (!f.workspace_.windowed()) return false;
        text->clear();
        if (char* c = SDL_GetClipboardText()) {
            *text = c;
            SDL_free(c);
        }
        return true;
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
// envFile and the environment chosen). The venv is activated after (App::term_open).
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
    if (!is_remote(root)) {  // (another machine's files are not read for a shell to start: a round trip each)
        if (cfg.term_env_preset)
            if (const std::string preset = cmake_preset_of_dir(root, cmake_active(root)); !preset.empty()) put(cmake_preset_env(root, preset));
        if (std::string text; cfg.term_env_file && fs_kind(root + "/.env") == 1 && fs_read(root + "/.env", &text, 1u << 20)) put(dotenv_parse(text, env));
    }
    if (cfg.term_env_run)
        if (const BuildTask* rc = build_.run_config(); rc && in_top && root == top) put(rc->env);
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

i64 TermsFeature::pid(u64 doc) {
    const Doc* d = docs_.find_doc(doc);
    return d && d->term ? TermTabs::pid(*d->term) : 0;
}

std::string TermsFeature::tty(u64 doc) {
    const Doc* d = docs_.find_doc(doc);
    return d && d->term ? TermTabs::tty(*d->term) : std::string();
}

// A command's program ended from here (the Run button's Stop): its tab
// stays, with what it wrote, and says it was stopped when it has ended.
void TermsFeature::stop(u64 doc, bool hard) {
    Doc* d = layout_.find_doc_any(doc);  // (the terminals' split hidden too)
    if (d && d->term) tabs().stop(*d->term, hard);
}

// ---------------------------------------------------------------- its lines as text

bool TermsFeature::lines(const Doc& d, TermLines* out) { return d.term && TermTabs::lines(*d.term, out); }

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
void TermsFeature::report_problems(u64 doc) {
    Doc* const front = docs_.front_doc();
    Doc* from = doc ? docs_.find_doc(doc) : front && front->term ? front : nullptr;
    layout_.each_split([&](Pane*, Doc& d, int, int, int, int) {
        if (!from && d.term) from = &d;
    });
    if (!from || !from->term) return status_.notify("No terminal to read a report from");
    TermLines got;
    lines(*from, &got);
    std::string dir = TermTabs::cwd_now(*from->term);
    if (dir.empty()) dir = TermTabs::folder(*from->term);
    BuildScan scan(dir);
    scan.feed(got.text);
    scan.finish();
    std::vector<BuildProblem> found = std::move(scan.found());
    if (found.empty()) return status_.notify("Nothing in " + from->title + "'s lines reads as a problem", 1);
    const size_t n = found.size();
    build_.build_given("Terminal: " + from->title, "terminal", std::move(found));
    status_.notify(std::to_string(n) + (n == 1 ? " problem" : " problems") + " from " + from->title + ", in the Problems tab");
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

// Cmd+click on a link a program put on its text: a file's (file://, on the
// machine the terminal is on) opened in a split with text; a web page's or
// mail's, by the system's opener; another kind, the same once allowed.
void TermsFeature::open_uri(const std::string& uri, const std::string& dir) {
    if (uri.starts_with("file://")) {
        const size_t slash = uri.find('/', 7);
        std::string path;
        const std::string raw = slash == std::string::npos ? std::string() : uri.substr(slash);
        for (size_t i = 0; i < raw.size(); ++i) {  // (%-escapes)
            if (raw[i] == '%' && i + 2 < raw.size() && std::isxdigit(static_cast<unsigned char>(raw[i + 1])) && std::isxdigit(static_cast<unsigned char>(raw[i + 2]))) {
                path += static_cast<char>(std::stoi(raw.substr(i + 1, 2), nullptr, 16));
                i += 2;
            } else {
                path += raw[i];
            }
        }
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
    // Any other scheme is asked about first, the whole address shown: a link
    // in untrusted output (another machine's, a file cat'ed) can hide one
    // that starts an app (smb:, vscode:, x-apple.systempreferences:) behind
    // harmless text.
    std::string scheme = uri.substr(0, uri.find(':'));
    for (char& c : scheme) c = static_cast<char>(std::tolower(static_cast<unsigned char>(c)));
    if (scheme == "http" || scheme == "https" || scheme == "mailto") return panels_.open_url(uri);
    std::string shown = uri.substr(0, 300);
    for (char& c : shown)
        if (static_cast<unsigned char>(c) < 0x20 || c == 0x7F) c = ' ';
    status_.choose("The link is not a web page's: open " + shown + (uri.size() > 300 ? "\xE2\x80\xA6" : "") + "?", {"Open it", "Cancel"}, [this, uri](int i) {
        if (i == 0) panels_.open_url(uri);
    });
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
    for (Doc* d : all())
        if (d->term.get() != &from && TermTabs::broadcasting(*d->term) && !TermTabs::ended(*d->term)) tabs().send(*d->term, bytes);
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
