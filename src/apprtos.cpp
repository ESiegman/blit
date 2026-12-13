// "Show the RTOS's tasks and queues" (milestone 18): the Kernel tab, read
// at each stop of a board's session (rtos.hpp). gdb is asked once a stop
// for the kernel's structures' layouts (its console: Python), then the
// walk is run over memory read through the session (readMemory), again
// for what each pass found it wanted, until it wants nothing more. Enter
// goes from a task to what it waits on, from a mutex to its holder; r
// reads it all again. Zephyr's and ThreadX's threads are read the same
// way, and FreeRTOS's heap with its tasks.
#include <algorithm>

#include "app.hpp"
#include "rtos.hpp"
#include "vim.hpp"

namespace blit {

struct App::RtosUi {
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
    struct Line {
        int kind = 0;  // 0 none, 1 a task, 2 a queue
        size_t i = 0;
    };
    std::vector<Line> lines;
};

void App::rtos_show() {
    if (!rtosui_) rtosui_ = std::make_shared<RtosUi>();
    debug_tab(rtosui_->doc, "Kernel");
    // (Read at this stop if it has not been: shown again, as it is.)
    if (debug_board_stopped() && rtosui_->read_at != rtosui_->stops) rtos_read();
    else rtos_fill(-1);
}

void App::rtos_stopped(bool stopped) {
    if (!rtosui_) rtosui_ = std::make_shared<RtosUi>();
    RtosUi& ui = *rtosui_;
    if (stopped) ++ui.stops;
    if (!ui.doc || !find_doc(ui.doc)) return;
    if (stopped) return rtos_read();
    if (ui.reading) ++ui.gen, ui.reading = false, rtos_fill(-1);  // (the session ended: what was read is kept)
}

bool App::rtos_busy() const { return rtosui_ && rtosui_->reading; }

void App::rtos_read() {
    RtosUi& ui = *rtosui_;
    const u64 gen = ++ui.gen;
    ui.read_at = ui.stops;
    ui.reading = true;
    ui.rounds = 0;
    ui.why.clear();
    ui.memory.clear();
    rtos_fill(-1);
    debug_repl(rtos_layout_command(), [this, gen](bool ok, std::string out) {
        if (!rtosui_ || rtosui_->gen != gen) return;
        RtosUi& u = *rtosui_;
        u.layout = {};
        if (!ok || !u.layout.read(out)) {
            const size_t nl = out.find('\n');
            // (It ran, and the kernel's structures were not there: a firmware
            // with no FreeRTOS, or one built without debug information. Its
            // first line alone, "P 4", the size of a pointer, says nothing.)
            u.why = ok ? std::string("This firmware has no FreeRTOS, Zephyr or ThreadX kernel that gdb can see (or its types were built without -g)")
                       : "gdb gave no layout of the kernel's structures" + (out.empty() ? std::string() : ": " + out.substr(0, nl));
            u.reading = false, u.read_once = true;
            return rtos_fill(-1);
        }
        rtos_round();
    });
}

// One pass of the walk; what it wanted read, and another pass once it is.
void App::rtos_round() {
    RtosUi& ui = *rtosui_;
    rtos_walk(ui.layout, ui.memory, &ui.view);
    const std::vector<std::pair<u64, u64>> want = ui.memory.wanted();
    if (want.empty() || ++ui.rounds > 64 || !debug_board_stopped()) {
        if (want.empty() && debug_board_stopped()) return rtos_where();
        ui.reading = false, ui.read_once = true;
        return rtos_fill(-1);
    }
    ui.memory.clear_wanted();
    const u64 gen = ui.gen;
    ui.pending = want.size() + 1;  // (one held until all are asked: an answer can come at once)
    auto one = [this, gen] {
        if (!rtosui_ || rtosui_->gen != gen) return;
        if (--rtosui_->pending == 0) rtos_round();
    };
    for (const auto& [addr, len] : want)
        debug_read_bytes(addr, len, [this, gen, addr, len, one](std::string bytes, u64) {
            if (!rtosui_ || rtosui_->gen != gen) return;
            rtosui_->memory.take(addr, bytes, len);
            one();
        });
    one();
}

// Where each task that is not running is: FreeRTOS on a Cortex-M saved its
// registers on its stack (rtos.hpp's cortex_m_saved), read from there, and
// gdb unwinds from them (the core's registers set to them, then put back),
// so that a blocked task shows the code path that got it there, through
// probe-rs's gdb server too, which has no RTOS threads of its own.
void App::rtos_where() {
    RtosUi& ui = *rtosui_;
    const u64 gen = ui.gen;
    auto done = [this] {
        RtosUi& u = *rtosui_;
        u.reading = false, u.read_once = true;
        rtos_fill(-1);
    };
    std::vector<size_t> tasks;
    if (ui.view.kernel == "FreeRTOS")
        for (size_t i = 0; i < ui.view.tasks.size(); ++i)
            if (ui.view.tasks[i].state != "running" && ui.view.tasks[i].state != "deleted" && ui.view.tasks[i].top) tasks.push_back(i);
    if (tasks.empty()) return done();
    auto saved = std::make_shared<std::vector<std::pair<u64, std::vector<std::pair<std::string, u64>>>>>();
    auto pending = std::make_shared<size_t>(tasks.size() + 1);
    auto one = [this, gen, saved, pending, done] {
        if (!rtosui_ || rtosui_->gen != gen || --*pending) return;
        if (saved->empty() || !debug_board_stopped()) return done();
        debug_repl(rtos_where_command(*saved), [this, gen, done](bool ok, std::string out) {
            if (!rtosui_ || rtosui_->gen != gen) return;
            if (ok)
                for (const auto& [tcb, at] : rtos_where_read(out))
                    for (RtosTask& t : rtosui_->view.tasks)
                        if (t.tcb == tcb) t.at = at;
            done();
        });
    };
    for (const size_t i : tasks) {
        const RtosTask& t = ui.view.tasks[i];
        debug_read_bytes(t.top, 160, [this, gen, saved, one, tcb = t.tcb, top = t.top](std::string bytes, u64) {
            if (!rtosui_ || rtosui_->gen != gen) return;
            std::vector<std::pair<std::string, u64>> regs;
            if (cortex_m_saved(bytes, top, &regs)) saved->emplace_back(tcb, std::move(regs));
            one();
        });
    }
    one();
}

void App::rtos_fill(i64 at) {
    RtosUi& ui = *rtosui_;
    Doc* d = ui.doc ? find_doc(ui.doc) : nullptr;
    if (!d) return;
    if (at < 0) at = static_cast<i64>(d->ed.buf.line_of(d->ed.cursor()));
    std::string text;
    std::vector<u32> off;
    std::vector<u8> style;
    auto add = [&](std::string_view s, u8 st) {
        if (s.empty()) return;
        if (style.empty() ? st != 0 : style.back() != st) off.push_back(static_cast<u32>(text.size())), style.push_back(st);
        text += s;
    };
    ui.lines.clear();
    auto line = [&](int kind = 0, size_t i = 0) { add("\n", 0), ui.lines.push_back({kind, i}); };
    const RtosView& v = ui.view;
    if (!ui.read_once) {
        add(ui.reading ? "Reading the kernel's objects\xE2\x80\xA6" : "No board is stopped: the kernel's objects are read at each stop (F5 starts a session)", ui.reading ? 0 : 4);
        line();
    } else if (!ui.why.empty() || !v.why.empty()) {
        add(!ui.why.empty() ? ui.why : v.why, 0), line();
        add("FreeRTOS is read (its tasks, queues, semaphores, mutexes and heap), and Zephyr's and ThreadX's threads", 4), line();
    } else {
        std::string head = v.kernel + (ui.reading ? " (reading\xE2\x80\xA6)" : " at the last stop");
        if (v.tick >= 0) head += " \xC2\xB7 tick " + std::to_string(v.tick);
        if (v.scheduler == 0) head += " \xC2\xB7 the scheduler has not started";
        const bool freertos = v.kernel == "FreeRTOS";
        head += " \xC2\xB7 " + std::to_string(v.tasks.size()) + (freertos ? v.tasks.size() == 1 ? " task" : " tasks" : v.tasks.size() == 1 ? " thread" : " threads");
        if (v.registry) head += " \xC2\xB7 " + std::to_string(v.queues.size()) + (v.queues.size() == 1 ? " queue" : " queues");
        if (!v.complete && !ui.reading) head += " \xC2\xB7 some of it could not be read";
        add(head, 0), line();
        add(freertos ? "Enter goes to what a task waits on, or to a mutex's holder \xC2\xB7 r reads again" : "r reads again", 4), line();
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
        const std::string fault = debug_fault_title();
        for (size_t i = 0; i < v.tasks.size(); ++i) {
            RtosTask t = v.tasks[i];
            const bool faulted = !fault.empty() && t.state == "running";
            if (faulted) t.state = "faulted (" + fault + ")";
            add("  " + pad(t.name) + "  ", t.state == "running" || faulted ? 3 : 0);
            add(rtos_task_words(t), faulted ? 5 : t.state == "deleted" || t.state == "dead" || t.state == "terminated" || t.state == "completed" ? 4 : 0);
            line(1, i);
        }
        if (v.tasks.empty()) add("  (none: the scheduler has made none yet)", 4), line();
        if (freertos) {
            add("Queues, semaphores and mutexes", 3), line();
            for (size_t i = 0; i < v.queues.size(); ++i) {
                const RtosQueue& q = v.queues[i];
                add("  " + pad(q.name) + "  ", 0);
                add(rtos_queue_words(q), 0);
                line(2, i);
            }
            if (!v.registry) add("  (none named: the registry is off, configQUEUE_REGISTRY_SIZE 0)", 4), line();
            else if (v.queues.empty()) add("  (none named: vQueueAddToRegistry names one)", 4), line();
            // (The heap: its sums and free blocks; what its scheme does not keep, dim.)
            add("Heap", 3), line();
            const std::vector<std::string> heap = rtos_heap_lines(v.heap);
            for (size_t i = 0; i < heap.size(); ++i) add("  " + heap[i], v.heap.scheme.empty() || (i + 1 == heap.size() && !v.heap.note.empty()) ? 4 : 0), line();
        }
    }
    if (!text.empty() && text.back() == '\n') text.pop_back(), ui.lines.pop_back();
    debug_tab_fill(*d, std::move(text), std::move(off), std::move(style), std::min<i64>(at, static_cast<i64>(ui.lines.size()) - 1), 0);
    d->style_bits[5] = kInkDiagnostic << kCellInkShift;  // (a task that faulted)
}

bool App::rtos_key(const SDL_KeyboardEvent& k) {
    if (!rtosui_ || !rtosui_->doc || pane_->doc->id != rtosui_->doc) return false;
    if (k.mod & (SDL_KMOD_CTRL | SDL_KMOD_ALT | SDL_KMOD_GUI | SDL_KMOD_SHIFT)) return false;
    if (cfg_.modal && vim_->mode() != Vim::kNormal) return false;
    RtosUi& ui = *rtosui_;
    const u64 at = pane_->doc->ed.buf.line_of(pane_->doc->ed.cursor());
    if (k.key == SDLK_R) {
        term_drop_text_ = true;
        if (!debug_board_stopped()) return notify("The kernel's objects are read while a board's session is stopped", 1), true;
        rtos_read();
        return true;
    }
    if (k.key != SDLK_RETURN && k.key != SDLK_KP_ENTER) return false;
    term_drop_text_ = true;
    if (at >= ui.lines.size()) return true;
    const RtosUi::Line ln = ui.lines[at];
    const RtosView& v = ui.view;
    auto to = [&](int kind, size_t i) {
        for (size_t l = 0; l < ui.lines.size(); ++l)
            if (ui.lines[l].kind == kind && ui.lines[l].i == i) return rtos_fill(static_cast<i64>(l)), true;
        return false;
    };
    if (ln.kind == 1) {
        const RtosTask& t = v.tasks[ln.i];
        for (size_t q = 0; q < v.queues.size(); ++q)
            if (t.event_list && (t.event_list == v.queues[q].send_list || t.event_list == v.queues[q].receive_list)) return to(2, q), true;
        notify(t.name + (t.waiting.empty() ? " waits on nothing" : " waits for " + t.waiting + ", which the registry does not name"));
    } else if (ln.kind == 2) {
        const RtosQueue& q = v.queues[ln.i];
        for (size_t t = 0; t < v.tasks.size(); ++t)
            if (q.holder && v.tasks[t].tcb == q.holder) return to(1, t), true;
        notify(q.name + (q.kind.ends_with("mutex") ? " is held by no task" : ": no holder (not a mutex)"));
    }
    return true;
}

std::string App::rtos_dump(bool cursor) {
    if (!rtosui_ || !rtosui_->doc) return "no kernel tab";
    Doc* d = find_doc(rtosui_->doc);
    if (!d) return "no kernel tab";
    if (cursor) {
        const u64 l = d->ed.buf.line_of(d->ed.cursor());
        return d->ed.buf.text(d->ed.buf.line_start(l), d->ed.line_end(l) - d->ed.buf.line_start(l));
    }
    std::string out = d->ed.buf.text(0, d->ed.buf.size());
    for (char& c : out)
        if (c == '\n') c = '|';
    return out;
}

}  // namespace blit
