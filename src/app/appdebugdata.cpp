// The debugger's data views:
//
//   - "Show the vector registers": the CPU's, of the frame chosen, as lanes
//     of a type chosen there (vecregs.hpp), read at each stop;
//   - "Show what the log points say": a row for each time one was reached
//     (logpoints.hpp), and "Plot the log points' numbers" the values in
//     their messages as curves, drawn on as they come;
//   - "Record the order threads take locks", and the page of it with the
//     deadlocks that order makes possible (lockorder.hpp).
#include <SDL3/SDL_timer.h>

#include <algorithm>
#include <map>
#include <utility>
#include <vector>

#include "appdebug.hpp"
#include "appdebugdata.hpp"
#include "apptable.hpp"
#include "debugger.hpp"
#include "doc.hpp"
#include "floatscope.hpp"
#include "fsio.hpp"
#include "lockorder.hpp"
#include "logpoints.hpp"
#include "numbuf.hpp"
#include "numformat.hpp"
#include "strutil.hpp"
#include "valuedecode.hpp"
#include "vecregs.hpp"

namespace blit {

namespace {

constexpr u64 kFillMs = 200, kPlotMs = 250;  // (a tab that follows a running program: not filled again sooner)
constexpr size_t kLogRows = 5000;            // (the newest shown)

}  // namespace

struct DebugDataFeature::Data {
    // The vector registers.
    u64 vec_tab = 0;
    std::string vec_key;  // (the stop, thread and frame they were asked for)
    bool vec_asked = false;
    VecRegs regs;
    std::string regs_why, regs_where, lanes = "f32", bank;
    size_t lane_size = 0;  // (bytes, as the tab has them)
    struct Seen {
        u64 stop = 0;
        std::map<std::string, std::string> now, before;  // (by register: at the stop last seen, and at the one before)
    };
    std::map<std::string, Seen> seen;  // (by thread and frame)
    std::vector<VecCell> cells;          // (where each lane is in the tab's text)
    std::string regs_call, regs_marked;  // (the frame they are of; what the tab has in the accent: the tests')

    // The log points.
    u64 log_tab = 0, plot_tab = 0;
    std::pair<u64, size_t> log_shown{~u64{0}, 0}, plot_shown{~u64{0}, 0};  // (LogBook's count and size, as last filled)
    u64 log_at = 0, plot_at = 0;                                          // (SDL_GetTicks then)
    u32 only = 0;
    bool plot_wanted = false;
    size_t plotted = 0;  // (hits)
    std::vector<i64> line_hit;
    std::vector<u32> line_point;  // (each line's log point, 0 none)

