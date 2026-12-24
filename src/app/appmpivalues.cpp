// A variable compared across the MPI ranks (appmpivalues.hpp). The ranks
// are the debugger's sessions ("Debug each MPI rank" attaches one to each);
// those paused answer, in the frame of the function that is shown. The tab
// is in the dock below the text, as the debugger's other views are.
#include "appmpivalues.hpp"

#include <SDL3/SDL_timer.h>
#include <unistd.h>

#include <algorithm>
#include <functional>
#include <utility>
#include <vector>

#include "appdebug.hpp"
#include "debugger.hpp"
#include "doc.hpp"
#include "mpivalues.hpp"
#include "strutil.hpp"
#include "viewtext.hpp"

namespace blit {

namespace {
constexpr u64 kSettleMs = 120;  // (ranks stop one after another: read once they have)
constexpr const char* kNone = "No MPI rank is being debugged: \"Debug each MPI rank\" attaches to those running";
}  // namespace

struct MpiValuesFeature::Data {
    std::string expr;
    u64 tab = 0, asked = 0;  // (asked: which reading an answer is to)
    int reads = 0;           // (of this expression)
    std::string key, seen;   // (the stops read at; those last seen, and since when)
    u64 seen_at = 0;
    bool changed = false;    // (an answer has come that the tab does not show)
    std::vector<RankValue> of;
    std::vector<int> line_rank;
};

MpiValuesFeature::MpiValuesFeature(DebugFeature& debugging, BufferAccess& docs, PanelHost& panels, Status& status, DebugAccess& debug, LayoutAccess& layout, NotebookAccess& notebooks)
    : debugging_(debugging), docs_(docs), panels_(panels), status_(status), debug_(debug), layout_(layout), notebooks_(notebooks), d_(std::make_unique<Data>()) {}
MpiValuesFeature::~MpiValuesFeature() = default;

void MpiValuesFeature::ask() {
    if (!debugging_.made() || !debugging_.dbg().debug_running()) return status_.notify(kNone);
    const std::string start = docs_.front_id() == d_->tab ? std::string() : notebooks_.nb_expr_at_cursor();
    status_.ask("Compare across the MPI ranks (an expression)", start.empty() ? d_->expr : start, [this](const std::string& typed) {
        const std::string_view expr = str_trim(typed);
        if (expr.empty()) return;
        d_->expr = expr, d_->reads = 0;
        layout_.dock_tab(&d_->tab, "Across the ranks");
        read();
    });
}

void MpiValuesFeature::read() {
    Data& d = *d_;
    Debugger& dbg = debugging_.dbg();
    d.key = d.seen = dbg.debug_ranks_key();
    const u64 asked = ++d.asked;
    ++d.reads;
    d.of = dbg.debug_ask_ranks(d.expr, [this, asked](size_t i, RankValue v) {
        if (asked != d_->asked || i >= d_->of.size()) return;
        d_->of[i] = std::move(v), d_->changed = true;
        status_.redraw();
    });
    fill();
}

void MpiValuesFeature::fill() {
    Data& d = *d_;
    d.changed = false;
    ViewText t;
    if (d.of.empty()) {
        t.put(d.expr, 3), t.end(), t.end(), t.put(kNone, 4), t.end();
        d.line_rank.assign(3, -1);
    } else {
        ranks_values_text(&t, &d.line_rank, d.expr, d.of);
        t.end(), t.put("e another expression \xC2\xB7 Enter the rank's own place \xC2\xB7 p pause every rank \xC2\xB7 c continue every rank", 4), t.end();
    }
    debug_.view_faults(d.tab);
    panels_.view_fill(d.tab, std::move(t.text), std::move(t.off), std::move(t.style), -1, 0);
}

int MpiValuesFeature::wait_ms() const {
    const Data& d = *d_;
    if (!d.tab || !debugging_.made()) return -1;
    if (d.changed) return 0;
    if (d.seen == d.key) return -1;
    const u64 now = SDL_GetTicks(), at = d.seen_at + kSettleMs;
    return at > now ? static_cast<int>(at - now) : 0;
}

void MpiValuesFeature::tick() {
    Data& d = *d_;
    if (!d.tab || !debugging_.made()) return;
    if (!panels_.tab_open(d.tab)) return void(d.tab = 0);
    if (const std::string now = debugging_.dbg().debug_ranks_key(); now != d.seen) d.seen = now, d.seen_at = SDL_GetTicks();
    if (wait_ms() != 0) return;
    if (d.seen != d.key) read();
    else fill();
    status_.redraw();
}

void MpiValuesFeature::pause() {
    if (!debugging_.made() || !debugging_.dbg().debug_running()) return status_.notify(kNone);
    debugging_.dbg().debug_ranks_all("pause");
}

void MpiValuesFeature::go_on() {
    if (!debugging_.made() || !debugging_.dbg().debug_running()) return status_.notify(kNone);
    debugging_.dbg().debug_ranks_all("continue");
}

bool MpiValuesFeature::key(const SDL_KeyboardEvent& k) {
    Data& d = *d_;
    if (!d.tab || !panels_.tab_in_front(d.tab) || k.mod & (SDL_KMOD_CTRL | SDL_KMOD_ALT | SDL_KMOD_GUI | SDL_KMOD_SHIFT) || !panels_.view_keys()) return false;
    std::function<void()> go;
    if (k.key == SDLK_E) go = [this] { ask(); };
    if (k.key == SDLK_P) go = [this] { pause(); };
    if (k.key == SDLK_C) go = [this] { go_on(); };
    if (k.key == SDLK_RETURN || k.key == SDLK_KP_ENTER) {
        const i64 line = panels_.tab_cursor_line(d.tab);
        const int at = line >= 0 && static_cast<size_t>(line) < d.line_rank.size() ? d.line_rank[static_cast<size_t>(line)] : -1;
        if (at < 0) return false;
        const RankValue& v = d.of[static_cast<size_t>(at)];
        if (!v.line || v.path.empty()) return false;
        go = [this, path = v.path, to = v.line] { debug_.debug_open_at(path, to - 1, true, true, 0); };
    }
    if (!go) return false;
    panels_.key_taken();
    go();
    status_.redraw();
    return true;
}

std::string MpiValuesFeature::dump() const {
    std::string s = d_->tab && panels_.tab_open(d_->tab) ? panels_.tab_text(d_->tab) : "no such tab";
    std::ranges::replace(s, '\n', '|');
    return (d_->reads > 1 ? "read again: " : "") + s;
}

}  // namespace blit
