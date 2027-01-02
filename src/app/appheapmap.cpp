// A heap as a live map (appheapmap.hpp). A tab for a program run with
// blit's allocator, another for the board being debugged, a third for a
// GPU's memory at the cursor of a trace (gpumemory.hpp): a few lines of
// text at the top (what heap it is, how much is held, how broken up its free
// room is, who keeps growing), the map under them, and under that everyone
// who holds memory, in the map's colours. A program's, kept with its run as
// it ended (appheapkept.cpp), has a tab of its own once it is opened again.
//
// The program runs in a terminal, its allocator keeping its blocks in a file
// it shares (heapshare.h), which a worker reads four times a second while
// the tab is on show. The board is read as the Kernel tab is (apprtos.cpp):
// at each stop through the debugger, and while it runs through the live
// watch's connection. The picture is drawn on a worker (heapdraw.hpp); the
// last one stands until the next is ready, and what the mouse is on is
// always what that picture shows.
#include "appheapmap.hpp"

#include <signal.h>
#include <unistd.h>

#include <algorithm>
#include <cerrno>
#include <cmath>
#include <iterator>
#include <mutex>
#include <optional>
#include <utility>

#include "amount.hpp"
#include "appheapkept.hpp"
#include "doc.hpp"
#include "finishedruns.hpp"
#include "frame.hpp"
#include "fsio.hpp"
#include "gpumemory.hpp"
#include "grid.hpp"
#include "heapdraw.hpp"
#include "heapfile.hpp"
#include "heapmap.hpp"
#include "heaptarget.hpp"
#include "livewatch.hpp"
#include "luma.hpp"
#include "missing.hpp"
#include "remote.hpp"
#include "render.hpp"
#include "rtos.hpp"
#include "shell.hpp"
#include "strutil.hpp"
#include "uipaint.hpp"

namespace blit {

namespace {

constexpr const char* kJob = "heapmap";
constexpr const char* kDot = " \xC2\xB7 ";
constexpr size_t kFewRows = 40;  // (holders listed until all are asked for)
constexpr u8 kAccentStyle = 3, kMutedStyle = 4, kFaultStyle = 5;
constexpr u64 kSecond = 1'000'000'000;

bool alive(long pid) { return pid > 0 && (::kill(static_cast<pid_t>(pid), 0) == 0 || errno == EPERM); }

// What a picture is asked to be of, and one drawn.
struct Want {
    std::shared_ptr<const HeapView> view;
    HeapAsk ask;
    int top = 0;
    u64 about = 0;    // (an address kept where it was, `about_y` pixels down; 0: none)
    int about_y = 0;
    u64 turn = 0;     // (changes with anything here)
};
struct Drawn {
    std::shared_ptr<const HeapView> view;
    HeapAsk ask;
    HeapLayout layout;
    int top = 0;
    std::vector<u8> rgba;
};

}  // namespace

struct HeapMapFeature::Tab {
    enum Of : u8 { kProgram, kBoard, kTrace, kKept };
    explicit Tab(Of what) : of(what) {}
    Of of;
    u64 doc = 0;
    const char* title = "";
    std::shared_ptr<const HeapView> view;
    std::string state;               // after the title: "live, through OpenOCD's Tcl port"
    std::vector<std::string> empty;  // nothing read yet: why, what to do
    HeapInks inks;
    bool ages = false, all = false;
    int zoom = 0;
    std::string picked;    // the holder lit: its key
    u64 block = 0;         // the block pressed on: its address
    u64 hole = 0;          // or the hole
    std::string spot;      // and in words
    i64 cursor = -1;       // (the line its text's cursor was on)
    std::vector<i64> rows; // each line's group (-1: none)
    int map_at = 0, map_lines = 12;
    bool refill = false;
    std::string text;
    // The picture.
    Want want;
    std::optional<Drawn> drawn;
    bool drawing = false;
    u64 drawn_turn = 0;
    u32 image = 0, device = 0;
    int x = 0, y = 0, w = 0, h = 0;  // where it is painted (pixels; w 0: it is not)
    int cut = 0;                     // (of its top, scrolled out of the view)
    float mx = -1, my = -1;

