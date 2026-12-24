// blit's own scripts debugged, and what they are called for listed:
//
//   - "Debug init.lua and the plugins", or F5 with one of them in front:
//     their debugger (luadebug.hpp) is given what the Debug tab asks, in this
//     process, and what it needs of the scripts' state is App's to lend
//     (ScriptAccess). A script that stops runs the window from inside its
//     call (App::script_hold, applua.cpp);
//   - "Show the scripts' events as they happen": a tab below the text with a
//     row for each event and the functions it ran, their time beside them
//     (scripttrace.hpp). It is recorded as long as the tab is open.
#include "appscriptdebug.hpp"

#include <SDL3/SDL_timer.h>

#include <algorithm>
#include <vector>

#include "doc.hpp"
#include "fsio.hpp"
#include "luadebug.hpp"
#include "scripthooks.hpp"
#include "scripttrace.hpp"

namespace blit {

namespace {
constexpr u64 kFillMs = 150;  // (the events' tab is not filled again sooner)
}

class ScriptDebugFeature::Host final : public LuaDebugHost {
public:
    explicit Host(ScriptDebugFeature& of) : f(of) {}
    std::function<void(std::string)> to;  // the Debug tab's session

    void tell(std::string message) override {
        if (to) to(std::move(message));
    }
    std::string file_of(const std::string& chunk) override { return f.scripts_.script_file_named(chunk); }
    bool read(const std::string& path, std::string* text) override { return fs_read(path, text); }
    void hooks() override { f.scripts_.script_hooks(); }
    bool can_hold(std::string* why) override { return f.scripts_.script_can_hold(why); }
    void hold() override { f.scripts_.script_hold(); }
    void let_go() override { f.scripts_.script_let_go(); }
    void run_again() override { f.scripts_.script_again(); }
    std::vector<std::pair<lua_State*, std::string>> tasks() override {
        std::vector<std::pair<lua_State*, std::string>> out;
        if (const ScriptUi* s = f.scripts_.script_ui())
            for (const auto& [co, owner] : s->tasks) out.emplace_back(co, "a task of " + (owner.empty() ? std::string("init.lua") : owner));
        std::ranges::stable_sort(out, {}, &std::pair<lua_State*, std::string>::second);
        return out;
    }
    int call(lua_State* L, int nargs, int nres) override { return f.scripts_.script_pcall(L, nargs, nres); }

private:
    ScriptDebugFeature& f;
};

struct ScriptDebugFeature::Data {
    explicit Data(ScriptDebugFeature& f) : host(f), dbg(host) {}
    Host host;
    LuaDebugger dbg;
    // The events.
    ScriptTrace trace;
    bool handled_only = false;
    u64 shown = ~u64{0}, filled_at = 0;  // (the trace's gen(), as last filled; SDL_GetTicks then)
    std::vector<ScriptTraceLine> lines;
};

ScriptDebugFeature::ScriptDebugFeature(ScriptAccess& scripts, DebugAccess& debug, BufferAccess& docs, LayoutAccess& layout, PanelHost& panels, Status& status)
    : scripts_(scripts), debug_(debug), docs_(docs), layout_(layout), panels_(panels), status_(status), d_(std::make_unique<Data>(*this)) {}
ScriptDebugFeature::~ScriptDebugFeature() = default;

// ---- the debugger

void ScriptDebugFeature::start() {
    Data& d = *d_;
    if (d.dbg.on()) return status_.notify(d.dbg.held() ? "The scripts are stopped at " + d.dbg.held_at() + " (F5 lets them go on)" : "The scripts are being debugged: a breakpoint in one stops it the next time it runs");
    if (!scripts_.script_ensure()) return status_.notify("Lua could not be started", 1);
    ScriptUi& s = *scripts_.script_ui();
    if (!s.debug) s.debug = &d.dbg, d.dbg.attach(s.L);
    debug_.debug_scripts([this](const json::Value& request) { d_->dbg.serve(request); }, [this](std::function<void(std::string)> tell) { d_->host.to = std::move(tell); });
    status_.notify("The scripts are debugged: a breakpoint (F9) in init.lua or a plugin stops it the next time it runs; Restart debugging runs them from the start");
}

// Whether a file is a script of blit's: one it has run, or one where its scripts are.
bool ScriptDebugFeature::own(const std::string& path) const {
    if (!path.ends_with(".lua")) return false;
    const ScriptUi* const s = scripts_.script_ui();
    if (path == scripts_.init_path()) return true;
    if (!s) return false;
    if (std::ranges::any_of(s->chunk_files, [&](const auto& c) { return c.second == path; })) return true;
    return (!s->config_dir.empty() && path.starts_with(s->config_dir + "/lua/")) || (!s->data_dir.empty() && path.starts_with(plugins_dir(s->data_dir) + "/"));
}

bool ScriptDebugFeature::start_here() {
    if (d_->dbg.on() || !own(docs_.front_path())) return false;
    start();
    return true;
}

// ---- the events

void ScriptDebugFeature::events_show() {
    Data& d = *d_;
    if (!scripts_.script_ensure()) return status_.notify("Lua could not be started", 1);
    layout_.dock_tab(&d.trace.tab, "Script events");
    ScriptUi& s = *scripts_.script_ui();
    if (!s.trace) {
        d.trace.clear();
        d.trace.paused = false;
        s.trace = &d.trace;
        scripts_.script_mask();
    }
    d.lines.clear();  // (at its end, as it opens)
    events_fill();
    status_.redraw();
}

void ScriptDebugFeature::events_fill() {
    Data& d = *d_;
    // (Kept at its end while the cursor is there, as a log is followed.)
    const bool end = d.lines.empty() || panels_.tab_cursor_line(d.trace.tab) + 1 >= static_cast<i64>(d.lines.size());
    ViewText t;
    scripttrace_text(&t, &d.lines, d.trace, d.handled_only);
    d.shown = d.trace.gen(), d.filled_at = SDL_GetTicks();
    panels_.view_fill(d.trace.tab, std::move(t.text), std::move(t.off), std::move(t.style), end ? static_cast<i64>(d.lines.size()) - 1 : -1, 0);
}

void ScriptDebugFeature::tick() {
    Data& d = *d_;
    ScriptUi* const s = scripts_.script_ui();
    if (!s || !s->trace) return;
    if (!panels_.tab_open(d.trace.tab)) {  // (closed: no longer recorded)
        s->trace = nullptr;
        d.trace.tab = 0;
        d.trace.clear();
        if (s->L) scripts_.script_mask();
        return;
    }
    if (d.trace.gen() != d.shown && SDL_GetTicks() >= d.filled_at + kFillMs) events_fill(), status_.redraw();
}

int ScriptDebugFeature::wait_ms() const {
    const Data& d = *d_;
    const ScriptUi* const s = scripts_.script_ui();
    if (!s || !s->trace || d.trace.gen() == d.shown) return -1;
    const u64 now = SDL_GetTicks(), at = d.filled_at + kFillMs;
    return at > now ? static_cast<int>(at - now) : 0;
}

bool ScriptDebugFeature::key(const SDL_KeyboardEvent& k) {
    Data& d = *d_;
    if (!d.trace.tab || !panels_.tab_in_front(d.trace.tab) || k.mod & (SDL_KMOD_CTRL | SDL_KMOD_ALT | SDL_KMOD_GUI | SDL_KMOD_SHIFT) || !panels_.view_keys()) return false;
    if (k.key == SDLK_P) {
        d.trace.paused = !d.trace.paused;
    } else if (k.key == SDLK_C) {
        d.trace.clear();
        d.lines.clear();
    } else if (k.key == SDLK_H) {
        d.handled_only = !d.handled_only;
        d.lines.clear();
    } else if (k.key == SDLK_RETURN || k.key == SDLK_KP_ENTER) {
        const i64 line = panels_.tab_cursor_line(d.trace.tab);
        const ScriptTraceLine at = line >= 0 && static_cast<size_t>(line) < d.lines.size() ? d.lines[static_cast<size_t>(line)] : ScriptTraceLine{};
        // (The trace may have gone on since the tab was filled: the row, by its place, only while it is as it was.)
        if (at.row < 0 || d.trace.gen() != d.shown) return false;
        const ScriptTrace::Row& r = d.trace.rows()[static_cast<size_t>(at.row)];
        if (r.hooks.empty()) return false;
        const ScriptTrace::Hook& h = r.hooks[at.hook < 0 ? 0 : static_cast<size_t>(at.hook)];
        if (h.path.empty()) return false;
        const std::string path = h.path;
        panels_.key_taken();
        debug_.debug_open_at(path, h.line ? h.line - 1 : 0, true, true, 0);
        layout_.focus_split_where([&](const Doc& front) { return front.ed.path == path; });
        status_.redraw();
        return true;
    } else {
        return false;
    }
    panels_.key_taken();
    events_fill();
    status_.redraw();
    return true;
}

std::string ScriptDebugFeature::dump() {
    const Data& d = *d_;
    if (!d.trace.tab || !panels_.tab_open(d.trace.tab)) return "no such tab";
    if (d.shown != d.trace.gen()) events_fill();
    std::string s = panels_.tab_text(d.trace.tab);
    std::ranges::replace(s, '\n', '|');
    return s;
}

}  // namespace blit