    // The locks.
    std::shared_ptr<const LockRecord> locks;
    size_t locks_size = 0;
    std::string locks_state, locks_path;  // (locks_path: its page, once it was shown)
    size_t cycles_told = 0;
    bool now_told = false;
};

DebugDataFeature::DebugDataFeature(DebugFeature& debugging, TableFeature& tables, BufferAccess& docs, PanelHost& panels, Status& status, Workspace& workspace,
                                   DebugAccess& debug, SessionAccess& session, LayoutAccess& layout)
    : debugging_(debugging), tables_(tables), docs_(docs), panels_(panels), status_(status), workspace_(workspace), debug_(debug), session_(session),
      layout_(layout), d_(std::make_unique<Data>()) {}
DebugDataFeature::~DebugDataFeature() = default;

// Work done from the split of the text, where the keyboard is in the dock
// below it: what it opens is above. The keyboard stays.
void DebugDataFeature::from_text(const std::function<void()>& work) {
    layout_.focus_kept([&] {
        if (Pane* const dock = layout_.dock_pane(); dock && layout_.tab_split(docs_.front_id()) == dock)
            for (const auto& [split, front] : layout_.front_splits())
                if (split != dock && !layout_.split_floating(split)) {
                    layout_.split_lend(split);
                    break;
                }
        work();
    });
}

// ---- the vector registers

// (In the dock below the text, as the Log points: a stop's source is shown over them.)
void DebugDataFeature::vectors_show() {
    layout_.dock_tab(&d_->vec_tab, "Vector registers");
    d_->vec_key.clear();
    vectors_fill();
    vectors_ask();
}

// Asked for once a stop, thread and frame; what a stop since has made out of date is passed over.
void DebugDataFeature::vectors_ask() {
    Data& d = *d_;
    const std::string call = debugging_.dbg().debug_where_key();
    if (call.empty() || d.vec_asked) return;
    const u64 stop = debugging_.stops();
    const std::string key = std::to_string(stop) + " " + call;
    if (key == d.vec_key) return;
    d.vec_key = key, d.vec_asked = true;
    debugging_.dbg().debug_vector_registers([this, call, stop, where = debugging_.dbg().debug_where()](VecRegs regs, std::string why) {
        Data& e = *d_;
        e.vec_asked = false;
        if (std::to_string(debugging_.stops()) + " " + debugging_.dbg().debug_where_key() != e.vec_key) return status_.redraw();  // (tick() asks again)
        e.regs = std::move(regs), e.regs_why = std::move(why), e.regs_where = where, e.regs_call = call;
        if (e.seen.size() > 256) e.seen.clear();
        Data::Seen& s = e.seen[call];
        if (s.stop != stop) s.before = std::exchange(s.now, {}), s.stop = stop;
        s.now.clear();
        for (const VecReg& r : e.regs.regs) s.now[r.name] = r.bytes;
        vectors_fill();
        status_.redraw();
    });
}

void DebugDataFeature::vectors_fill() {
    Data& d = *d_;
    ViewText t;
    const std::vector<VecBank> banks = vec_banks(d.regs);
    d.cells.clear();
    if (banks.empty()) {
        t.put("Vector registers", 3), t.end(), t.end();
        t.put(!d.regs_why.empty() ? d.regs_why : "They are read when a native program stops in the debugger", 4), t.end();
    } else {
        const auto at = std::ranges::find(banks, d.bank, &VecBank::name);
        const VecBank& b = at == banks.end() ? banks.front() : *at;
        const std::vector<const LaneType*> fit = lane_types_for(b.size);
        const auto chosen = std::ranges::find_if(fit, [&](const LaneType* l) { return l->name == d.lanes; });
        vec_text(&t, d.regs, b, chosen == fit.end() ? *fit.front() : **chosen, d.seen[d.regs_call].before, d.regs_where, &d.cells);
        d.lane_size = (chosen == fit.end() ? *fit.front() : **chosen).size;
    }
    d.regs_marked.clear();
    for (size_t i = 0; i < t.off.size(); ++i)
        if (t.style[i] == 3) d.regs_marked += t.text.substr(t.off[i], (i + 1 < t.off.size() ? t.off[i + 1] : t.text.size()) - t.off[i]) + ";";
    panels_.view_fill(d.vec_tab, std::move(t.text), std::move(t.off), std::move(t.style), -1, 0);
}

void DebugDataFeature::lanes_choose() {
    Data& d = *d_;
    const std::vector<VecBank> banks = vec_banks(d.regs);
    if (banks.empty()) return;
    const auto at = std::ranges::find(banks, d.bank, &VecBank::name);
    const size_t size = at == banks.end() ? banks.front().size : at->size;
    std::vector<std::string> items, names;
    for (const LaneType* l : lane_types_for(size)) items.push_back(lane_type_words(*l, size)), names.push_back(l->name);
    status_.choose("Show the lanes as", std::move(items), [this, names](int i) {
        if (i < 0) return;
        d_->lanes = names[static_cast<size_t>(i)];
        vectors_fill();
    });
}

bool DebugDataFeature::lane_look(u64 off, FloatLook* out) const {
    const Data& d = *d_;
    if (!d.vec_tab || !panels_.tab_in_front(d.vec_tab)) return false;
    const auto c = std::ranges::find_if(d.cells, [&](const VecCell& x) { return off >= x.from && off < x.to; });
    if (c == d.cells.end()) return false;
    const VecReg& r = d.regs.regs[c->reg];
    *out = {};
    out->bytes = r.bytes.substr(c->lane * d.lane_size, d.lane_size);
    out->big = d.regs.big, out->memory = true;
    out->from = r.name + " lane " + std::to_string(c->lane) + (d.regs_where.empty() ? "" : " \xC2\xB7 " + d.regs_where);
    // (A lane shown as a float is that one; another, the one as wide as it is.)
    const std::vector<NumFormat> all = value_floats();
    if (const auto same = std::ranges::find(all, d.lanes, &NumFormat::text); same != all.end() && same->bits / 8 == d.lane_size) out->format = *same;
    else if (const auto f = std::ranges::find(all, d.lane_size * 8, &NumFormat::bits); f != all.end()) out->format = *f;
    else out->format.bits = 0;
    return true;
}

bool DebugDataFeature::lane_hover(u64 off, ValueHover* out) const {
    FloatLook l;
    u64 raw = 0;
    std::string why;
    if (!lane_look(off, &l) || !l.format.bits || !float_look_bits(l, &raw, &why)) return false;
    out->rows.push_back({l.from + ": " + hex_u64(raw, static_cast<int>(l.format.bits / 4)), -2, false});
    for (ValueRow& r : value_float_rows(raw, l.format)) out->rows.push_back({std::move(r.text), -2, r.muted});
    return true;
}

void DebugDataFeature::bank_choose() {
    std::vector<std::string> items, names;
    for (const VecBank& b : vec_banks(d_->regs)) items.push_back(b.name + (b.name.ends_with(" bits") ? std::string() : " \xC2\xB7 " + std::to_string(b.size * 8) + " bits")), names.push_back(b.name);
    if (names.empty()) return;
    status_.choose("Show the registers", std::move(items), [this, names](int i) {
        if (i < 0) return;
        d_->bank = names[static_cast<size_t>(i)];
        vectors_fill();
    });
}

// ---- the log points

void DebugDataFeature::logs_show() {
    layout_.dock_tab(&d_->log_tab, "Log points");
    d_->line_hit.clear();  // (at its end, as it opens)
    logs_fill();
}

void DebugDataFeature::logs_fill() {
    Data& d = *d_;
    const LogBook& book = debugging_.dbg().debug_logs();
    // (Kept at its end while the cursor is there, as a log is followed.)
    const bool end = d.line_hit.empty() || panels_.tab_cursor_line(d.log_tab) + 1 >= static_cast<i64>(d.line_hit.size());
    ViewText t;
    if (d.only && !book.of(d.only)) d.only = 0;
    log_text(&t, &d.line_hit, book, workspace_.work_root(), d.only, kLogRows);
    d.line_point.clear();
    for (const i64 h : d.line_hit) d.line_point.push_back(h < 0 ? 0 : book.hits()[static_cast<size_t>(h)].id);
    d.log_shown = {book.count(), book.hits().size()}, d.log_at = SDL_GetTicks();
    panels_.view_fill(d.log_tab, std::move(t.text), std::move(t.off), std::move(t.style), end ? static_cast<i64>(d.line_hit.size()) - 1 : -1, 0);
}

void DebugDataFeature::logs_plot() {
    Data& d = *d_;
    d.plot_wanted = true;
    if (d.plot_tab && panels_.tab_open(d.plot_tab)) layout_.tab_to_front(d.plot_tab);
    else d.plot_tab = 0;
    d.plot_shown = {~u64{0}, 0};
    plot_fill();
    if (!d.plot_tab) status_.notify("No log point has said a number yet: the plot opens with the first one ({x} in a log point's message says x's value)");
}

void DebugDataFeature::plot_fill() {
    Data& d = *d_;
    const LogBook& book = debugging_.dbg().debug_logs();
    if (d.plot_tab && !panels_.tab_open(d.plot_tab)) d.plot_tab = 0, d.plot_wanted = false;  // (closed: no longer drawn)
    if (!d.plot_wanted) return;
    d.plot_shown = {book.count(), book.hits().size()}, d.plot_at = SDL_GetTicks();
    const std::vector<LogBook::Column> all = book.columns();
    if (all.size() < 2 || all.front().values.empty()) return;  // (a new run's first hits are waited for, the last run's curves kept)
    d.plotted = all.front().values.size();
    std::vector<NumColumn> cols;
    for (const LogBook::Column& c : all) {
        const NumBuf b(NumType::kF64, std::string(reinterpret_cast<const char*>(c.values.data()), c.values.size() * sizeof(double)));
        cols.push_back({c.name, b.span()});
    }
    auto numbers = std::make_unique<NumTable>(std::move(cols));
    if (d.plot_tab) {
        d.plot_tab = tables_.plot_numbers("Log points' plot", std::move(numbers), 0, false, d.plot_tab);
    } else {
        from_text([&] { layout_.in_other_split([&] { d.plot_tab = tables_.plot_numbers("Log points' plot", std::move(numbers), 0, false, 0); }); });
    }
}

// ---- the order threads take locks in

void DebugDataFeature::locks_record() {
    Debugger& dbg = debugging_.dbg();
    const bool on = !dbg.debug_locks_recording();
    dbg.debug_locks_record(on);
    if (!on) return status_.notify("The order threads take locks is no longer recorded");
    status_.notify(dbg.debug_running() && !dbg.debug_stopped() ? "The order threads take locks is recorded from the next stop on"
                   : dbg.debug_running()                      ? "The order threads take locks is recorded from here on (the program runs slower for it)"
                                                              : "The order threads take locks is recorded in the next debugging session (the program runs slower for it)");
}

void DebugDataFeature::locks_show() {
    std::string state;
    if (!debugging_.dbg().debug_locks(&state)) {
        if (!debugging_.dbg().debug_locks_recording()) locks_record();  // (asked for: from now on)
        else status_.notify(state.empty() ? "No lock is recorded yet: start debugging the program" : state);
        return;
    }
    locks_fill(true);
}

// The page of it, a report drawn beside the source; made again as the record grows, if it is open.
void DebugDataFeature::locks_fill(bool open) {
    Data& d = *d_;
    std::string state;
    const std::shared_ptr<const LockRecord> r = debugging_.dbg().debug_locks(&state);
    if (!r) return;
    if (r != d.locks) d.cycles_told = 0, d.now_told = false;
    d.locks = r, d.locks_size = r->size(), d.locks_state = state;
    const LockOrder o = lock_order(*r);
    if (open || (!d.locks_path.empty() && docs_.is_open(d.locks_path))) {
        const std::string root = workspace_.build_root(), md = lock_markdown(*r, o, root, state);
        std::string err;
        if (open) {
            const std::string dir = project_state(root, "debug");
            (void)fs_mkdirs(dir, &err);  // (the write says if this failed)
            d.locks_path = dir + "/lock-order.md";
        }
        if (!fs_write(d.locks_path, md, &err)) return status_.notify("Could not write " + d.locks_path + ": " + err, 1);
        if (open)
            from_text([&] {
                const u64 source = docs_.front_id();
                if (panels_.open_report(d.locks_path, &md) && source != docs_.front_id()) layout_.tab_to_front(source);
            });
        else session_.reload_changed();
    }
    const bool now = std::ranges::any_of(o.cycles, &LockOrder::Cycle::now);
    if (!open && (o.cycles.size() > d.cycles_told || (now && !d.now_told)))
        status_.notify_act(now ? "Deadlock: threads wait for locks each other holds"
                               : "A deadlock is possible: threads take the same locks in different orders",
                           1, "Lock order", [this] { locks_show(); });
    d.cycles_told = std::max(d.cycles_told, o.cycles.size()), d.now_told = d.now_told || now;
}

// ---- all of them

void DebugDataFeature::tick() {
    if (!debugging_.made()) return;
    Data& d = *d_;
    if (d.vec_tab && panels_.tab_open(d.vec_tab)) vectors_ask();
    const LogBook& book = debugging_.dbg().debug_logs();
    const std::pair<u64, size_t> said{book.count(), book.hits().size()};
    const u64 now = SDL_GetTicks();
    if (d.log_tab && said != d.log_shown && now >= d.log_at + kFillMs && panels_.tab_open(d.log_tab)) logs_fill(), status_.redraw();
    if (d.plot_wanted && said != d.plot_shown && now >= d.plot_at + kPlotMs) plot_fill(), status_.redraw();
    // (Worked out at a stop and at the end, not as it runs: the order is the whole record's.)
    std::string state;
    if (const std::shared_ptr<const LockRecord> r = debugging_.dbg().debug_locks(&state); r && (r != d.locks || r->size() != d.locks_size || state != d.locks_state)) {
        const bool rests = !debug_.debug_running() || debugging_.stopped();
        if (rests) locks_fill(false), status_.redraw();
    }
}

int DebugDataFeature::wait_ms() const {
    const Data& d = *d_;
    if (!debugging_.made() || (!d.log_tab && !d.plot_wanted)) return -1;
    const LogBook& book = debugging_.dbg().debug_logs();
    const std::pair<u64, size_t> said{book.count(), book.hits().size()};
    const u64 now = SDL_GetTicks();
    int ms = -1;
    const auto until = [&](u64 at) {
        const int left = at > now ? static_cast<int>(at - now) : 0;
        ms = ms < 0 ? left : std::min(ms, left);
    };
    if (d.log_tab && said != d.log_shown && panels_.tab_open(d.log_tab)) until(d.log_at + kFillMs);
    if (d.plot_wanted && said != d.plot_shown) until(d.plot_at + kPlotMs);
    return ms;
}

bool DebugDataFeature::key(const SDL_KeyboardEvent& k) {
    Data& d = *d_;
    const bool vec = d.vec_tab && panels_.tab_in_front(d.vec_tab), log = d.log_tab && panels_.tab_in_front(d.log_tab);
    if ((!vec && !log) || k.mod & (SDL_KMOD_CTRL | SDL_KMOD_ALT | SDL_KMOD_GUI | SDL_KMOD_SHIFT) || !panels_.view_keys()) return false;
    std::function<void()> go;
    const i64 line = log ? panels_.tab_cursor_line(d.log_tab) : -1;
    const u32 point = line >= 0 && static_cast<size_t>(line) < d.line_point.size() ? d.line_point[static_cast<size_t>(line)] : 0;
    if (vec && k.key == SDLK_T) go = [this] { lanes_choose(); };
    if (vec && k.key == SDLK_B) go = [this] { bank_choose(); };
    if (log && k.key == SDLK_P) go = [this] { logs_plot(); };
    if (log && k.key == SDLK_C) go = [this] { debugging_.dbg().debug_logs_clear(), logs_fill(); };
    if (log && k.key == SDLK_O && (d.only || point)) go = [&] { d.only = d.only ? 0 : point, d.line_hit.clear(), logs_fill(); };
    if (log && (k.key == SDLK_RETURN || k.key == SDLK_KP_ENTER) && point)
        if (const LogBook::Point* p = debugging_.dbg().debug_logs().of(point)) go = [this, path = p->path, at = p->line] {
                debug_.debug_open_at(path, at - 1, true, true, 0);
                layout_.focus_split_where([&](const Doc& front) { return front.ed.path == path; });
            };
    if (!go) return false;
    panels_.key_taken();
    go();
    status_.redraw();
    return true;
}

std::vector<u64> DebugDataFeature::on_show() const {
    const Data& d = *d_;
    const std::string page = d.locks_path.empty() ? std::string() : "Preview: " + d.locks_path.substr(d.locks_path.rfind('/') + 1);
    std::vector<u64> ids;
    for (const auto& [split, front] : layout_.front_splits())
        if (front->id == d.log_tab || front->id == d.plot_tab || (!page.empty() && front->title == page)) ids.push_back(front->id);
    return ids;
}

std::string DebugDataFeature::dump(const std::string& what) {
    std::string s;
    if (what == "locks") {
        const auto r = debugging_.dbg().debug_locks(&s);
        s = r ? lock_markdown(*r, lock_order(*r), workspace_.build_root(), s) : "none";
    } else if (what == "logplot") {
        s = d_->plot_tab && panels_.tab_open(d_->plot_tab) ? std::to_string(d_->plotted) + " hits plotted" : "no plot";
    } else {
        const u64 id = what == "vectors" ? d_->vec_tab : d_->log_tab;
        s = id && panels_.tab_open(id) ? panels_.tab_text(id) : "no such tab";
        if (what == "vectors") s += "|in the accent: " + d_->regs_marked;
    }
    std::ranges::replace(s, '\n', '|');
    return s;
}

}  // namespace blit