    bool in(float px, float py) const { return w > 0 && px >= static_cast<float>(x) && px < static_cast<float>(x + w) && py >= static_cast<float>(y + cut) && py < static_cast<float>(y + h); }
    bool at(float px, float py, HeapSpot* s) const { return in(px, py) && drawn && drawn->ask.w == w && heap_hit(*drawn->view, drawn->layout, w, static_cast<int>(px) - x, static_cast<int>(py) - y + drawn->top, s); }
    i64 picked_group(const HeapView& v) const {
        if (picked.empty()) return -1;
        const auto g = std::ranges::find(v.groups, picked, &HeapGroup::key);
        return g == v.groups.end() ? -1 : g - v.groups.begin();
    }
};

// A program run with blit's allocator, and what its reader keeps from one
// read to the next (one read at a time, each on a worker).
struct HeapMapFeature::Program {
    std::shared_ptr<Tab> tab = std::make_shared<Tab>(Tab::kProgram);
    std::shared_ptr<HeapMapRun> run;  // (null: none begun, or its tab closed)
    std::string command;
    bool running = false;   // (its command, in the terminal)
    int status = 0;
    long pid = 0;           // the process on the map (0: the first with a heap)
    std::vector<std::pair<long, std::string>> processes;
    std::shared_ptr<HeapReader> reader = std::make_shared<HeapReader>();
    std::shared_ptr<const HeapNames> names = std::make_shared<HeapNames>();
    size_t frames = 0;      // (those asked for a name)
    std::string to_name;    // (those to ask for)
    bool naming = false, reading = false, done = false;
    std::string missing;    // what names the lines is not installed
    u64 next = 0;           // (when it is read again)
    u64 turn = 0;           // (counted: what is read of the last run, or of another process, is dropped)
};

// A kept one opened again.
struct HeapMapFeature::Kept {
    std::shared_ptr<Tab> tab = std::make_shared<Tab>(Tab::kKept);
    std::string path;
    std::shared_ptr<const HeapKeptMap> map;
};

struct HeapMapFeature::Board {
    struct Live {
        std::mutex mu;
        std::shared_ptr<HeapView> view;  // (mu)
        std::string why;                 // (mu)
        u64 gen = 0;                     // (mu)
    };
    std::shared_ptr<Tab> tab = std::make_shared<Tab>(Tab::kBoard);
    RtosLayout layout;
    RtosMemory memory;
    HeapTrend trend;
    std::shared_ptr<HeapView> reading;   // (being walked at this stop)
    std::shared_ptr<Live> live;
    u64 live_gen = 0;
    int bad = 0;            // (live reads in a row whose blocks led nowhere)
    enum : u8 { kNotAsked, kAsked, kHave, kNone } layout_is = kNotAsked;
    std::string why;
    std::vector<std::function<void()>> after_layout;
    u64 session = 0, stops = 0, read_at = 0, gen = 0;
    int rounds = 0, seen = -1;
    size_t pending = 0;
};

// A trace's memory as it was at the trace tab's cursor, which it follows.
struct HeapMapFeature::Trace {
    std::shared_ptr<Tab> tab = std::make_shared<Tab>(Tab::kTrace);
    u64 of = 0;  // the trace's tab
    std::shared_ptr<const TraceIndex> ix;
    std::shared_ptr<const GpuUse> use;
    std::shared_ptr<const GpuMemory> memory;  // (worked out by the first read)
    std::vector<u32> pools;                   // those with something in them, what takes the most first
    size_t pool = 0;
    double at = -1;  // the cursor it was last read at
    bool reading = false;
    u64 turn = 0;
};

HeapMapFeature::HeapMapFeature(BufferAccess& docs, PanelHost& panels, TaskRunner& tasks, Status& status, Workspace& workspace, FrameAccess& frame, BuildAccess& build, DebugAccess& debug, PerfAccess& perf)
    : docs_(docs), panels_(panels), tasks_(tasks), status_(status), workspace_(workspace), frame_(frame), build_(build), debug_(debug), perf_(perf), keeper_(std::make_unique<HeapKept>(docs, panels, tasks, status, workspace, debug)) {
    finished_runs().maker("heap map", {.again = [this](const FeedRun& r) { run(r.cmd, r.dir); }, .open = [this](const FeedRun&, const RunFile& f) { open_kept(f.path); }});
}

HeapMapFeature::~HeapMapFeature() {
    if (program_) keeper_->leave(program_->run);
}

std::vector<std::shared_ptr<HeapMapFeature::Tab>> HeapMapFeature::tabs() const {
    std::vector<std::shared_ptr<Tab>> out;
    if (program_) out.push_back(program_->tab);
    if (board_) out.push_back(board_->tab);
    if (trace_) out.push_back(trace_->tab);
    for (const Kept& k : kept_) out.push_back(k.tab);
    return out;
}

HeapMapFeature::Tab* HeapMapFeature::front() {
    for (const std::shared_ptr<Tab>& t : tabs())
        if (t->doc && panels_.tab_in_front(t->doc)) return t.get();
    return nullptr;
}

std::shared_ptr<HeapMapFeature::Tab> HeapMapFeature::on_show_at(float x, float y) {
    for (const std::shared_ptr<Tab>& t : tabs())
        if (t->in(x, y) && panels_.on_show(t->doc)) return t;
    return nullptr;
}

bool HeapMapFeature::busy() const {
    const auto drawing = [](const Tab& t) { return t.drawing || t.refill || (t.w > 0 && t.drawn_turn != t.want.turn); };
    return busy_ > 0 || keeper_->busy() || std::ranges::any_of(kept_, [&](const Kept& k) { return drawing(*k.tab); }) || (program_ && drawing(*program_->tab)) || (board_ && (board_->reading || drawing(*board_->tab))) || (trace_ && (trace_->reading || drawing(*trace_->tab)));
}

// ---------------------------------------------------------------- a program

void HeapMapFeature::run_ask() {
    const std::string* const open = workspace_.open_folder();
    if (is_remote(open ? *open : workspace_.default_workdir())) return status_.notify("A live heap map is of a program on this machine: the project is on another", 1);
    // (The program the Debug tab runs, with its arguments; else the one the folder's build made.)
    std::string program, args, cwd;
    build_.debug_target(&program, &args, &cwd);
    if (program.empty() || program.starts_with("-m ")) program = build_.build_program(), args.clear(), cwd.clear();
    std::string start = program.empty() ? std::string() : sh_word(program);
    if (!args.empty()) start += " " + args;
    if (start.empty() && program_) start = program_->command;
    status_.ask("Run with a live heap map (the program and its arguments)", start, [this, cwd](const std::string& typed) {
        if (typed.find_first_not_of(" \t") != std::string::npos && build_.run_config_trusted()) run(typed, cwd);
    });
}

void HeapMapFeature::run(const std::string& command, const std::string& cwd) {
    std::string err;
    const std::string library = alloc_library(&err);
    if (library.empty()) return status_.notify("No live heap map: " + err, 1);
    const std::string* const open = workspace_.open_folder();
    const std::string root = open ? *open : workspace_.default_workdir();
    const std::shared_ptr<HeapMapRun> run = keeper_->begin(root, command, cwd, &err);
    if (!run) return status_.notify("No live heap map: " + err, 1);
    if (program_) program_known(), keeper_->leave(program_->run);
    else program_ = std::make_shared<Program>();
    Program& p = *program_;
    ++p.turn;
    p.run = run;
    p.command = command, p.running = true, p.status = 0, p.pid = 0, p.done = false, p.reading = false, p.naming = false, p.next = 0, p.frames = 0;
    p.processes.clear(), p.to_name.clear(), p.missing.clear();
    p.reader = std::make_shared<HeapReader>(), p.names = std::make_shared<HeapNames>();
    // (Set for what is run, in a shell of its own: a program the shell
    // starts gets them on a Mac too, where env would drop them.)
    const std::string cmd = "(export " + std::string(kAllocPreload) + "=" + sh_word(library) + " BLIT_HEAP_DIR=" + sh_word(run->dir) + "; " + command + "\n)";
    finished_runs().by_line(cmd);  // (its entry in Recent runs is the map's, not a terminal's)
    tasks_.run_command(run->cwd, cmd, "Heap map: " + command.substr(0, 60), [this, run](int status) {
        const bool here = program_ && program_->run == run;  // (else its tab shows another run by now)
        if (here) program_known();
        keeper_->over(run, status);
        if (!here) return;
        program_->running = false, program_->status = status, program_->next = 0;
        status_.redraw();
    });
    Tab& t = *p.tab;
    t.title = "Heap map";
    t.view.reset(), t.drawn.reset(), t.inks = {}, t.picked.clear(), t.spot.clear(), t.block = t.hole = 0, t.zoom = 0;
    t.want.view.reset(), t.want.top = 0, t.want.about = 0, ++t.want.turn;
    t.empty = {"Starting " + command.substr(0, 100) + "\xE2\x80\xA6"};
    if (Doc* const d = panels_.view_open(&t.doc, t.title)) d->no_minimap = true;
    t.text.clear();
    fill(t);
}

// What the reads so far have told goes with the run, to be kept with its map
// (until it has ended: a worker has it from then on).
void HeapMapFeature::program_known() {
    const Program& p = *program_;
    if (p.run && p.running) p.run->pid = p.pid, p.run->names = p.names, p.run->reader = p.reader;
}

void HeapMapFeature::program_read() {
    Program& p = *program_;
    p.reading = true;
    ++busy_;
    struct Read {
        std::shared_ptr<HeapView> view;
        std::string why, to_name;
        size_t frames = 0;
        long pid = 0;
        std::vector<std::pair<long, std::string>> processes;
        u64 took = 0;
    };
    tasks_.job([this, turn = p.turn, dir = p.run->dir, chosen = p.pid, running = p.running, frames = p.frames, names = p.names, reader = p.reader](std::stop_token) -> std::function<void()> {
        auto r = std::make_shared<Read>();
        const u64 began = now_ns();
        std::string path;
        for (const std::string& f : heap_files(dir)) {
            HeapShareHead h;
            if (!heap_file_head(f, &h, &r->why)) continue;
            const std::string name(h.program, strnlen(h.program, sizeof h.program));
            r->processes.emplace_back(static_cast<long>(h.pid), std::string(path_base(name)));
        }
        // (Those run later have higher numbers, as a rule: the first is the
        // program, and what it starts comes after.)
        std::ranges::sort(r->processes);
        if (!r->processes.empty()) {
            const auto it = std::ranges::find(r->processes, chosen, &std::pair<long, std::string>::first);
            r->pid = it == r->processes.end() ? r->processes.front().first : chosen;
            HeapRaw raw;
            if (heap_file_read(dir + "/" + std::to_string(r->pid) + ".heap", &raw, &r->why)) {
                r->view = std::make_shared<HeapView>(heap_file_view(raw, *names));
                std::lock_guard lock(reader->mu);
                if (reader->named && reader->named != names) reader->trend.renamed(heap_file_view(raw, *reader->named), *r->view);
                reader->named = names;
                r->view->ended = raw.head.ended || !running || !alive(r->pid);
                reader->trend.take(r->view.get(), false);
                r->frames = raw.frames.size();
                if (r->frames > frames) r->to_name = heap_frames_text(raw, frames);
            }
        }
        r->took = now_ns() - began;
        return [this, turn, r, running] {
            --busy_;
            if (!program_ || program_->turn != turn) return;
            Program& now = *program_;
            now.reading = false;
            now.next = now_ns() + std::max<u64>(kSecond / 4, 4 * r->took);
            now.processes = r->processes;
            Tab& t = *now.tab;
            if (!r->view) {
                if (running) return;
                now.done = true;
                t.empty = {"The program has ended" + (now.status ? " (exit status " + std::to_string(now.status) + ")" : std::string()) + ", and its heap was never seen",
                           "blit's allocator is loaded in front of the C library's: a program linked statically, or one the system keeps from loading a library, runs without it"};
                return fill(t);
            }
            now.pid = r->pid;
            if (!r->to_name.empty()) now.to_name += r->to_name, now.frames = r->frames;
            now.done = r->view->ended && now.to_name.empty() && !now.naming;
            t.state = !r->view->ended ? "live" : now.status ? "exit status " + std::to_string(now.status) : "";
            if (now.processes.size() > 1) {
                const auto at = std::ranges::find(now.processes, r->pid, &std::pair<long, std::string>::first) - now.processes.begin();
                t.state += std::string(kDot) + "process " + std::to_string(at + 1) + " of " + std::to_string(now.processes.size()) + " (p: the next)";
            }
            show(t, r->view);
            if (!now.to_name.empty() && !now.naming) program_named();
        };
    });
}

// The lines of the frames not named yet, on a worker: the map goes on under
// the names the library's own symbols give them until then.
void HeapMapFeature::program_named() {
    Program& p = *program_;
    p.naming = true;
    ++busy_;
    tasks_.job([this, turn = p.turn, text = std::exchange(p.to_name, {})](std::stop_token) -> std::function<void()> {
        std::string missing;
        auto found = std::make_shared<HeapNames>(addresses_named_inlined(text, &missing));
        return [this, turn, found, missing] {
            --busy_;
            if (!program_ || program_->turn != turn) return;
            Program& now = *program_;
            now.naming = false;
            if (!missing.empty()) now.missing = missing;
            auto all = std::make_shared<HeapNames>(*now.names);
            all->merge(*found);
            now.names = std::move(all);
            now.next = 0, now.done = false;
        };
    });
}

// ---------------------------------------------------------------- one kept

void HeapMapFeature::open_kept(const std::string& path) {
    if (const auto k = std::ranges::find(kept_, path, &Kept::path); k != kept_.end() && panels_.tab_open(k->tab->doc)) return docs_.show_doc(k->tab->doc);
    keeper_->read(path, [this, path](const std::shared_ptr<const HeapKeptMap>& m) {
        Kept k;
        k.path = path, k.map = m;
        Tab& t = *k.tab;
        t.title = "Kept heap map";
        t.state = "kept " + heap_when(m->started) + (m->how.empty() ? "" : kDot + m->how);
        Doc* const d = panels_.view_open(&t.doc, t.title);
        if (!d) return;
        d->no_minimap = true;
        kept_.push_back(k);
        show(t, std::shared_ptr<const HeapView>(m, &m->view));
    });
}

// The map in front held against another kept one of the project's.
void HeapMapFeature::compare() {
    const Tab* const t = front();
    if (t && t->of == Tab::kKept) {
        const auto k = std::ranges::find(kept_, t, [](const Kept& x) { return x.tab.get(); });
        return keeper_->choose({std::shared_ptr<const HeapView>(k->map, &k->map->view), k->map->command, k->map->how, k->map->started}, k->path, workspace_.build_root());
    }
    if (!t || t->of != Tab::kProgram || !t->view || !program_->run) return status_.notify("A program's heap map is what is compared: run it with one, or open one kept in Recent runs (o)");
    const Program& p = *program_;
    keeper_->choose({t->view, p.command, p.running ? "still running" : p.status ? "exit status " + std::to_string(p.status) : "", p.run->started}, p.run->kept_as(p.pid), p.run->root);
}

// ---------------------------------------------------------------- the board

void HeapMapFeature::board() {
    if (!board_) board_ = std::make_shared<Board>();
    Board& b = *board_;
    b.tab->title = "Board's heap";
    if (Doc* const d = panels_.view_open(&b.tab->doc, b.tab->title)) d->no_minimap = true;
    b.tab->text.clear();
    b.seen = -1;
    if (debug_.board_stopped() && b.read_at != b.stops) board_read();
    else fill(*b.tab);
}

u64 HeapMapFeature::board_tab_on_show() { return board_ && board_->tab->doc && panels_.tab_open(board_->tab->doc) && panels_.on_show(board_->tab->doc) ? board_->tab->doc : 0; }

void HeapMapFeature::stopped(bool stopped) {
    if (!board_) board_ = std::make_shared<Board>();
    Board& b = *board_;
    if (stopped) {
        ++b.stops;
        // (Asked at the first stop, the tab open or not: gdb answers nothing while the board runs.)
        if (b.layout_is == Board::kNotAsked && !debug_.board_regs().how.empty()) board_layout({});
        if (b.tab->doc && panels_.tab_open(b.tab->doc)) board_read();
        return;
    }
    ++b.session, ++b.gen;
    b.layout_is = Board::kNotAsked;
    b.after_layout.clear();
    b.reading.reset();
    b.seen = -1;
}

// gdb asked for the kernel's structures and the allocators', once a session.
void HeapMapFeature::board_layout(std::function<void()> then) {
    Board& b = *board_;
    if (b.layout_is == Board::kHave || b.layout_is == Board::kNone) return then ? then() : void();
    if (then) b.after_layout.push_back(std::move(then));
    if (b.layout_is == Board::kAsked) return;
    b.layout_is = Board::kAsked;
    b.layout = {};
    b.why.clear();
    debug_.debugger_line(rtos_layout_command(), [this, session = b.session](bool, std::string kernel) {
        if (!board_ || board_->session != session) return;
        (void)board_->layout.read(kernel);  // (a firmware with no kernel has a heap all the same)
        debug_.debugger_line(heap_layout_command(), [this, session](bool ok, std::string out) {
            if (!board_ || board_->session != session) return;
            Board& now = *board_;
            if (ok) (void)now.layout.read(out);
            const bool have = ok && heap_known(now.layout);
            // (Refused, as it went on before gdb could answer: asked again at the next stop.)
            now.layout_is = have ? Board::kHave : ok ? Board::kNone : Board::kNotAsked;
            if (!have) {
                std::string known;
                for (const HeapAllocator& a : heap_allocators()) known += (known.empty() ? "" : ", ") + std::string(a.name);
                now.why = ok ? "This firmware has none of the allocators blit knows (" + known + "), or its symbols were left out" : "gdb gave no layout of the heap" + (out.empty() ? std::string() : ": " + out.substr(0, out.find('\n')));
            }
            for (const std::function<void()>& f : std::exchange(now.after_layout, {})) f();
        });
    });
}

void HeapMapFeature::board_read() {
    Board& b = *board_;
    const u64 gen = ++b.gen;
    b.read_at = b.stops;
    b.rounds = 0;
    b.memory.clear();
    b.reading = std::make_shared<HeapView>();
    b.reading->now = now_ns() / 1'000'000;
    b.reading->most = b.tab->view ? b.tab->view->most : 0;
    fill(*b.tab);
    board_layout([this, gen] {
        if (!board_ || board_->gen != gen) return;
        if (board_->layout_is == Board::kHave) return board_round();
        board_->reading.reset();
        fill(*board_->tab);
    });
}

// One pass over the blocks; what it wanted read, and another once it is.
void HeapMapFeature::board_round() {
    Board& b = *board_;
    const bool all = heap_target_walk(b.layout, b.memory, b.reading.get());
    if (all || ++b.rounds > 4096 || !debug_.board_stopped()) {
        std::shared_ptr<HeapView> v = std::exchange(b.reading, nullptr);
        if (!all) return fill(*b.tab);
        b.trend.take(v.get(), true);
        b.tab->state = "at the last stop";
        return show(*b.tab, std::move(v));
    }
    const std::vector<std::pair<u64, u64>> want = b.memory.wanted();
    b.memory.clear_wanted();
    const u64 gen = b.gen;
    b.pending = want.size() + 1;  // (one held until all are asked: an answer can come at once)
    const auto one = [this, gen] {
        if (board_ && board_->gen == gen && --board_->pending == 0) board_round();
    };
    for (const auto& [addr, len] : want)
        debug_.read_memory(addr, len, [this, gen, addr, len, one](std::string bytes, u64) {
            if (!board_ || board_->gen != gen) return;
            board_->memory.take(addr, bytes, len);
            one();
        });
    one();
}

// While the board runs: read beside the debugger while the tab is on show.
void HeapMapFeature::board_live() {
    Board& b = *board_;
    const LiveRegs& now = debug_.board_regs();
    const bool shown = board_tab_on_show() != 0, live = shown && now.running && !now.how.empty() && b.layout_is == Board::kHave;
    if (live && !b.live) {
        b.live = std::make_shared<Board::Live>();
        b.live_gen = 0, b.bad = 0;
        auto reader = std::make_shared<HeapLive>(b.layout);
        debug_.board_live_job({.name = kJob, .every_ms = 400, .run = [out = b.live, reader](LiveLink& link) {
                                   const auto read = [&link](u64 addr, u32 len, std::string* bytes, std::string* why) { return link.read(addr, len, bytes, why, 1000, 32); };
                                   auto v = std::make_shared<HeapView>();
                                   std::string why;
                                   (void)reader->pass(read, v.get(), &why);
                                   v->now = now_ns() / 1'000'000;
                                   std::lock_guard lock(out->mu);
                                   out->view = std::move(v), out->why = std::move(why), ++out->gen;
                                   return true;
                               }});
    } else if (!live && b.live) {
        debug_.board_live_job({.name = kJob, .every_ms = 0, .run = {}});
        b.live.reset();
    }
    if (b.live) {
        std::shared_ptr<HeapView> v;
        std::string why;
        {
            std::lock_guard lock(b.live->mu);
            if (b.live->gen != b.live_gen) b.live_gen = b.live->gen, v = std::exchange(b.live->view, nullptr), why = b.live->why;
        }
        if (v && !why.empty()) {
            b.why = "The heap could not be read just now: " + why;
            fill(*b.tab);
        } else if (v) {
            // (It changed under the read: the last whole one stays, unless it is never whole.)
            b.bad = v->broken ? b.bad + 1 : 0;
            if (!b.bad || b.bad > 5 || !b.tab->view) {
                b.why.clear();
                v->most = std::max(v->most, b.tab->view ? b.tab->view->most : 0);
                b.trend.take(v.get(), true);
                b.tab->state = "live, through " + now.how;
                show(*b.tab, std::move(v));
            }
        }
    }
    const int state = (now.session ? 1 : 0) + (now.running ? 2 : 0) + (now.how.empty() ? 0 : 4) + (b.layout_is << 3);
    if (shown && std::exchange(b.seen, state) != state) fill(*b.tab);
}

// ---------------------------------------------------------------- a trace

void HeapMapFeature::trace() {
    const PerfAccess::TraceSeen from = perf_.trace_seen(0);
    if (!from.tab || from.use->events.empty()) return status_.notify("No trace open that has GPU memory allocations: rocprofv3 --memory-allocation-trace, nsys profile --cuda-memory-usage=true and PyTorch's profiler with profile_memory=True record them", 1);
    if (!trace_) trace_ = std::make_shared<Trace>();
    Trace& t = *trace_;
    if (t.of != from.tab || t.ix != from.ix) {
        const std::shared_ptr<Tab> tab = t.tab;
        const u64 turn = t.turn;
        t = {};
        t.tab = tab, t.turn = turn + 1, t.of = from.tab, t.ix = from.ix, t.use = from.use;
        tab->view.reset(), tab->picked.clear(), tab->spot.clear(), tab->block = tab->hole = 0, tab->zoom = 0, tab->want.top = 0, tab->inks = {};
    }
    t.at = -1;
    t.tab->title = "GPU memory map";
    panels_.view_open(&t.tab->doc, t.tab->title);
    t.tab->text.clear();
    fill(*t.tab);
}

// Read at the trace's cursor, on a worker; again, once done, where the cursor went on.
void HeapMapFeature::trace_read() {
    Trace& t = *trace_;
    if (t.reading) return;
    const PerfAccess::TraceSeen from = perf_.trace_seen(t.of);
    if (from.ix != t.ix || from.cursor == t.at) return;
    t.reading = true, t.at = from.cursor;
    tasks_.job([this, turn = t.turn, ix = t.ix, use = t.use, memory = t.memory, pools = t.pools, pool = t.pool, at = static_cast<u64>(std::max(0.0, t.at))](std::stop_token) mutable -> std::function<void()> {
        if (!memory) {
            memory = std::make_shared<const GpuMemory>(gpu_memory(*ix, *use));
            for (u32 k = 0; k < memory->pools.size(); ++k)
                if (memory->pools[k].allocations) pools.push_back(k);
            std::ranges::stable_sort(pools, [&](u32 a, u32 b) { return memory->pools[a].peak > memory->pools[b].peak; });
        }
        auto v = std::make_shared<HeapView>(pools.empty() ? HeapView{} : gpu_heap_at(*ix, *use, *memory, pools[std::min(pool, pools.size() - 1)], at));
        return [this, turn, memory = std::move(memory), pools = std::move(pools), v = std::move(v)]() mutable {
            if (!trace_ || trace_->turn != turn) return;
            trace_->reading = false, trace_->memory = std::move(memory), trace_->pools = std::move(pools);
            show(*trace_->tab, std::move(v));
        };
    });
}

// The trace's cursor to the next allocation or free of this memory (1), the
// one before (-1), or where the most was in use (0).
void HeapMapFeature::trace_step(int by) {
    Trace& t = *trace_;
    const PerfAccess::TraceSeen from = perf_.trace_seen(t.of);
    if (from.ix != t.ix) return status_.notify("The trace's tab is closed: open it and ask for the map again", 1);
    if (t.pools.empty()) return;
    const u32 pool = t.pools[std::min(t.pool, t.pools.size() - 1)];
    const u64 now = static_cast<u64>(std::max(0.0, from.cursor));
    const auto when = [&](const GpuUse::Event& e) { return e.t > t.ix->start() ? e.t - t.ix->start() : 0; };
    i64 to = by ? -1 : static_cast<i64>(t.memory->pools[pool].peak_t);
    if (by > 0) {
        for (auto e = std::ranges::upper_bound(t.use->events, now, {}, when); e != t.use->events.end() && to < 0; ++e)
            if (e->pool == pool) to = static_cast<i64>(when(*e));
    } else if (by < 0) {
        for (auto e = std::ranges::lower_bound(t.use->events, now, {}, when); e != t.use->events.begin() && to < 0;)
            if ((--e)->pool == pool) to = static_cast<i64>(when(*e));
    }
    if (to < 0) return status_.notify(by > 0 ? "Nothing more is allocated or freed" : "Nothing was allocated or freed before");
    perf_.trace_cursor_to(t.of, static_cast<double>(to));
}

// ---------------------------------------------------------------- the page

void HeapMapFeature::tick() {
    keeper_->tick();
    std::erase_if(kept_, [&](const Kept& k) {
        if (panels_.tab_open(k.tab->doc) || k.tab->drawing) return false;
        if (k.tab->image && k.tab->device == frame_.renderer().device_generation()) frame_.renderer().image_drop(k.tab->image);
        return true;
    });
    if (program_) {
        Program& p = *program_;
        if (p.tab->doc && !panels_.tab_open(p.tab->doc) && !p.running && !p.reading) keeper_->leave(std::exchange(p.run, nullptr)), p.done = true;
        const bool shown = p.tab->doc && panels_.tab_open(p.tab->doc);
        const u64 now = now_ns();
        // (Not on show, once a second: whose share grows is told from all of its run.)
        if (shown && p.run && !p.done && !p.reading && now >= p.next + (panels_.on_show(p.tab->doc) ? 0 : 3 * kSecond / 4)) program_read();
    }
    if (board_ && board_->tab->doc) board_live();
    if (trace_ && trace_->tab->doc && panels_.on_show(trace_->tab->doc)) trace_read();
    for (const std::shared_ptr<Tab>& t : tabs()) {
        if (!t->doc || !panels_.tab_open(t->doc)) continue;
        // (The cursor on a holder's line lights what it holds.)
        const i64 at = panels_.tab_cursor_line(t->doc);
        if (at != t->cursor) {
            t->cursor = at;
            const i64 g = at >= 0 && static_cast<size_t>(at) < t->rows.size() ? t->rows[static_cast<size_t>(at)] : -1;
            const std::string key = g >= 0 && t->view && static_cast<size_t>(g) < t->view->groups.size() ? t->view->groups[static_cast<size_t>(g)].key : std::string();
            if (key != t->picked) t->picked = key, t->block = t->hole = 0, t->spot.clear(), t->refill = true, ++t->want.turn;
        }
        if (std::exchange(t->refill, false)) fill(*t);
    }
}

void HeapMapFeature::show(Tab& t, std::shared_ptr<const HeapView> v) {
    t.view = std::move(v);
    t.inks.take(*t.view);
    ++t.want.turn;
    if (t.block) {  // (what was pressed on: still there, or not)
        t.spot = "Freed since: " + (t.spot.starts_with("Freed since: ") ? t.spot.substr(13) : t.spot);
        for (const HeapArena& a : t.view->arenas) {
            const auto from = t.view->blocks.begin() + static_cast<std::ptrdiff_t>(a.first), to = from + static_cast<std::ptrdiff_t>(a.count);
            const auto b = std::ranges::lower_bound(from, to, t.block, {}, &HeapBlock::at);
            if (b != to && b->at == t.block) t.spot = heap_spot_words(*t.view, {&*b, b->at, b->at + b->size, heap_data(a, *b)});
        }
        if (t.spot.starts_with("Freed")) t.block = 0;
    } else if (const u64 at = std::exchange(t.hole, 0)) {
        t.spot = "Filled since: " + t.spot;
        for (const HeapArena& a : t.view->arenas) {
            const HeapSpot p = at >= a.lo && at < a.hi ? heap_at(*t.view, a, at) : HeapSpot{};
            if (!p.block && p.lo == at) t.hole = at, t.spot = heap_spot_words(*t.view, p);
        }
    }
    fill(t);
}

void HeapMapFeature::fill(Tab& t) {
    if (!t.doc || !panels_.tab_open(t.doc)) return;
    std::string text;
    std::vector<u32> off;
    std::vector<u8> style;
    std::vector<i64> rows;
    i64 cursor = -1;
    const auto line = [&](std::string_view s, u8 as = 0, i64 group = -1) {
        if (!rows.empty()) text += '\n';
        off.push_back(static_cast<u32>(text.size())), style.push_back(as);
        text += s;
        rows.push_back(group);
    };
    const bool of_board = t.of == Tab::kBoard, of_trace = t.of == Tab::kTrace, of_program = t.of == Tab::kProgram, of_kept = t.of == Tab::kKept;
    const LiveRegs* const regs = of_board ? &debug_.board_regs() : nullptr;
    if (!t.view) {
        line(t.title, kAccentStyle);
        if (of_trace) {
            line("Reading the trace\xE2\x80\xA6");
        } else if (!of_board) {
            for (const std::string& s : t.empty) line(s);
        } else if (board_->reading || (regs->running && !regs->how.empty() && board_->layout_is == Board::kHave)) {
            line("Reading the heap\xE2\x80\xA6");
        } else if (!board_->why.empty()) {
            line(board_->why);
        } else if (!regs->session) {
            line("No board is being debugged: F5 on a run configuration with a board starts a session, and its heap is read at each stop");
        } else {
            line(regs->running ? "The heap is read once the board has stopped: pause it (F6)" : "The heap could not be read");
        }
        if (of_board && regs->running && regs->how.empty()) line("It is not read live: " + regs->why_not, kMutedStyle);
        t.map_at = 0;
    } else {
        const HeapView& v = *t.view;
        const std::vector<std::string> head = heap_lines(v);
        line(head[0] + (t.state.empty() ? "" : kDot + t.state) + (of_board && board_->reading ? " (reading\xE2\x80\xA6)" : ""), kAccentStyle);
        for (size_t i = 1; i < head.size(); ++i) line(head[i], head[i].starts_with("Fragmented") ? kFaultStyle : 0);
        if (const std::string grows = heap_growth_words(v); !grows.empty()) line(grows, kFaultStyle);
        if (!v.note.empty()) line(v.note, v.broken ? kFaultStyle : kMutedStyle);
        if (of_board && !board_->why.empty()) line(board_->why, kFaultStyle);
        if (of_board && regs->running && regs->how.empty()) line("Not live: " + regs->why_not, kMutedStyle);
        if (of_program && !program_->missing.empty()) line("No source lines: " + not_installed(program_->missing, ""), kMutedStyle);
        line("+ - zoom" + std::string(kDot) + "0 all of it" + kDot + (t.ages ? "c colours by holder" : "c colours by age") + (of_board || (of_trace && std::ranges::none_of(v.groups, [](const HeapGroup& g) { return !g.place.file.empty(); })) ? "" : std::string(kDot) + "Enter the holder's line") + (of_program || of_kept ? std::string(kDot) + "s its call stack" + kDot + "d compare" : "") +
                 (of_trace ? std::string(kDot) + ", . change before, after" + kDot + "m the peak" + (trace_->pools.size() > 1 ? std::string(kDot) + "p other memory" : "") : "") +
                 (of_board && !regs->running ? std::string(kDot) + "r reads again" : "") + (of_program && program_->processes.size() > 1 ? std::string(kDot) + "p process" : ""),
             kMutedStyle);
        line(t.ages ? "Colours: from bright, just handed out, through " + time_text(static_cast<double>(heap_age_ms(v, 0.5f)) * 1e6 / v.per_ms) + " old, to dark, as old as the heap" : "Colours: who holds it, as listed below; red keeps growing, grey is the rest; a hole is faint", kMutedStyle);
        line(t.spot.empty() ? "Click a block for what it is" : t.spot, t.spot.empty() ? kMutedStyle : 0);
        t.map_at = static_cast<int>(rows.size());
        for (int i = 0; i < t.map_lines; ++i) line("");
        line(heap_columns(v), kMutedStyle);
        const std::vector<u32> order = heap_order(v);
        const size_t most = t.all ? order.size() : std::min(order.size(), kFewRows);
        for (size_t i = 0; i < most; ++i) {
            const HeapGroup& g = v.groups[order[i]];
            if (g.key == t.picked && t.cursor >= 0 && static_cast<size_t>(t.cursor) < t.rows.size() && t.rows[static_cast<size_t>(t.cursor)] >= 0) cursor = static_cast<i64>(rows.size());
            line(heap_group_words(v, g), g.growth.grows ? kFaultStyle : 0, order[i]);
        }
        if (most < order.size()) line("  a lists the other " + std::to_string(order.size() - most) + " too", kMutedStyle);
        if (order.empty()) line("  Nothing is held", kMutedStyle);
    }
    t.rows = std::move(rows);
    if (text == t.text) return;
    t.text = text;
    panels_.view_fill(t.doc, std::move(text), std::move(off), std::move(style), cursor, 0);
    t.cursor = panels_.tab_cursor_line(t.doc);
    debug_.view_faults(t.doc);
    status_.redraw();
}

// ---------------------------------------------------------------- keys and the mouse

void HeapMapFeature::pick(Tab& t, const HeapSpot& s) {
    const HeapView& v = *t.drawn->view;
    t.spot = heap_spot_words(v, s);
    t.block = s.block ? s.block->at : 0, t.hole = s.block ? 0 : s.lo;
    t.picked = s.block && s.block->group < v.groups.size() ? v.groups[s.block->group].key : std::string();
    ++t.want.turn;
    fill(t);
    t.cursor = panels_.tab_cursor_line(t.doc);
}

// Closer or further, `about` kept `about_y` down the map.
void HeapMapFeature::zoom(Tab& t, int by, u64 about, int about_y) {
    const int zoom = by ? std::clamp(t.zoom + by, 0, 24) : 0;
    if (zoom == t.zoom) return;
    t.zoom = zoom;
    t.want.about = about, t.want.about_y = about_y;
    if (!zoom) t.want.top = 0, t.want.about = 0;
    ++t.want.turn;
    status_.redraw();
}

void HeapMapFeature::stack(const Tab& t) {
    const i64 g = t.view ? t.picked_group(*t.view) : -1;
    if (g < 0) return status_.notify("Choose a holder in the list, or click a block, for its call stack");
    const HeapGroup& group = t.view->groups[static_cast<size_t>(g)];
    std::vector<std::string> lines;
    for (const HeapPlace& f : group.stack) lines.push_back(f.name + (f.file.empty() ? "" : "  " + std::string(path_base(f.file)) + ":" + std::to_string(f.line)));
    if (lines.empty()) return status_.notify("No call stack is known for " + group.place.name);
    frame_.float_box(group.stacks > 1 ? "The stack that holds the most, of " + std::to_string(group.stacks) : "The call stack that allocates it", std::move(lines), true);
}

bool HeapMapFeature::key(const SDL_KeyboardEvent& k) {
    if (keeper_->key(k)) return true;
    Tab* const t = front();
    if (!t || k.mod & (SDL_KMOD_CTRL | SDL_KMOD_ALT | SDL_KMOD_GUI) || !panels_.view_keys()) return false;
    const bool shift = k.mod & SDL_KMOD_SHIFT, of_board = t->of == Tab::kBoard, of_trace = t->of == Tab::kTrace, of_program = t->of == Tab::kProgram;
    if (of_board && k.key == SDLK_R && !shift) {
        panels_.key_taken();
        if (board_->live) return true;  // (read all the time)
        if (!debug_.board_stopped()) return status_.notify("The board's heap is read while its session is stopped", 1), true;
        return board_read(), true;
    }
    if (!t->view) return false;
    // (Zoomed about the block pressed on, or the middle of what is on show.)
    u64 about = t->block;
    int about_y = t->h / 2;
    if (t->drawn && !about) {
        HeapSpot s;
        for (int y = about_y; y < t->h && !about; y += 4)
            if (heap_hit(*t->drawn->view, t->drawn->layout, std::max(t->drawn->ask.w, 1), 0, y + t->drawn->top, &s)) about = s.lo, about_y = y;
    }
    switch (k.key) {
        case SDLK_PLUS: case SDLK_EQUALS: case SDLK_KP_PLUS: panels_.key_taken(), zoom(*t, 1, about, about_y); return true;
        case SDLK_MINUS: case SDLK_UNDERSCORE: case SDLK_KP_MINUS: panels_.key_taken(), zoom(*t, -1, about, about_y); return true;
        case SDLK_0: case SDLK_KP_0: panels_.key_taken(), zoom(*t, 0, 0, 0); return true;
        case SDLK_C: case SDLK_A: {
            if (shift) return false;
            bool& on = k.key == SDLK_C ? t->ages : t->all;
            on = !on;
            panels_.key_taken();
            ++t->want.turn;
            return fill(*t), true;
        }
        case SDLK_S:
            if (shift || of_board || of_trace) return false;
            return panels_.key_taken(), stack(*t), true;
        case SDLK_D:
            if (shift || of_board || of_trace) return false;
            return panels_.key_taken(), compare(), true;
        case SDLK_COMMA: case SDLK_PERIOD: case SDLK_M:
            if (shift || !of_trace) return false;
            return panels_.key_taken(), trace_step(k.key == SDLK_M ? 0 : k.key == SDLK_COMMA ? -1 : 1), true;
        case SDLK_P: {
            if (of_trace && !shift && trace_->pools.size() > 1) {
                panels_.key_taken();
                trace_->pool = (std::min(trace_->pool, trace_->pools.size() - 1) + 1) % trace_->pools.size();
                trace_->at = -1;  // (read again)
                t->picked.clear(), t->spot.clear(), t->block = t->hole = 0, t->zoom = 0, t->want.top = 0;
                return true;
            }
            if (!of_program || shift || program_->processes.size() < 2) return false;
            panels_.key_taken();
            Program& p = *program_;
            const size_t at = static_cast<size_t>(std::ranges::find(p.processes, p.pid, &std::pair<long, std::string>::first) - p.processes.begin());
            p.pid = p.processes[(at + 1) % p.processes.size()].first;
            p.reader = std::make_shared<HeapReader>(), p.names = std::make_shared<HeapNames>();  // (its addresses are its own)
            ++p.turn, p.reading = p.naming = false;
            p.frames = 0, p.to_name.clear(), p.next = 0, p.done = false;
            t->picked.clear(), t->spot.clear(), t->block = t->hole = 0, t->zoom = 0, t->want.top = 0, t->inks = {};
            return true;
        }
        case SDLK_RETURN: case SDLK_KP_ENTER: {
            panels_.key_taken();
            const i64 g = t->picked_group(*t->view);
            if (g < 0) return true;
            const HeapPlace& p = t->view->groups[static_cast<size_t>(g)].place;
            if (p.file.empty()) return status_.notify(of_board ? "Who allocated a board's block is not kept: only what it is to the kernel, or its size" : (of_trace ? std::string("The trace") : p.name) + (of_trace ? " does not say which line allocated it" : ": its source line is not known")), true;
            if (!docs_.open_place(p.file, p.line, 0)) status_.notify("Not here: " + p.file, 1);
            return true;
        }
        default: return false;
    }
}

bool HeapMapFeature::wheel(const SDL_MouseWheelEvent& w) {
    float mx = 0, my = 0;
    frame_.mouse_at(&mx, &my);
    const std::shared_ptr<Tab> t = on_show_at(mx, my);
    if (!t || !t->drawn) return false;
    if (SDL_GetModState() & (SDL_KMOD_GUI | SDL_KMOD_CTRL)) {
        HeapSpot s;
        const bool on = t->at(mx, my, &s);
        zoom(*t, w.y > 0 ? 1 : -1, on ? s.lo : 0, static_cast<int>(my) - t->y);
        return true;
    }
    // (More of it than there is room for moves; at its end, the page does.)
    const int most = std::max(0, t->drawn->layout.height - t->h);
    const int to = std::clamp(t->want.top - static_cast<int>(std::lround(w.y * static_cast<float>(workspace_.config().scroll_lines * 16) * frame_.density())), 0, most);
    if (to == t->want.top || w.y == 0) return false;
    t->want.top = to, t->want.about = 0;
    ++t->want.turn;
    status_.redraw();
    return true;
}

bool HeapMapFeature::pinch(float by) {
    float mx = 0, my = 0;
    frame_.mouse_at(&mx, &my);
    const std::shared_ptr<Tab> t = on_show_at(mx, my);
    if (!t) return false;
    HeapSpot s;
    const bool on = t->at(mx, my, &s);
    if (by > 1.05f || by < 0.95f) zoom(*t, by > 1 ? 1 : -1, on ? s.lo : 0, static_cast<int>(my) - t->y);
    return true;
}

bool HeapMapFeature::mouse_down(const SDL_MouseButtonEvent& b) {
    const float x = b.x * frame_.density(), y = b.y * frame_.density();
    const std::shared_ptr<Tab> t = b.button == SDL_BUTTON_LEFT ? on_show_at(x, y) : nullptr;
    HeapSpot s;
    if (!t || !t->at(x, y, &s)) return false;
    docs_.show_doc(t->doc);
    pick(*t, s);
    return true;
}

void HeapMapFeature::mouse_motion(const SDL_MouseMotionEvent& m) {
    const float x = m.x * frame_.density(), y = m.y * frame_.density();
    for (const std::shared_ptr<Tab>& t : tabs()) {
        const bool in = t->in(x, y) && panels_.on_show(t->doc);
        if (!in && t->mx < 0) continue;
        t->mx = in ? x : -1, t->my = in ? y : -1;
        status_.redraw();
    }
}

// ---------------------------------------------------------------- painting

void HeapMapFeature::draw(const std::shared_ptr<Tab>& t) {
    if (t->drawing || t->drawn_turn == t->want.turn) return;
    t->drawing = true;
    tasks_.job([this, t, want = t->want, inks = t->inks](std::stop_token) -> std::function<void()> {
        auto d = std::make_shared<Drawn>();
        d->view = want.view, d->ask = want.ask;
        d->layout = heap_layout(*want.view, want.ask);
        d->top = want.top;
        if (want.about)
            if (const std::vector<HeapRect> r = heap_rects(*want.view, d->layout, want.ask.w, want.about, want.about + 1); !r.empty()) d->top = r.front().y + d->layout.row / 2 - want.about_y;
        d->top = std::clamp(d->top, 0, std::max(0, d->layout.height - want.ask.h));
        d->rgba = heap_draw(*want.view, d->layout, want.ask, inks, d->top);
        return [this, t, d, turn = want.turn] {
            t->drawing = false;
            t->drawn = std::move(*d), t->drawn_turn = turn, t->device = 0;  // (put on the GPU as it is painted)
            if (t->want.turn == turn) t->want.top = t->drawn->top, t->want.about = 0;
            status_.redraw();
        };
    });
}

void HeapMapFeature::marks(FrameDesc& fd, UiPaint& ui, const Theme& theme, const Font& font, float scale) {
    Renderer& gpu = frame_.renderer();
    for (const std::shared_ptr<Tab>& t : tabs()) {
        t->w = 0;
        if (!t->view || !t->doc) continue;
        for (u32 vi = 0; vi < fd.view_count && vi < kMaxViews; ++vi) {
            const TextView& v = fd.views[vi];
            if (v.grid.doc != t->doc) continue;
            const Font& f = v.font ? *v.font : font;
            const int cw = f.cell_w(), ch = f.cell_h(), px = std::max(1, static_cast<int>(std::lround(scale)));
            // The room between the lines at its top and the list, as much as
            // leaves some of the list on show.
            const int fits = v.h / std::max(ch, 1), listed = static_cast<int>(std::min<size_t>(t->rows.size() - static_cast<size_t>(std::min<int>(t->map_at + t->map_lines, static_cast<int>(t->rows.size()))), 9));
            const int lines = std::clamp(fits - t->map_at - listed, 8, 200);
            if (lines != t->map_lines) t->map_lines = lines, t->refill = true, status_.redraw();
            const int x0 = v.x - static_cast<int>(v.origin[0]) + static_cast<int>(v.grid.lead) * cw, w = v.x + v.w - cw - x0;
            const auto y_of = [&](i64 r) { return v.y - static_cast<int>(v.origin[1]) + static_cast<int>(r) * ch; };
            const float pt = std::clamp(f.px() / std::max(scale, 0.5f) * 0.82f, 9.0f, 14.0f);
            const float *const fg = theme.fg, *const muted = theme.palette[kInkMuted];
            const bool dark = is_dark(theme.bg);
            ui.after(fd.popup_count);
            ui.clip(v.x, v.y, v.x + v.w, v.y + v.h);
            // The list's colours, beside each.
            if (!t->ages)
                for (size_t l = static_cast<size_t>(std::max(t->map_at, 0)); l < t->rows.size(); ++l) {
                    const i64 r = t->rows[l] >= 0 ? v.grid.row_of(l) : -1;
                    if (r < 0) continue;
                    const HeapInks::Rgb c = t->inks.of(*t->view, static_cast<u32>(t->rows[l]), dark);
                    const float rgba[4] = {c[0], c[1], c[2], 1};
                    const int size = std::min(cw + cw / 2, ch - 6 * px);
                    ui.rect(x0, y_of(r) + (ch - size) / 2, size, size, rgba, static_cast<float>(2 * px));
                }
            // Where the map is: from any of its lines on show (its first may be scrolled out).
            i64 row = -1;
            int line = 0;
            for (; line < t->map_lines && row < 0; ++line) row = v.grid.row_of(static_cast<u64>(t->map_at + line));
            const int top = row < 0 ? 0 : y_of(row) - (line - 1) * ch, h = t->map_lines * ch - ch / 4;
            if (row >= 0 && w >= 120 * px) {
                t->x = x0, t->y = top, t->w = w, t->h = h, t->cut = std::max(0, v.y - top);
                const int label = static_cast<int>(std::lround(pt * scale * 1.5f));
                HeapAsk a{.w = w, .h = h, .label = label, .px = px, .zoom = t->zoom, .ages = t->ages, .dark = dark, .picked = t->picked_group(*t->view)};
                for (size_t c = 0; c < 3; ++c) a.hole[c] = std::lerp(theme.bg[c], muted[c], 0.16f);
                const HeapAsk& was = t->want.ask;
                if (was.w != a.w || was.h != a.h || was.label != a.label || was.px != a.px || was.dark != a.dark || was.hole != a.hole) ++t->want.turn;
                t->want.ask = a, t->want.view = t->view;
                draw(t);
                if (t->drawn && t->drawn->ask.w == w) {
                    const Drawn& d = *t->drawn;
                    if (!t->device || t->device != gpu.device_generation()) {
                        if (t->image && t->device && t->device != gpu.device_generation()) t->image = 0;  // (of a device gone)
                        if (t->image) gpu.image_drop(t->image);
                        t->image = gpu.image_add(d.rgba.data(), d.ask.w, d.ask.h, false);
                        t->device = gpu.device_generation();
                    }
                    const int y0 = std::max(top, v.y), y1 = std::min(top + h, v.y + v.h);
                    if (t->image && fd.picture_count < std::size(fd.pictures)) {
                        PictureDraw& p = fd.pictures[fd.picture_count++];
                        p = PictureDraw{};
                        p.image = t->image;
                        p.rect[0] = static_cast<float>(x0), p.rect[1] = static_cast<float>(top), p.rect[2] = static_cast<float>(x0 + w), p.rect[3] = static_cast<float>(top + d.ask.h);
                        p.clip[0] = std::max(x0, v.x), p.clip[1] = y0, p.clip[2] = std::min(x0 + w, v.x + v.w), p.clip[3] = y1;
                        p.after = fd.popup_count;
                        p.clear = true;
                    }
                    ui.unclip();
                    ui.clip(v.x, y0, v.x + v.w, y1);
                    for (const HeapStrip& s : d.layout.strips) {
                        const int y = top + s.y - d.top;
                        if (y > y1 || y < y0) continue;
                        ui.text(x0, y - label, label, heap_arena_words(d.view->arenas[s.arena]), pt, muted, false, w);
                    }
                    const auto outline = [&](u64 lo, u64 hi, const float c[4]) {
                        for (const HeapRect& r : heap_rects(*d.view, d.layout, w, lo, hi)) {
                            const int rx = x0 + r.x, ry = top + r.y - d.top, rh = r.h - px;
                            ui.rect(rx, ry, r.w, px, c), ui.rect(rx, ry + rh - px, r.w, px, c);
                            ui.rect(rx, ry, px, rh, c), ui.rect(rx + r.w - px, ry, px, rh, c);
                        }
                    };
                    if (const u64 at = t->block ? t->block : t->hole)  // (what was pressed on, while it is there)
                        for (const HeapArena& arena : d.view->arenas) {
                            if (at < arena.lo || at >= arena.hi) continue;
                            const HeapSpot p = heap_at(*d.view, arena, at);
                            if (p.lo == at && !p.block == !t->block) outline(p.lo, p.hi, fg);
                        }
                    HeapSpot s;
                    if (t->mx >= 0 && t->at(t->mx, t->my, &s)) {
                        outline(s.lo, s.hi, fg);
                        const std::string said = heap_spot_words(*d.view, s);
                        const int tw = std::min(ui.text_w(said, pt), w), high = label + 4 * px;
                        const int tx = std::clamp(static_cast<int>(t->mx) - tw / 2, x0, std::max(x0, x0 + w - tw - 12 * px));
                        int ty = static_cast<int>(t->my) + d.layout.row / 2 + 10 * px;
                        if (ty + high > y1) ty = static_cast<int>(t->my) - d.layout.row / 2 - high - 4 * px;
                        ui.frame(tx, ty, tw + 12 * px, high, muted, theme.bg, static_cast<float>(3 * px), px);
                        ui.text(tx + 6 * px, ty, high, said, pt, fg, false, w);
                    }
                } else {
                    ui.text(x0, top, label, "Drawing\xE2\x80\xA6", pt, muted);
                }
            }
            ui.unclip();
            break;
        }
    }
}

// (The tests: the lines of the tab in front, the map's own left out;
// "picture": how much of the map each colour has; "click:TEXT", a press on
// the first block whose words have TEXT ("hole", the largest hole).)
std::string HeapMapFeature::dump(const std::string& arg) {
    if (keeper_->in_front()) return arg.empty() ? keeper_->dump() : "nothing to draw";
    Tab* const t = front();
    if (!t) return "no heap map";
    if (arg == "picture" || arg.starts_with("click:")) {
        const bool reading = (board_ && t == board_->tab.get() && board_->reading) || (trace_ && t == trace_->tab.get() && trace_->reading);
        if (!t->view && !reading) return "nothing to draw";
        if (!t->drawn || t->drawing || t->refill || t->drawn_turn != t->want.turn || reading) return "not drawn";
        const Drawn& d = *t->drawn;
        if (arg == "picture") {
            size_t all = 0, hole = 0, red = 0;
            for (size_t i = 0; i < d.rgba.size(); i += 4) {
                if (!d.rgba[i + 3]) continue;
                ++all;
                const auto is = [&](const HeapInks::Rgb& c) { return std::abs(d.rgba[i] - std::lround(255 * c[0])) <= 1 && std::abs(d.rgba[i + 1] - std::lround(255 * c[1])) <= 1 && std::abs(d.rgba[i + 2] - std::lround(255 * c[2])) <= 1; };
                hole += is(d.ask.hole);
                red += d.rgba[i] > 180 && d.rgba[i + 1] < 110 && d.rgba[i + 2] < 110;
            }
            u64 used = 0, free = 0;  // (of the heap itself, for the map to be held against)
            for (const HeapArena& x : d.view->arenas) used += x.used, free += x.free;
            const auto part = [](u64 n, u64 of) { return std::to_string(of ? (n * 100 + of / 2) / of : 0) + "%"; };
            return std::to_string(d.layout.strips.size()) + " arenas, " + std::to_string(d.layout.row_bytes) + " bytes a row, holes " + part(hole, all) + " of the map, " + part(free, used + free) + " of the heap, growing " + part(red, all);
        }
        const std::string text = arg.substr(6);
        // (A pixel can stand for several small blocks: one that says TEXT where it is pressed on.)
        const auto press = [&](u64 at) {
            for (const HeapRect& r : heap_rects(*d.view, d.layout, d.ask.w, at, at + 1)) {
                HeapSpot s;
                if (heap_hit(*d.view, d.layout, d.ask.w, r.x, r.y + 1, &s) && (text == "hole" || heap_spot_words(*d.view, s).find(text) != std::string::npos)) return pick(*t, s), true;
            }
            return false;
        };
        u64 hole = 0, size = 0;
        for (const HeapArena& a : d.view->arenas) {
            u64 at = a.lo;
            for (size_t i = a.first; i <= a.first + a.count; ++i) {
                const HeapBlock* const b = i < a.first + a.count ? &d.view->blocks[i] : nullptr;
                const u64 lo = b ? b->at : a.hi;
                if (text == "hole" && !a.apart && lo > at && lo - at > size) hole = at + (lo - at) / 2, size = lo - at;
                if (b && text != "hole" && heap_spot_words(*d.view, {b, b->at, b->at + b->size, heap_data(a, *b)}).find(text) != std::string::npos && press(b->at + b->size / 2)) return t->spot;
                if (b) at = b->at + b->size;
            }
        }
        if (hole && press(hole)) return t->spot;
        return "nothing with " + text;
    }
    std::string out;
    const std::string text = panels_.tab_text(t->doc);
    size_t n = 0;
    for (size_t at = 0; at <= text.size(); ++n) {
        const size_t end = std::min(text.find('\n', at), text.size());
        if (!t->view || n < static_cast<size_t>(t->map_at) || n >= static_cast<size_t>(t->map_at + t->map_lines)) out += (out.empty() ? "" : "|") + text.substr(at, end - at);
        at = end + 1;
    }
    return out;
}

}  // namespace blit
