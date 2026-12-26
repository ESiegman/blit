// "Show the RTOS's tasks and queues" (milestone 18): the Kernel tab, read
// at each stop of a board's session (rtos.hpp), and live while it runs. gdb
// is asked once a session, at its first stop, for the kernel's structures'
// layouts (its console: Python), then the walk is run over memory read
// through the session (readMemory), again for what each pass found it
// wanted, until it wants nothing more. Enter goes from a task to what it
// waits on, from a mutex to its holder; r reads it all again. Zephyr's and
// ThreadX's threads are read the same way, and FreeRTOS's heap with its
// tasks.
//
// While the board runs, the same is read four times a second beside the
// debugger, through the live watch's connection (livewatch.hpp's LiveJob),
// on its thread, the core never halted; only while the tab is on show.
#include <algorithm>
#include <cmath>
#include <cstdio>
#include <memory>
#include <mutex>

#include "apprtos.hpp"
#include "livewatch.hpp"
#include "rtos.hpp"
#include "vim.hpp"

namespace blit {

namespace {

constexpr const char* kJob = "rtos";

// What the reader's thread has read, for the main thread.
struct LiveView {
    std::mutex mu;
    RtosView view;    // (mu)
    std::string why;  // (mu) why it could not be ("" when it was)
    u64 gen = 0;      // (mu) reads done
};

}  // namespace

struct RtosFeature::RtosUi {
    u64 doc = 0;
    u64 gen = 0;           // (a read under way: its stop's; a later one drops its answers)
    u64 stops = 0, read_at = 0;  // (the board's stops, and the one last read)
    bool reading = false;
    bool read_once = false;
    int rounds = 0;
    size_t pending = 0;    // (reads the round waits on)
    RtosLayout layout;
    RtosMemory memory;
    RtosView view;
    std::string why;       // (gdb said no, or gave no layout)
    enum : u8 { kNotAsked, kAsked, kHave, kNone } layout_is = kNotAsked;  // (this session's)
    u64 session = 0;       // (counted: an answer of the last one's is dropped)
    std::vector<std::function<void()>> after_layout;
    RtosShares shares;     // (from stop to stop)
    std::shared_ptr<LiveView> live;  // (while it is read live)
    u64 live_gen = 0;
    std::string live_why;
    bool live_shown = false;  // (what is on the tab was read as it ran)
    int seen = -1;         // (the session's state, as last filled for)
    std::string filled;    // (the text on the tab: filled again only when it changed)
    struct Line {
        int kind = 0;  // 0 none, 1 a task, 2 a queue
        size_t i = 0;
        u64 addr = 0;  // (the task's or queue's: the cursor stays on it)
    };
    std::vector<Line> lines;
};

void RtosFeature::show() {
    if (!ui_) ui_ = std::make_shared<RtosUi>();
    panels_.view_open(&ui_->doc, "Kernel");
    // (Read at this stop if it has not been: shown again, as it is.)
    if (debug_.board_stopped() && ui_->read_at != ui_->stops) read();
    else fill(-1);
}

void RtosFeature::stopped(bool stopped) {
    if (!ui_) ui_ = std::make_shared<RtosUi>();
    RtosUi& ui = *ui_;
    if (stopped) {
        ++ui.stops;
    } else {  // (the session ended: the next may have another firmware)
        ++ui.session;
        ui.layout_is = RtosUi::kNotAsked;
        ui.after_layout.clear();
        ui.shares.clear();
    }
    // (Asked at the first stop, the tab open or not, where the board can be
    // read as it runs: gdb answers nothing then, and the tab may be opened then.)
    if (stopped && ui.layout_is == RtosUi::kNotAsked && !debug_.board_regs().how.empty()) layout_then({});
    if (!ui.doc || !panels_.tab_open(ui.doc)) return;
    if (stopped) return read();
    if (ui.reading) ++ui.gen, ui.reading = false, fill(-1);  // (the session ended: what was read is kept)
}

bool RtosFeature::busy() const { return ui_ && ui_->reading; }

void RtosFeature::layout_then(std::function<void()> then) {
    RtosUi& ui = *ui_;
    if (ui.layout_is == RtosUi::kHave || ui.layout_is == RtosUi::kNone) return then ? then() : void();
    if (then) ui.after_layout.push_back(std::move(then));
    if (ui.layout_is == RtosUi::kAsked) return;
    ui.layout_is = RtosUi::kAsked;
    debug_.debugger_line(rtos_layout_command(), [this, session = ui.session](bool ok, std::string out) {
        if (!ui_ || ui_->session != session) return;
        RtosUi& u = *ui_;
        u.layout = {};
        u.why.clear();
        const bool have = ok && u.layout.read(out);
        // (Refused, as it went on before gdb could answer: asked again at the next stop.)
        u.layout_is = have ? RtosUi::kHave : ok ? RtosUi::kNone : RtosUi::kNotAsked;
        // (It ran, and the kernel's structures were not there: a firmware
        // with no FreeRTOS, or one built without debug information. Its
        // first line alone, "P 4", the size of a pointer, says nothing.)
        if (!have)
            u.why = ok ? std::string("This firmware has no FreeRTOS, Zephyr or ThreadX kernel that gdb can see (or its types were built without -g)")
                       : "gdb gave no layout of the kernel's structures" + (out.empty() ? std::string() : ": " + out.substr(0, out.find('\n')));
        for (const std::function<void()>& f : std::exchange(u.after_layout, {})) f();
    });
}

void RtosFeature::tick() {
    if (!ui_) return;
    RtosUi& ui = *ui_;
    const LiveRegs& board = debug_.board_regs();
    const bool shown = ui.doc && panels_.tab_open(ui.doc) && panels_.on_show(ui.doc);
    const bool live = shown && board.running && !board.how.empty() && ui.layout_is == RtosUi::kHave;
    if (live && !ui.live) {
        ui.live = std::make_shared<LiveView>();
        ui.live_gen = 0, ui.live_why.clear();
        auto reader = std::make_shared<RtosLive>(ui.layout);
        auto every = std::make_shared<u64>(0);
        debug_.board_live_job({.name = kJob,
                               .every_ms = ui.layout.counts_time() ? 250u : 25u,  // (its tasks' time not counted: which runs is looked at more often)
                               .run = [out = ui.live, reader, every](LiveLink& link) {
                                   const auto read = [&link](u64 addr, u32 len, std::string* bytes, std::string* why) { return link.read(addr, len, bytes, why, 1000, 32); };
                                   const u64 now = now_ns();
                                   if (now < *every) return reader->look(read, now), false;
                                   *every = now + 240'000'000;
                                   RtosView view;
                                   std::string why;
                                   (void)reader->pass(read, now, &view, &why);
                                   std::lock_guard lock(out->mu);
                                   out->view = std::move(view), out->why = std::move(why), ++out->gen;
                                   return true;
                               }});
    } else if (!live && ui.live) {
        debug_.board_live_job({.name = kJob, .every_ms = 0, .run = {}});
        ui.live.reset();
    }
    bool news = false;
    if (ui.live) {
        std::lock_guard lock(ui.live->mu);
        if (ui.live->gen != ui.live_gen) {
            ui.live_gen = ui.live->gen;
            ui.live_why = ui.live->why;
            if (ui.live_why.empty()) ui.view = ui.live->view, ui.live_shown = true, ui.read_once = true, ui.reading = false, ui.why.clear();
            news = true;
        }
    }
    const int state = (board.session ? 1 : 0) + (board.running ? 2 : 0) + (board.how.empty() ? 0 : 4) + (ui.layout_is << 3);
    if (shown && (std::exchange(ui.seen, state) != state || news)) fill(-1);
}

void RtosFeature::read() {
    RtosUi& ui = *ui_;
    const u64 gen = ++ui.gen;
    ui.read_at = ui.stops;
    ui.reading = true;
    ui.rounds = 0;
    if (ui.layout_is != RtosUi::kNone) ui.why.clear();
    ui.memory.clear();
    fill(-1);
    layout_then([this, gen] {
        if (!ui_ || ui_->gen != gen) return;
        RtosUi& u = *ui_;
        if (u.layout_is == RtosUi::kHave) return round();
        u.reading = false, u.read_once = true, u.live_shown = false;
        fill(-1);
    });
}

// One pass of the walk; what it wanted read, and another pass once it is.
void RtosFeature::round() {
    RtosUi& ui = *ui_;
    RtosView v;  // (in the tab once it is whole: its lines are of the one before until then)
    rtos_walk(ui.layout, ui.memory, &v);
    const std::vector<std::pair<u64, u64>> want = ui.memory.wanted();
    if (want.empty() || ++ui.rounds > 64 || !debug_.board_stopped()) {
        if (want.empty() && debug_.board_stopped()) return where(std::make_shared<RtosView>(std::move(v)));
        return show(v);
    }
    ui.memory.clear_wanted();
    const u64 gen = ui.gen;
    ui.pending = want.size() + 1;  // (one held until all are asked: an answer can come at once)
    auto one = [this, gen] {
        if (!ui_ || ui_->gen != gen) return;
        if (--ui_->pending == 0) round();
    };
    for (const auto& [addr, len] : want)
        debug_.read_memory(addr, len, [this, gen, addr, len, one](std::string bytes, u64) {
            if (!ui_ || ui_->gen != gen) return;
            ui_->memory.take(addr, bytes, len);
            one();
        });
    one();
}

// Where each task that is not running is: FreeRTOS saved its registers on
// its stack (rtos.hpp's rtos_saved, by the processor), read from there, and
// gdb unwinds from them (the core's registers set to them, then put back),
// so that a blocked task shows the code path that got it there, through
// probe-rs's gdb server too, which has no RTOS threads of its own.
void RtosFeature::where(const std::shared_ptr<RtosView>& v) {
    RtosUi& ui = *ui_;
    const u64 gen = ui.gen;
    ui.shares.take(v.get(), now_ns());  // (since the last stop)
    auto done = [this, v] { show(*v); };
    std::vector<size_t> tasks;
    v->where_why = v->tasks.empty() ? std::string() : rtos_where_why(ui.layout, v->kernel);
    if (v->where_why.empty())
        for (size_t i = 0; i < v->tasks.size(); ++i)
            if (v->tasks[i].state != "running" && v->tasks[i].state != "deleted" && v->tasks[i].top) tasks.push_back(i);
    if (tasks.empty()) return done();
    auto saved = std::make_shared<std::vector<std::pair<u64, std::vector<std::pair<std::string, u64>>>>>();
    auto pending = std::make_shared<size_t>(tasks.size() + 1);
    auto one = [this, gen, saved, pending, done, v] {
        if (!ui_ || ui_->gen != gen || --*pending) return;
        if (saved->empty()) v->where_why = "The tasks' places in the code are not shown: what is on their stacks is not what FreeRTOS's port to this processor saves (" + ui_->layout.arch + ")";
        if (saved->empty() || !debug_.board_stopped()) return done();
        debug_.debugger_line(rtos_where_command(ui_->layout, *saved), [this, gen, done, v](bool ok, std::string out) {
            if (!ui_ || ui_->gen != gen) return;
            if (ok)
                for (const auto& [tcb, at] : rtos_where_read(out))
                    for (RtosTask& t : v->tasks)
                        if (t.tcb == tcb) t.at = at;
            done();
        });
    };
    for (const size_t i : tasks) {
        const RtosTask& t = v->tasks[i];
        debug_.read_memory(t.top, rtos_saved_bytes(ui.layout), [this, gen, saved, one, tcb = t.tcb, top = t.top](std::string bytes, u64) {
            if (!ui_ || ui_->gen != gen) return;
            std::vector<std::pair<std::string, u64>> regs;
            if (rtos_saved(ui_->layout, bytes, top, &regs)) saved->emplace_back(tcb, std::move(regs));
            one();
        });
    }
    one();
}

// What was read at this stop, in the tab.
void RtosFeature::show(const RtosView& v) {
    RtosUi& ui = *ui_;
    ui.view = v;
    ui.live_shown = ui.reading = false, ui.read_once = true;
    fill(-1);
}

void RtosFeature::fill(i64 at) {
    RtosUi& ui = *ui_;
    if (!panels_.tab_open(ui.doc)) return;
    // (The cursor stays on its task or queue, wherever that is listed now.)
    RtosUi::Line on;
    if (at < 0) {
        at = panels_.tab_cursor_line(ui.doc);
        if (at >= 0 && static_cast<size_t>(at) < ui.lines.size()) on = ui.lines[static_cast<size_t>(at)];
    }
    std::string text;
    std::vector<u32> off;
    std::vector<u8> style;
    auto add = [&](std::string_view s, u8 st) {
        if (s.empty()) return;
        if (style.empty() ? st != 0 : style.back() != st) off.push_back(static_cast<u32>(text.size())), style.push_back(st);
        text += s;
    };
    ui.lines.clear();
    const RtosView& v = ui.view;
    auto line = [&](int kind = 0, size_t i = 0) {
        add("\n", 0);
        ui.lines.push_back({kind, i, kind == 1 ? v.tasks[i].tcb : kind == 2 ? v.queues[i].addr : 0});
        if (on.kind && ui.lines.back().kind == on.kind && ui.lines.back().addr == on.addr) at = static_cast<i64>(ui.lines.size()) - 1;
    };
    const LiveRegs& board = debug_.board_regs();
    if (!ui.read_once) {
        // (Running, and never yet read: live soon, or why it is not.)
        const bool soon = ui.reading || (board.running && !board.how.empty() && ui.layout_is == RtosUi::kHave);
        add(soon             ? "Reading the kernel's objects\xE2\x80\xA6"
            : !board.running ? "No board is stopped: the kernel's objects are read at each stop (F5 starts a session)"
                             : "The kernel's objects are read once the board has stopped: pause it (F6)",
            soon ? 0 : 4);
        line();
        if (soon && !ui.live_why.empty()) add("They could not be read: " + ui.live_why, 5), line();
        if (board.running && board.how.empty()) add("They are not read live: " + board.why_not, 4), line();
    } else if (!ui.why.empty() || !v.why.empty()) {
        add(!ui.why.empty() ? ui.why : v.why, 0), line();
        add("FreeRTOS is read (its tasks, queues, semaphores, mutexes and heap), and Zephyr's and ThreadX's threads", 4), line();
    } else {
        std::string head = v.kernel + (ui.reading ? " (reading\xE2\x80\xA6)" : !ui.live_shown ? " at the last stop" : board.running ? " live, through " + board.how : " as last read while it ran");
        if (v.tick >= 0) head += " \xC2\xB7 tick " + std::to_string(v.tick);
        if (v.scheduler == 0) head += " \xC2\xB7 the scheduler has not started";
        const bool freertos = v.kernel == "FreeRTOS";
        head += " \xC2\xB7 " + std::to_string(v.tasks.size()) + (freertos ? v.tasks.size() == 1 ? " task" : " tasks" : v.tasks.size() == 1 ? " thread" : " threads");
        const bool zephyr = v.kernel == "Zephyr";
        if (v.registry) head += " \xC2\xB7 " + std::to_string(v.queues.size()) + (v.queues.size() == 1 ? " queue" : " queues");
        if (v.busy >= 0) head += " \xC2\xB7 CPU " + std::to_string(std::lround(v.busy)) + "% busy";
        if (!v.complete && !ui.reading) head += " \xC2\xB7 some of it could not be read";
        add(head, 0), line();
        if (board.running && !ui.live_why.empty()) add("Not read just now: " + ui.live_why, 5), line();
        if (board.running && board.how.empty()) add("Not live: " + board.why_not, 4), line();
        const std::string keys = freertos || zephyr ? "Enter goes to what a task waits on, or to a mutex's holder \xC2\xB7 r reads again" : "r reads again";
        add(keys, 4), line();
        if (!ui.live_shown && !v.where_why.empty()) add(v.where_why, 4), line();
        if (!v.share_from.empty()) add("%: each one's share of the CPU, " + v.share_from, 4), line();
        size_t w = 4;
        for (const RtosTask& t : v.tasks) w = std::max(w, std::min<size_t>(t.name.size(), 24));
        for (const RtosQueue& q : v.queues) w = std::max(w, std::min<size_t>(q.name.size(), 24));
        auto pad = [&](std::string s) {
            if (s.empty()) s = "?";
            if (s.size() < w) s.append(w - s.size(), ' ');
            return s;
        };
        add(freertos ? "Tasks" : "Threads", 3), line();
        // (Stopped at a fault: the task that was running is the one that
        // faulted, and says so, not "running".)
        const std::string fault = debug_.fault_title();
        for (size_t i = 0; i < v.tasks.size(); ++i) {
            RtosTask t = v.tasks[i];
            const bool faulted = !fault.empty() && t.state == "running";
            if (faulted) t.state = "faulted (" + fault + ")";
            add("  " + pad(t.name) + "  ", t.state == "running" || faulted ? 3 : 0);
            if (!v.share_from.empty()) {
                char share[16];
                std::snprintf(share, sizeof share, t.share < 0 ? "     -  " : "%5.1f%%  ", t.share);
                add(share, t.share < 0.05 ? 4 : 0);
            }
            add(rtos_task_words(t), faulted ? 5 : t.state == "deleted" || t.state == "dead" || t.state == "terminated" || t.state == "completed" ? 4 : 0);
            line(1, i);
        }
        if (v.tasks.empty()) add("  (none: the scheduler has made none yet)", 4), line();
        if (freertos || zephyr) {
            add("Queues, semaphores and mutexes", 3), line();
            for (size_t i = 0; i < v.queues.size(); ++i) {
                const RtosQueue& q = v.queues[i];
                add("  " + pad(q.name) + "  ", 0);
                add(rtos_queue_words(q), 0);
                line(2, i);
            }
            if (zephyr && v.queues.empty()) add("  (none is a variable of the firmware's: those made at run time are not found)", 4), line();
            else if (zephyr) {
            } else if (!v.registry) add("  (none named: the registry is off, configQUEUE_REGISTRY_SIZE 0)", 4), line();
            else if (v.queues.empty()) add("  (none named: vQueueAddToRegistry names one)", 4), line();
        }
        if (freertos) {
            // (The heap: its sums and free blocks; what its scheme does not keep, dim.)
            add("Heap", 3), line();
            const std::vector<std::string> heap = rtos_heap_lines(v.heap);
            for (size_t i = 0; i < heap.size(); ++i) add("  " + heap[i], v.heap.scheme.empty() || (i + 1 == heap.size() && !v.heap.note.empty()) ? 4 : 0), line();
        }
    }
    if (!text.empty() && text.back() == '\n') text.pop_back();
    if (text == ui.filled && at == panels_.tab_cursor_line(ui.doc) && panels_.tab_text(ui.doc) == text) return;
    ui.filled = text;
    panels_.view_fill(ui.doc, std::move(text), std::move(off), std::move(style), std::min<i64>(at, static_cast<i64>(ui.lines.size()) - 1), 0);
    debug_.view_faults(ui.doc);  // (a task that faulted)
}

bool RtosFeature::key(const SDL_KeyboardEvent& k) {
    if (!ui_ || !ui_->doc || !panels_.tab_in_front(ui_->doc)) return false;
    if (k.mod & (SDL_KMOD_CTRL | SDL_KMOD_ALT | SDL_KMOD_GUI | SDL_KMOD_SHIFT)) return false;
    if (!panels_.view_keys()) return false;
    RtosUi& ui = *ui_;
    const u64 at = docs_.front_cursor_line();
    if (k.key == SDLK_R) {
        panels_.key_taken();
        if (ui.live) return true;  // (read all the time)
        if (!debug_.board_stopped()) return status_.notify("The kernel's objects are read while a board's session is stopped", 1), true;
        read();
        return true;
    }
    if (k.key != SDLK_RETURN && k.key != SDLK_KP_ENTER) return false;
    panels_.key_taken();
    if (at >= ui.lines.size()) return true;
    const RtosUi::Line ln = ui.lines[at];
    const RtosView& v = ui.view;
    auto to = [&](int kind, size_t i) {
        for (size_t l = 0; l < ui.lines.size(); ++l)
            if (ui.lines[l].kind == kind && ui.lines[l].i == i) return fill(static_cast<i64>(l)), true;
        return false;
    };
    if (ln.kind && ln.i >= (ln.kind == 1 ? v.tasks.size() : v.queues.size())) return true;  // (read again since, and not yet in the tab)
    if (ln.kind == 1) {
        const RtosTask& t = v.tasks[ln.i];
        for (size_t q = 0; q < v.queues.size(); ++q)
            if (t.event_list && (t.event_list == v.queues[q].send_list || t.event_list == v.queues[q].receive_list)) return to(2, q), true;
        status_.notify(t.name + (t.waiting.empty() ? " waits on nothing" : " waits for " + t.waiting + ", which the registry does not name"));
    } else if (ln.kind == 2) {
        const RtosQueue& q = v.queues[ln.i];
        for (size_t t = 0; t < v.tasks.size(); ++t)
            if (q.holder && v.tasks[t].tcb == q.holder) return to(1, t), true;
        status_.notify(q.name + (q.kind.ends_with("mutex") ? " is held by no task" : ": no holder (not a mutex)"));
    }
    return true;
}

std::string RtosFeature::dump(bool cursor) {
    if (!ui_ || !ui_->doc) return "no kernel tab";
    if (!panels_.tab_open(ui_->doc)) return "no kernel tab";
    if (cursor) return panels_.tab_cursor_text(ui_->doc);
    std::string out = panels_.tab_text(ui_->doc);
    for (char& c : out)
        if (c == '\n') c = '|';
    return out;
}

}  // namespace blit
