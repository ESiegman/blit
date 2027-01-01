// A board's RTT channels and semihosting output as tabs (the embedded
// design's E6; rtt.hpp says what each tool offers, linktab.hpp what a tab
// is). They open two ways:
//
//   - with a board's debug session (F5, or attaching), when its board
//     object asks for them ("rtt", "semihosting" in .blit/run.json): the
//     preset's server is told to serve them (boarddebug.cpp puts in what
//     rtt.cpp plans), and the tabs connect to it, or listen for it;
//   - on their own, for a board that runs ("Open the board's RTT"): the
//     preset's tool started for RTT alone, with no gdb: OpenOCD with its
//     Tcl port, J-Link's GDB server, pyOCD's gdb server, or probe-rs's DAP
//     server, whose RTT comes as events.
//
// A board on another machine (an ssh project's): its tool runs there (the
// session's server, or the one started for RTT alone), and each tab, and
// OpenOCD's driver, connects to its port there through blit's agent run
// as a TCP pump (forward_dial: blit-agent --connect). Its ELF is fetched
// here first, on a worker, with its files there (pyOCD's config) written
// (make_ready), so that nothing waits on the main thread. An ELF here is
// read on one too, once for each build of it.
//
// OpenOCD's channels are not known until the control block is read, so a
// driver (RttDriver) talks to its Tcl port: it sets RTT up, starts it again
// until the program has made its block, lists the channels and starts a
// server for each, and the main thread opens (or finds again) a tab for
// each. From then on it reads the control block twenty times a second
// (`read_memory`, which stops nothing), and more often while a channel's
// ring fills up: how full each is, and what the firmware could not write
// (streamloss.hpp), go to the tabs. Tabs stay when a session ends: their
// links try again, and take up where they were when the next session serves
// the same ports.
#include <SDL3/SDL.h>

#include <algorithm>
#include <map>
#include <optional>
#include <poll.h>
#include <sys/wait.h>
#include <unistd.h>
#include <mutex>
#include <thread>

#include "apprtt.hpp"
#include "boarddebug.hpp"
#include "build.hpp"
#include "crashscan.hpp"
#include "dap.hpp"
#include "doc.hpp"
#include "elf.hpp"
#include "esptools.hpp"
#include "flash.hpp"
#include "fnv.hpp"
#include "forward.hpp"
#include "fsio.hpp"
#include "hops.hpp"
#include "json.hpp"
#include "linktab.hpp"
#include "livewatch.hpp"
#include "loopback.hpp"
#include "missing.hpp"
#include "probes.hpp"
#include "mainqueue.hpp"
#include "remote.hpp"
#include "serialtab.hpp"
#include "rtt.hpp"
#include "strutil.hpp"
#include "threadstart.hpp"
#include "wake.hpp"

namespace blit {

namespace {

void wake() {
    post_wake(Wake::kRtt);
}

// A port no one listens on here, and none handed out before by this blit
// (two asked for one after the other are never the same).
u16 fresh_port() {
    static std::mutex mu;
    static std::vector<u16> given;
    std::lock_guard lock(mu);
    for (int tries = 0; tries < 16; ++tries) {
        const u16 p = loopback_free_port();
        if (!p) return 0;
        if (std::ranges::find(given, p) != given.end()) continue;
        given.push_back(p);
        if (given.size() > 256) given.erase(given.begin());
        return p;
    }
    return 0;
}

// OpenOCD's RTT, through its Tcl port (rtt.hpp): on each connection (each
// OpenOCD started), `rtt setup`, then `rtt start` and `rtt channels` every
// 300 ms until the control block is found, then a server for each
// up-channel, on the board's port + its number, else a free port. What it
// found is handed to the main thread once OpenOCD has answered for every
// server (each listening, or said why not): a tab opened sooner would find
// its server not there yet, and be refused, and try again a while later.
struct RttDriver {
    std::string board;
    u16 base = 0;  // (0: each channel's server on a free port)
    u64 addr = 0, size = 0;
    std::unique_ptr<Loopback> link;
    std::mutex mu;
    std::string buf;  // (the link's thread) answers not ended yet
    enum : u8 { kIdle, kSetup, kStart, kChannels, kWaiting, kServers, kDone, kNone } step = kIdle;  // (mu) (kNone: this OpenOCD has no RTT to set up)
    u64 due = 0;              // (mu) when kWaiting asks again
    int servers_left = 0;     // (mu)
    std::vector<RttChannel> found;  // (mu) for the main thread, once
    std::vector<u16> ports;         // (mu) and each one's server
    std::vector<RttChannel> starting;  // (mu) found, while their servers are being started
    std::vector<u16> starting_ports;   // (mu)
    bool news = false;              // (mu)
    std::vector<std::string> said;  // (mu) for the main thread: what went wrong
    // The rings looked at (mu): the block's bytes asked for, and the answer
    // waited for; where it was found (from `addr` on); each channel's watch.
    u32 ptr = 4;
    u64 block = 0;
    u32 asked = 0;  // (bytes; 0: nothing asked)
    u64 asked_at = 0;
    int refused = 0;
    std::map<int, RttRingWatch> rings;
    int channels = 0;
    std::vector<std::pair<int, StreamLoss>> lost;  // (for the main thread)
    u64 rings_told = 0;
    u32 tries = 0;                  // (mu) the times `rtt start` found nothing (the tests')
    std::jthread ticker;

    ~RttDriver() {  // (its threads stopped before what they use goes)
        ticker.request_stop();
        if (ticker.joinable()) ticker.join();
        link.reset();
    }

    void send(const std::string& line) {
        if (link) link->send(tcl_command(line));
    }
    void opened() {
        std::lock_guard lock(mu);
        buf.clear();
        step = kSetup;
        tries = 0;
        block = 0, asked = 0, refused = 0;
        rings.clear();
        send("rtt setup " + hex_u64(addr) + " " + std::to_string(size ? size : 0x400) + " {SEGGER RTT}");
    }
    void closed() {
        std::lock_guard lock(mu);
        step = kIdle;
    }
    void data(const char* p, size_t n) {
        std::lock_guard lock(mu);
        buf.append(p, n);
        for (const std::string& a : tcl_answers(buf)) answer(a);
    }
    // (mu held)
    void answer(const std::string& a) {
        switch (step) {
            case kSetup:
                // (An OpenOCD whose rtt has only its server, as Espressif's
                // for the ESP32 chips: each of setup, start and channels
                // answered with that command's usage, "rtt\n  rtt server\n
                // rtt server start <port> <channel> [message]..."
                // (v0.12.0-esp32-20260831, on the owner's ESP32-S3,
                // 2026-11-23). Asking again would never find a block.)
                if (a.find("rtt server start <port>") != std::string::npos && a.find("rtt setup") == std::string::npos) {
                    said.push_back("This OpenOCD has no RTT of its own (only rtt server), so the board's RTT cannot be read through it");
                    news = true;
                    step = kNone;
                    break;
                }
                if (!a.empty() && a.find("rtt:") != std::string::npos) said.push_back("OpenOCD: " + a), news = true;
                step = kStart;
                send(live_tcl_quiet("rtt start"));
                break;
            case kStart:
                step = kChannels;
                send("rtt channels");
                break;
            case kChannels: {
                std::vector<RttChannel> up, down;
                if (!tcl_channels(a, &up, &down) || up.empty()) {  // (not made yet by the program: asked again)
                    ++tries;
                    step = kWaiting;
                    due = now_ns() + 300'000'000ull;
                    break;
                }
                step = kServers;
                servers_left = static_cast<int>(up.size());
                starting_ports.clear();
                for (const RttChannel& c : up) {
                    const u16 port = base ? static_cast<u16>(base + c.number) : fresh_port();
                    starting_ports.push_back(port);
                    send("rtt server start " + std::to_string(port) + " " + std::to_string(c.number));
                }
                starting = up;
                break;
            }
            case kServers:
                // (A port another program has: OpenOCD says so, "couldn't bind", and the tab waits.)
                if (!a.empty() && (a.find("rror") != std::string::npos || a.find("couldn't") != std::string::npos)) said.push_back("OpenOCD: " + a), news = true;
                if (--servers_left <= 0) {  // (every server answered for: the tabs, each with its server there)
                    channels = starting.empty() ? 0 : starting.back().number + 1;  // (their rings, looked at from now on)
                    step = kDone;
                    found = std::move(starting);
                    ports = std::move(starting_ports);
                    news = true;
                }
                break;
            case kDone:
                if (asked && !a.empty()) ring_answer(a);  // (nothing: the second answer, live_tcl_ask's)
                break;
            default:
                break;
        }
    }
    // (mu held) The control block's bytes: where in them it is, once, then
    // each channel's ring.
    void ring_answer(const std::string& a) {
        std::string bytes, why;
        const u32 n = std::exchange(asked, 0);
        if (!live_tcl_bytes(a, n, &bytes, &why, 32)) {  // (busy, or an OpenOCD before 0.12, which has no read_memory)
            ++refused;
            return;
        }
        refused = 0;
        if (!block) {
            if (const size_t at = bytes.find("SEGGER RTT"); at != std::string::npos) block = addr + at;
            else refused = 5;
            return;
        }
        const u64 now = StreamTab::wall_ns();
        const std::vector<RttRing> all = rtt_rings(bytes, ptr);
        std::vector<StreamLoss> found_lost;
        for (size_t i = 0; i < all.size(); ++i) {
            rings[static_cast<int>(i)].take(all[i], now, &found_lost);
            for (StreamLoss& l : found_lost) lost.emplace_back(static_cast<int>(i), std::move(l)), news = true;
            found_lost.clear();
        }
        if (now > rings_told + 500'000'000) rings_told = now, news = true;
    }
    // (mu held)
    void ring_ask() {
        const u64 now = now_ns();
        if (asked && now < asked_at + 2'000'000'000) return;
        if (!addr || !channels || refused >= 5) return;
        asked = block ? rtt_rings_size(channels, ptr) : static_cast<u32>(std::clamp<u64>((size + 3) & ~3ull, 256, 65536));
        asked_at = now;
        send(live_tcl_ask(block ? block : addr, 32, asked / 4));
    }
    bool close() {
        std::lock_guard lock(mu);
        const u64 now = StreamTab::wall_ns();
        return step == kDone && std::ranges::any_of(rings, [&](const auto& r) { return r.second.close(now); });
    }
    void tick() {
        std::lock_guard lock(mu);
        if (step == kDone) ring_ask();
        if (step == kWaiting && now_ns() >= due) {
            step = kStart;
            send(live_tcl_quiet("rtt start"));
        }
    }
};

// A tool started for RTT on a running board, with no debug session; its
// errors kept, for why it ended.
struct RttServer {
    std::string board, preset;
    BuildTask task;  // (its board, for the desk: devicedesk.hpp)
    u64 key = 0;
    std::string host;  // ("" here) the machine it runs on: through the agent there
    Spawned proc;
    std::shared_ptr<Remote> conn;
    RemoteProc rproc;
    std::mutex mu;
    std::string err;  // (mu)
    std::atomic<bool> ended{false};
    int code = 0;
    std::jthread reader;
    ~RttServer() {
        if (conn && rproc.id && !ended) conn->kill(rproc.id, SIGTERM);
        reader.request_stop();
        if (reader.joinable()) reader.join();
        spawn_end(proc);
        if (conn && rproc.id) {
            for (const int fd : {rproc.in, rproc.out, rproc.err})
                if (fd >= 0) ::close(fd);
            if (!ended) {  // (reaped on a thread of its own: it may be slow to end)
                thread_start([c = conn, id = rproc.id] {
                    c->end(id, 0, 1000);
                }).detach();
            }
        }
    }
};

}  // namespace

// A board made ready on a worker (make_ready): its probe found, what its
// ELF says, and on another machine its ELF fetched here and its streams
// planned (their files there).
struct RttReady {
    BuildTask task;
    std::string local, why;  // local: its ELF's copy here
    i64 stamp = 0;           // (an ELF here: as it was read)
    RttElf elf;
    BoardStreams streams;
    u64 ask = 0;  // (a session's: session_ready)
};

struct RttFeature::RttUi {
    // The board whose RTT was asked for by its command, the first of its tabs
    // not made yet (OpenOCD names its channels a moment later), and until when.
    std::string keys_for;
    u64 keys_by = 0, keys_doc = 0;
    // Being made ready, one for each board: asked for again, the one before
    // is given up. (`session`: for its debug session, not RTT alone.)
    struct Pending {
        u64 number = 0;
        bool session = false;
        std::stop_source work;
    };
    std::map<std::string, Pending> pending;
    u64 asked = 0;
    std::map<std::string, RttReady> far;  // by board: on another machine, made ready for its session, which takes it
    // What the ELFs say, by path (each read once, on a worker), and the copy
    // here of one on another machine.
    struct Read {
        i64 stamp = 0;
        RttElf says;
        std::string local;
    };
    std::map<std::string, Read> elves;
    std::vector<std::shared_ptr<RttDriver>> drivers;
    std::vector<std::shared_ptr<RttServer>> servers;
    // probe-rs's DAP server, for RTT on a running board: its events.
    std::string prs_board;
    std::unique_ptr<Dap> prs;
    std::map<i64, u64> prs_tabs;  // channel → its tab (the Doc's id)
    std::string prs_said;
    BuildTask prs_task;  // (its board, for the desk: devicedesk.hpp)
    u64 prs_key = 0;
    u64 next_key = 1;
    std::map<u64, BuildTask> lent;  // servers ended for a flash or a debug session, to start again after it
};

// Its servers hold their boards' probes: a flash, a Board action or a
// debug session has them end, and start again after it.
RttFeature::RttFeature(BufferAccess& docs, PanelHost& panels, Status& status, Workspace& workspace, BuildAccess& build, DebugAccess& debug,
                       BoardAccess& board, TermAccess& terms, TaskRunner& tasks, DeviceAccess& devices)
    : docs_(docs), panels_(panels), status_(status), workspace_(workspace), build_(build), debug_(debug), board_(board), terms_(terms),
      tasks_(tasks), devices_(devices) {
    devices_.devices().holder({
        .name = "rtt",
        .claims =
            [this] {
                std::vector<DeviceClaim> out;
                if (!rttui_) return out;
                auto add = [&](const BuildTask& c, u64 key) {
                    out.push_back(board_claim(c.board, workspace_.build_root(), c.name + "'s RTT"));
                    out.back().part = DevicePart::kDebug;
                    out.back().key = key;
                };
                for (const std::shared_ptr<RttServer>& s : rttui_->servers)
                    if (!s->ended) add(s->task, s->key);
                if (rttui_->prs && !rttui_->prs->ended()) add(rttui_->prs_task, rttui_->prs_key);
                return out;
            },
        .let_go = [this](const DeviceClaim& c, std::function<void(std::string)> gone) { let_go(c.key, std::move(gone)); },
        .take_back =
            [this](const DeviceClaim& c, const DeviceLeft& left) {
                if (!rttui_) return;
                const auto it = rttui_->lent.find(c.key);
                if (it == rttui_->lent.end()) return;
                const BuildTask task = std::move(it->second);
                rttui_->lent.erase(it);
                if (left.how == DeviceAfter::kUnknown) return status_.notify(c.what + " is not opened again: what is on the board now is not known", 1);
                begin(task);
            },
    });
}

void RttFeature::let_go(u64 key, std::function<void(std::string why)> gone) {
    if (!rttui_) return gone({});
    RttUi& u = *rttui_;
    if (u.prs && u.prs_key == key) {
        u.lent[key] = u.prs_task;
        return probe_rs_stop(std::move(gone));
    }
    const auto it = std::ranges::find_if(u.servers, [&](const std::shared_ptr<RttServer>& s) { return s->key == key; });
    if (it != u.servers.end()) {
        u.lent[key] = (*it)->task;
        std::erase_if(u.drivers, [&](const std::shared_ptr<RttDriver>& d) { return d->board == (*it)->board; });
        u.servers.erase(it);  // (ended as it goes)
    }
    gone({});
}

// probe-rs's server let go of the board; `gone` once its process has ended.
void RttFeature::probe_rs_stop(std::function<void(std::string why)> gone) {
    RttUi& u = *rttui_;
    u.prs->request("disconnect", "{\"terminateDebuggee\":false}");
    u.prs->stop(500, 3000, [q = tasks_.main_queue().handle(), gone = std::move(gone)] {
        if (gone) q.post([gone] { gone({}); });
    });
    u.prs.reset();
    for (const auto& [ch, doc] : u.prs_tabs)
        for (const auto& [d, t] : terms_.term_links())
            if (d->id == doc) t->push_gone("probe-rs stopped");
}

// ---------------------------------------------------------------- planning

// What an ELF says of RTT, as it was last read (make_ready); of one
// not read yet, nothing.
RttElf RttFeature::says(const std::string& elf) const {
    if (!rttui_) return {};
    const auto it = rttui_->elves.find(elf);
    return it == rttui_->elves.end() ? RttElf{} : it->second.says;
}

// The streams a board's session (or server) serves, from its ELF here as
// it was last read (`read_now`: as it is, the tests'). (On another
// machine: planned by make_ready.)
BoardStreams RttFeature::streams(const BuildTask& c, const std::string& elf, const std::string& preset, bool standalone, bool read_now) {
    RttElf re = says(elf);
    if (std::string unread; read_now && !is_remote(elf))
        if (const auto e = Elf::read_file(elf, &unread)) re = rtt_elf(*e);
    // (Its files: pyOCD's config, QEMU's output; one set for each board and
    // each blit, in the cache.)
    std::string files = cache_dir() + "/rtt", why, name;
    (void)fs_mkdirs(files, &why);  // (what is made in it says if this failed)
    for (const char ch : c.name) name += (ch >= 'a' && ch <= 'z') || (ch >= 'A' && ch <= 'Z') || (ch >= '0' && ch <= '9') ? ch : '-';
    files += "/" + std::to_string(::getpid()) + "-" + name;
    return board_streams(c.board, preset, re, fresh_port, files, standalone);
}

// The files a board's tool here reads or writes, made before it starts (it
// reads pyOCD's config at once). One on another machine has its own there,
// written on the worker that made it ready (make_ready).
void RttFeature::write_files(const BoardStreams& s) {
    std::string why;
    if (!s.pyocd_config.empty() && !fs_write(s.pyocd_path, s.pyocd_config, &why)) status_.notify("Cannot write " + s.pyocd_path + " for pyOCD's RTT: " + why, 1);
    if (!s.server_out.empty() && !fs_write(s.server_out, "", &why)) status_.notify("Cannot write " + s.server_out + " for the board's output: " + why, 1);  // (emptied: this session's alone)
}

// The tabs a board's streams have, opened (or found open, and pointed at
// this session's ports), the OpenOCD driver started, and what this preset
// cannot give said.
void RttFeature::serve(const BuildTask& c, const std::string& elf, const BoardStreams& s) {
    if (!rttui_) rttui_ = std::make_shared<RttUi>();
    RttUi& u = *rttui_;
    for (const std::string& n : s.notes) status_.notify(n, 1);
    std::string host, there;
    const bool far = split_remote(elf, &host, &there);
    for (const StreamPlan& p : s.tabs) tab(c, elf, p);
    // OpenOCD's driver: one for each board, pointed at this OpenOCD's Tcl port.
    std::erase_if(u.drivers, [&](const std::shared_ptr<RttDriver>& d) { return d->board == c.name; });
    // (None where the block's address is not known, which the notes say.)
    const RttElf re = says(elf);
    const u64 block = !c.board.rtt_address.empty() ? std::strtoull(c.board.rtt_address.c_str(), nullptr, 0) : re.addr;
    if (s.tcl_port && block) {
        auto d = std::make_shared<RttDriver>();
        d->board = c.name;
        d->base = s.rtt_base;
        d->addr = block;
        d->size = re.size;
        d->ptr = re.ptr;
        RttDriver* raw = d.get();
        Loopback::Options o;
        o.end.port = s.tcl_port;
        if (far) o.dial = forward_dial(host);  // (its Tcl port there)
        Loopback::Events e;
        e.opened = [raw] { raw->opened(); };
        e.closed = [raw](const std::string&) { raw->closed(); };
        e.data = [raw](const char* p, size_t n) {
            raw->data(p, n);
            bool news;
            {
                std::lock_guard lock(raw->mu);
                news = raw->news;
            }
            if (news) wake();
        };
        d->link = std::make_unique<Loopback>(std::move(o), std::move(e));
        d->ticker = jthread_start([raw](std::stop_token stop) {
            while (!stop.stop_requested()) {
                raw->tick();
                SDL_Delay(raw->close() ? 3 : 50);
            }
        });
        u.drivers.push_back(std::move(d));
    }
}

// A stream's tab: the open one of that board, kind and channel (pointed at
// this plan's port), else a new one.
u64 RttFeature::tab(const BuildTask& c, const std::string& elf, const StreamPlan& p) {
    const u64 front = docs_.front_doc() ? docs_.front_doc()->id : 0;
    for (const auto& [d, t] : terms_.term_links())
        if (t->is(c.name, p.kind, p.channel)) {
            t->retarget(p);
            if (t->spec().plan.name != p.name && p.kind == "rtt") t->rename(p.name);
            if (p.kind == "swo") t->swo_clear();  // (a session begun again: counted from its start)
            t->retry_now();
            return asked_for(c.name, p, d->id, front);
        }
    LinkSpec spec;
    spec.board = c.name;
    spec.plan = p;
    spec.pushed = p.pushed;
    spec.elf = readable(elf);  // (defmt-print's, here: an ELF there by its copy here)
    spec.dir = workspace_.build_root();
    std::string host, there;
    if (split_remote(elf, &host, &there) && !p.pushed) spec.dial = forward_dial(host);  // (its port there, through the agent)
    return asked_for(c.name, p, debug_.link_tab_open(std::move(spec), board_.crash_options(&c), false), front);
}

u64 RttFeature::asked_for(const std::string& board, const StreamPlan& p, u64 doc, u64 front) {
    if (!rttui_ || rttui_->keys_for != board) return doc;
    if (now_ns() >= rttui_->keys_by) return rttui_->keys_for.clear(), doc;
    // (The board's next channels open in front of it: it stays there, unless
    // the person has gone elsewhere since.)
    if (!rttui_->keys_doc && p.input) terms_.tab_show_docked(rttui_->keys_doc = doc, true);
    else if (rttui_->keys_doc && front == rttui_->keys_doc) terms_.tab_show_docked(front, true);
    return doc;
}

// What the SWO trace's DWT packets have said (itm.hpp): the exceptions by
// entries, and where the PC samples fell, by the functions of the board's
// ELF; in a tab of its own, made again each time it is asked for.
void RttFeature::swo_show() {
    std::shared_ptr<LinkTab> swo;
    for (const auto& [d, l] : terms_.term_links())
        if (l->swo() && (!swo || d == docs_.front_doc())) swo = l;
    if (!swo) return status_.notify("No SWO tab is open: board.swo in the run configuration, then a session through OpenOCD (F5)");
    std::string why;
    std::shared_ptr<const Elf> elf;
    if (!swo->spec().elf.empty() && !is_remote(swo->spec().elf)) elf = Elf::read_file(swo->spec().elf, &why);
    const std::string text = swo->swo_report([&](u32 pc) -> std::string {
        if (!elf) return {};
        const ElfSymbol* f = elf->function_at(pc & ~1u);
        return f ? std::string(f->name) : std::string();
    });
    Doc* d = panels_.view_open(&swo_doc_, "SWO trace");
    if (!d) return;
    std::vector<u32> off;
    std::vector<u8> style;
    // (Its headings in the accent.)
    for (size_t at = 0; at < text.size();) {
        const size_t nl = text.find('\n', at);
        const size_t end = nl == std::string::npos ? text.size() : nl;
        if (end > at && text[at] != ' ') off.push_back(static_cast<u32>(at)), style.push_back(3), off.push_back(static_cast<u32>(end)), style.push_back(0);
        at = end + 1;
    }
    panels_.view_fill(d->id, text + (elf ? std::string() : "\n(No ELF to name the functions by" + (why.empty() ? std::string(")") : ": " + why + ")")), off, style, 0, 0);
}

std::string RttFeature::swo_dump() {
    for (const auto& [d, l] : terms_.term_links())
        if (l->swo()) {
            std::string r = l->swo_report({});
            while (!r.empty() && r.back() == '\n') r.pop_back();
            return r;
        }
    return "no SWO tab";
}

// An ELF's path to read here: its copy here when it is on another machine
// and has been fetched (make_ready), else itself.
std::string RttFeature::readable(const std::string& elf) {
    if (!is_remote(elf) || !rttui_) return elf;
    const auto it = rttui_->elves.find(elf);
    return it == rttui_->elves.end() || it->second.local.empty() ? elf : it->second.local;
}

// A board made ready on a worker, then `then` on the main thread, unless
// another was asked for or it was called off meanwhile. Its probe is found
// (for RTT alone: a session's is), and its ELF read for the block's
// address. On another machine: its ELF fetched to a file here (defmt-print
// and crash dumps want one too), its streams planned with their files there
// (pyOCD's config written there, a folder of the agent's cache), and what
// cannot be reached there said: a tool that writes its output to a file
// there (QEMU's), or connects out to blit.
void RttFeature::make_ready(const BuildTask& c, const std::string& elf, const std::string& preset, bool standalone, std::function<void(RttReady)> then) {
    if (!rttui_) rttui_ = std::make_shared<RttUi>();
    const std::string root = workspace_.build_root(), local_dir = cache_dir() + "/rtt";
    RttUi::Pending& p = rttui_->pending[c.name];
    p.work.request_stop();
    p.number = ++rttui_->asked, p.session = !standalone;
    p.work = tasks_.job([this, c, elf, preset, standalone, root, local_dir, n = p.number, then = std::move(then)](const std::stop_token& stop) -> std::function<void()> {
        auto f = std::make_shared<RttReady>();
        f->task = c;
        if (standalone) probe_locate(&f->task.board, root);  // (an ST-LINK V2: where it is, and its serial number now)
        std::string why;
        if (is_remote(elf)) {
            far_ready(elf, preset, standalone, local_dir, f.get(), stop);
        } else {
            f->stamp = file_stamp(elf);
            if (const auto e = Elf::read_file(elf, &why)) f->elf = rtt_elf(*e);
        }
        return [this, f, elf, n, then] {
            RttUi& u = *rttui_;
            const auto it = u.pending.find(f->task.name);
            if (it == u.pending.end() || it->second.number != n) return;
            u.pending.erase(it);
            if (!is_remote(elf) || !f->local.empty()) u.elves[elf] = {.stamp = f->stamp, .says = f->elf, .local = f->local};
            then(std::move(*f));
        };
    });
}

// (A worker's.)
void RttFeature::far_ready(const std::string& elf, const std::string& preset, bool standalone, const std::string& local_dir, RttReady* f, const std::stop_token& stop) {
    std::string host, there, why;
    split_remote(elf, &host, &there);
    // The ELF, here.
    std::string bytes;
    (void)fs_mkdirs(local_dir, &why);  // (what is made in it says if this failed)
    const u64 h = fnv1a(elf, kFnvShortStart);
    char hex[24];
    std::snprintf(hex, sizeof hex, "%016llx", static_cast<unsigned long long>(h));
    const std::string copy = local_dir + "/far-" + hex + ".elf";
    if (fs_read_whole(elf, &bytes, &why, Elf::kMaxFile, stop) && fs_write(copy, bytes, &why)) f->local = copy;
    else f->why = "Cannot read " + there + " on " + hop_label(host) + " for the board's RTT: " + why;
    if (stop.stop_requested()) return;
    // Its streams: its files in the agent's cache there.
    const std::shared_ptr<Remote> r = remote_for(elf, &there, kRemoteWaitMs, stop);
    const std::string home = r ? r->cache() : std::string();  // (blit's folder there)
    if (!f->local.empty())
        if (const auto e = Elf::read_file(f->local, &why)) f->elf = rtt_elf(*e);
    std::string files, file_name;
    for (const char ch : f->task.name) file_name += (ch >= 'a' && ch <= 'z') || (ch >= 'A' && ch <= 'Z') || (ch >= '0' && ch <= '9') ? ch : '-';
    std::vector<std::string> unmade;
    if (!home.empty()) {
        files = home + "/rtt";
        if (!fs_mkdirs(remote_path(host, files), &why)) unmade.push_back("Cannot make " + files + " on " + hop_label(host) + ": " + why);
        files += "/" + std::to_string(::getpid()) + "-" + file_name;
    }
    // (Its ports: free here, and taken to be free there too; a tool
    // that finds one taken says so, "couldn't bind", which is said.)
    f->streams = board_streams(f->task.board, preset, f->elf, fresh_port, files, standalone);
    std::vector<std::string>& notes = f->streams.notes;
    notes.insert(notes.end(), unmade.begin(), unmade.end());
    std::vector<StreamPlan> kept;
    for (StreamPlan& p : f->streams.tabs) {
        if (!p.file.empty() || p.listen) {
            notes.push_back(p.name + " on " + hop_label(host) + " is not reached from here: " + (p.listen ? "its tool connects out to this machine" : "its tool writes it to a file there"));
            continue;
        }
        kept.push_back(std::move(p));
    }
    f->streams.tabs = std::move(kept);
    if (!f->streams.pyocd_config.empty() && !fs_write(remote_path(host, f->streams.pyocd_path), f->streams.pyocd_config, &why))
        notes.push_back("Cannot write " + f->streams.pyocd_path + " on " + hop_label(host) + " for pyOCD's RTT: " + why);
    if (!f->why.empty()) notes.insert(notes.begin(), f->why);
}

// The board's session's streams, as its session starts: the plan made
// again with the ELF the build just made (its block's address may have
// moved), the tabs opened before the debugger starts (QEMU connects to
// blit's port as it starts).
void RttFeature::session(const BuildTask& c, const std::string& elf, bool attach, BoardDebug* plan) {
    const Board& b = c.board;
    if (!b.rtt && !b.semihosting && !b.swo) return;
    // (Live watch's connection, as the plan had it: kept in the streams made again here.)
    const u16 live_port = plan->streams.live_port;
    auto keep_live = [&](BoardStreams* s) {
        std::string why;
        if (live_port) board_live(s, plan->preset, [live_port] { return live_port; }, &why);
    };
    std::string host, there;
    if (split_remote(elf, &host, &there)) {  // (made ready before the session began: session_ready)
        if (!rttui_ || !rttui_->far.contains(c.name)) return;
        BoardStreams s = rttui_->far[c.name].streams;
        keep_live(&s);
        rttui_->far.erase(c.name);  // (the next session fetches the ELF again: it may have been built anew)
        *plan = board_debug(b, there, attach, flash_tool_for(b).empty(), &s);  // (as its machine has it)
        serve(c, elf, s);
        return;
    }
    BoardStreams s = streams(c, elf, plan->preset, false);
    keep_live(&s);
    *plan = board_debug(b, elf, attach, flash_tool_for(b).empty(), &s);
    board_add_symbols(b, workspace_.build_root(), plan);
    write_files(s);
    serve(c, elf, s);
}

// Whether a board's session can begin now: true, unless its RTT or
// semihosting is on and its ELF, as it is now, was not read yet, or it is
// on another machine: made ready first (make_ready), `go` then called
// again. `ask`: the debugger's number for this session, so that what was
// made ready for one called off is not taken by the next.
bool RttFeature::session_ready(const BuildTask& c, const std::string& elf, const std::string& preset, u64 ask, std::function<void()> go) {
    const Board& b = c.board;
    if (!b.rtt && !b.semihosting && !b.swo) return true;
    if (!rttui_) rttui_ = std::make_shared<RttUi>();
    if (is_remote(elf)) {
        if (const auto it = rttui_->far.find(c.name); it != rttui_->far.end() && it->second.ask == ask) return true;
    } else if (const auto it = rttui_->elves.find(elf); it != rttui_->elves.end() && it->second.stamp == file_stamp(elf)) {
        rttui_->pending.erase(c.name);  // (RTT alone being made ready: the session serves it)
        return true;
    }
    make_ready(c, elf, preset, false, [this, elf, ask, go = std::move(go)](RttReady f) {
        f.ask = ask;
        if (is_remote(elf)) rttui_->far[f.task.name] = std::move(f);
        go();
    });
    return false;
}

// ---------------------------------------------------------------- on its own

// "Open the board's RTT": the tabs of a board whose session serves them
// already shown; else its tool started for RTT alone (the board as it
// runs: not halted, not reset), and its tabs.
void RttFeature::open() {
    if (!workspace_.build_root().empty() && !build_.built_for(workspace_.build_root())) return build_.when_built([this] { open(); });
    const BuildTask* found = build_.board_config();
    if (!found) return status_.notify("No run configuration has a board");
    begin(BuildTask(*found), true);
}

void RttFeature::begin(const BuildTask& c, bool asked) {
    const Board& b = c.board;
    const std::string root = workspace_.build_root();
    const std::string elf = c.elf(root);
    std::string host, there;
    const bool far = split_remote(root, &host, &there);
    const std::string preset = board_preset(b);
    if (preset.empty()) return status_.notify(c.name + "'s board names no debug preset (board.debug), and its probe says none", 1);
    if (!rttui_) rttui_ = std::make_shared<RttUi>();
    if (served_or_held(c, asked)) return;
    Board rb = b;
    rb.rtt = true;
    BuildTask rc = c;
    rc.board = rb;
    if (preset == "probe-rs" && far) return status_.notify("probe-rs's RTT comes as its DAP server's events, which blit reads here: on " + host + " use the openocd, jlink or pyocd preset", 1);
    if (preset == "probe-rs") return probe_rs(rc, elf);
    if (preset == "qemu" || preset == "renode" || preset == "blackmagic") return status_.notify("The " + preset + " preset has no RTT blit reaches", 1);
    // (Its probe found and its ELF read on a worker first, which another
    // machine can keep waiting; and then it may be debugged, or its probe
    // have been taken.)
    const bool others = !b.rtt && (b.semihosting || b.swo) && b.rtt_address.empty();
    make_ready(rc, elf, preset, true, [this, elf, preset, far, asked, others](const RttReady& ready) {
        if (served_or_held(ready.task, asked)) return;
        RttReady f = ready;
        if (others && !far && !says(elf).addr) f.task.board.rtt = false;  // (its semihosting or SWO is what there is to open)
        if (asked) rttui_->keys_for = f.task.name, rttui_->keys_doc = 0, rttui_->keys_by = now_ns() + 5'000'000'000ull;
        start(f.task, elf, preset, far ? f.streams : streams(f.task, elf, preset, true));
    });
}

// Whether RTT alone is not to be started for that board: its debug session
// serves it (its tabs shown), or is about to, or someone else has its probe
// (another board's session, a flash: not stopped for this), which is said.
bool RttFeature::served_or_held(const BuildTask& c, bool asked) {
    if (debug_.debug_running() && debug_.debug_board_name() == c.name) {
        if (!show_board(c.name, asked)) status_.notify(c.name + "'s session serves no RTT: its board object has no \"rtt\"", 1);
        return true;
    }
    if (const auto it = rttui_->pending.find(c.name); it != rttui_->pending.end() && it->second.session) {
        status_.notify(c.name + "'s debug session is starting: it serves its RTT");
        return true;
    }
    DeviceClaim want = board_claim(c.board, workspace_.build_root(), c.name + "'s RTT");
    want.part = DevicePart::kDebug;
    const std::string who = devices_.devices().in_the_way(want, "rtt");
    if (!who.empty()) status_.notify("The probe is in use: " + who, 1);
    return !who.empty();
}

// A board's tool started for RTT alone, on the machine it is on, with its
// streams' words; and its tabs.
void RttFeature::start(const BuildTask& rc, const std::string& elf, const std::string& preset, const BoardStreams& s) {
    if (!status_.hardware_armed("start the board's RTT through its probe")) return;
    const BuildTask& c = rc;
    const Board& b = c.board;
    RttUi& u = *rttui_;
    const std::string root = workspace_.build_root();
    std::string host, there;
    const bool far = split_remote(root, &host, &there);
    if (!s.any()) {
        for (const std::string& n : s.notes) status_.notify(n, 1);
        return;
    }
    // The tool: as the debug preset starts its server, but for RTT alone.
    std::string sh = "pick() { for p; do command -v \"$p\" >/dev/null 2>&1 && { printf '%s' \"$p\"; return 0; }; done; return 1; }; ";
    std::string tool;
    if (preset == "openocd" || preset == "esp") {
        const std::string board = openocd_line(b);
        if (board.empty()) return status_.notify("OpenOCD needs the probe's interface and the chip's target script (flash.interface, flash.target)", 1);
        tool = preset == "esp" || esp_chip(b.chip) ? "openocd-esp32 openocd" : "openocd";
        if (tool != "openocd") sh += esp_tools_sh();
        sh += "S=$(pick " + tool + ") || { echo \"blit-missing: " + tool + "\" >&2; exit 127; }; exec \"$S\" -c 'gdb_port disabled' -c 'telnet_port disabled'" + s.openocd_words.substr(0, s.openocd_words.find(" -c init")) +
              board +
              (s.openocd_words.find(" -c init") != std::string::npos ? s.openocd_words.substr(s.openocd_words.find(" -c init")) : std::string(" -c init"));
    } else if (preset == "jlink") {
        const std::string device = !b.flash_device.empty() ? b.flash_device : b.chip;
        if (device.empty()) return status_.notify("The J-Link GDB Server needs the board's chip (its device), or flash.device", 1);
        tool = "JLinkGDBServerCLExe JLinkGDBServer";
        // (-nohalt: connected without halting it; -noir: its registers left as they are.)
        sh += "S=$(pick " + tool + ") || { echo \"blit-missing: " + tool + "\" >&2; exit 127; }; exec \"$S\" -device " + sh_word(device) + " -if SWD -speed 4000 -nohalt -noir -nogui" +
              (b.probe.empty() ? std::string() : " -select " + sh_word("USB=" + b.probe)) + s.server_words;
    } else if (preset == "pyocd") {
        if (b.chip.empty()) return status_.notify("pyOCD needs the board's chip (its target type)", 1);
        std::string type;
        for (const char ch : b.chip) type += ch >= 'A' && ch <= 'Z' ? static_cast<char>(ch - 'A' + 'a') : ch;
        tool = "pyocd";
        // (-M attach: connected as it runs, not halted: v0.46.1 subcommands/base.py line 95.)
        sh += "S=$(pick pyocd) || { echo \"blit-missing: pyocd\" >&2; exit 127; }; exec \"$S\" gdbserver -t " + sh_word(type) + (b.probe.empty() ? std::string() : " -u " + sh_word(probe_serial_bytes(b))) +
              " -M attach --persist" + s.server_words;
    }
    std::erase_if(u.servers, [&](const std::shared_ptr<RttServer>& v) { return v->board == c.name; });  // (the last one for this board ended first: it has the probe)
    auto srv = std::make_shared<RttServer>();
    srv->board = c.name;
    srv->preset = preset;
    srv->host = host;
    srv->task = rc;
    srv->key = u.next_key++;
    std::string why;
    if (far) {  // (there, through the agent: its errors read, its output too, so that it never waits to write)
        srv->conn = remote_for(root, &there, 0);
        if (!srv->conn) return status_.notify("Cannot start " + tool + " on " + hop_label(host) + ": " + remote_error(root), 1);
        if (!srv->conn->spawn({"/bin/sh", "-c", sh}, there, {}, &srv->rproc, &why)) return status_.notify("Cannot start " + tool + " on " + hop_label(host) + ": " + why, 1);
        RttServer* raw = srv.get();
        srv->reader = jthread_start([raw](std::stop_token stop) {
            char buf[4096];
            bool out = true, err = true;
            while (!stop.stop_requested() && (out || err)) {
                pollfd p[2] = {{out ? raw->rproc.out : -1, POLLIN, 0}, {err ? raw->rproc.err : -1, POLLIN, 0}};
                if (::poll(p, 2, 200) <= 0) continue;
                for (int i = 0; i < 2; ++i) {
                    if (!(p[i].revents & (POLLIN | POLLHUP | POLLERR))) continue;
                    const ssize_t k = ::read(p[i].fd, buf, sizeof buf);
                    if (k > 0 && i == 1) {
                        std::lock_guard lock(raw->mu);
                        raw->err.append(buf, static_cast<size_t>(k));
                        if (raw->err.size() > 16384) raw->err.erase(0, raw->err.size() - 16384);
                        if (raw->err.find("blit-swo:") != std::string::npos) wake();  // (sync() says it)
                    } else if (k <= 0 && !(k < 0 && errno == EAGAIN)) {
                        (i == 0 ? out : err) = false;
                    }
                }
            }
            if (stop.stop_requested()) return;
            int st;
            while ((st = raw->conn->wait(raw->rproc.id, 200)) == -2)
                if (stop.stop_requested()) return;
            raw->code = st;
            raw->ended = true;
            wake();
        });
        u.servers.push_back(std::move(srv));
        serve(rc, elf, s);
        status_.notify("RTT on " + c.name + "'s board through " + preset + " on " + hop_label(host));
        return;
    }
    write_files(s);
    srv->proc = spawn_piped({"/bin/sh", "-c", sh}, root, false, false, true, &why);
    if (srv->proc.pid < 0) return status_.notify("Cannot start " + tool + ": " + why, 1);
    RttServer* raw = srv.get();
    srv->reader = jthread_start([raw](std::stop_token stop) {
        char buf[4096];
        while (!stop.stop_requested()) {
            pollfd p{raw->proc.err, POLLIN, 0};
            if (::poll(&p, 1, 200) <= 0) continue;
            const ssize_t k = ::read(raw->proc.err, buf, sizeof buf);
            if (k > 0) {
                std::lock_guard lock(raw->mu);
                raw->err.append(buf, static_cast<size_t>(k));
                if (raw->err.size() > 16384) raw->err.erase(0, raw->err.size() - 16384);
                if (raw->err.find("blit-swo:") != std::string::npos) wake();  // (sync() says it)
                continue;
            }
            if (k < 0 && errno == EAGAIN) continue;
            int st = 0;
            ::waitpid(raw->proc.pid, &st, 0);
            raw->proc.pid = -1;
            raw->code = WIFEXITED(st) ? WEXITSTATUS(st) : 128 + (WIFSIGNALED(st) ? WTERMSIG(st) : 0);
            raw->ended = true;
            wake();
            return;
        }
    });
    u.servers.push_back(std::move(srv));
    running_jobs().begin({.name = "RTT on " + c.name + "'s board through " + preset, .kind = "server", .key = "rtt", .live = [this] { return rttui_ && !rttui_->servers.empty(); }, .stop = [this] { stop(); }, .quiet = true});
    serve(rc, elf, s);
    status_.notify("RTT on " + c.name + "'s board through " + preset);
}

void RttFeature::stop() {
    if (!rttui_) return status_.notify("No RTT server is running");
    RttUi& u = *rttui_;
    // (One being made ready too: not started once it is.)
    const bool any = !u.servers.empty() || u.prs || std::ranges::any_of(u.pending, [](const auto& p) { return !p.second.session; });
    std::erase_if(u.pending, [](auto& p) { return !p.second.session && (p.second.work.request_stop(), true); });
    u.servers.clear();
    if (u.prs) probe_rs_stop({});
    u.lent.clear();
    devices_.devices().forget("rtt");  // (one ended for a flash is not started again after it)
    u.drivers.clear();
    status_.notify(any ? "RTT server stopped" : "No RTT server is running");
}

// probe-rs: its DAP server attached to the board as it runs, RTT on
// (probe-rs 0.32.0 cmd/dap_server/server/configuration.rs: chip, probe,
// coreConfigs[].programBinary and rttEnabled; its RTT comes as events).
void RttFeature::probe_rs(const BuildTask& c, const std::string& elf) {
    if (!status_.hardware_armed("start the board's RTT through probe-rs")) return;
    RttUi& u = *rttui_;
    const Board& b = c.board;
    if (b.chip.empty()) return status_.notify("probe-rs needs the board's chip", 1);
    if (u.prs) {
        u.prs->stop(300);
        u.prs.reset();
    }
    u.prs = std::make_unique<Dap>();
    std::string err;
    if (!u.prs->start({"probe-rs", "dap-server"}, workspace_.build_root(), [] { wake(); }, &err)) {
        u.prs.reset();
        return status_.notify(err.find("No such file") != std::string::npos || err.empty() ? not_installed("probe-rs", {}) : "Cannot start probe-rs: " + err, 1);
    }
    u.prs_board = c.name;
    u.prs_task = c;
    u.prs_key = u.next_key++;
    u.prs_said.clear();
    const std::string probe = probe_rs_probe(b);
    std::string args = "{\"chip\":" + json::quoted(b.chip) + (probe.empty() ? std::string() : ",\"probe\":" + json::quoted(probe)) + ",\"cwd\":" + json::quoted(workspace_.build_root()) +
                       ",\"flashingConfig\":{\"flashingEnabled\":false},\"coreConfigs\":[{\"coreIndex\":0,\"programBinary\":" + json::quoted(elf) + ",\"rttEnabled\":true}]}";
    u.prs->request("initialize", "{\"clientID\":\"blit\",\"clientName\":\"blit\",\"adapterID\":\"probe-rs-debug\",\"linesStartAt1\":true,\"columnsStartAt1\":true,\"pathFormat\":\"path\"}",
                   [this, args](const Dap::Message& m) {
                       RttUi& v = *rttui_;
                       if (!v.prs) return;
                       if (!m.success) return status_.notify("probe-rs would not start: " + m.message, 1);
                       v.prs->request("attach", args, [this](const Dap::Message& r) {
                           RttUi& w = *rttui_;
                           if (!w.prs) return;
                           if (!r.success) return status_.notify("probe-rs could not attach: " + r.message, 1);
                           w.prs->request("configurationDone");
                       });
                   });
    status_.notify("RTT on " + c.name + "'s board through probe-rs");
}

// ---------------------------------------------------------------- the main thread

// What the drivers found (a tab for each channel), the servers that ended
// (and why), probe-rs's events.
void RttFeature::sync() {
    if (!rttui_) return;
    RttUi& u = *rttui_;
    for (const std::shared_ptr<RttDriver>& d : u.drivers) {
        std::vector<RttChannel> found;
        std::vector<u16> ports;
        std::vector<std::string> said;
        std::map<int, std::vector<StreamLoss>> lost;
        std::map<int, RttRingWatch> rings;
        {
            std::lock_guard lock(d->mu);
            if (!d->news) continue;
            d->news = false;
            for (auto& [ch, l] : d->lost) lost[ch].push_back(std::move(l));
            d->lost.clear();
            rings = d->rings;
            found.swap(d->found);
            ports.swap(d->ports);
            said.swap(d->said);
        }
        for (const std::string& s : said) status_.notify(s, 1);
        for (const auto& [doc, t] : terms_.term_links()) {
            if (t->spec().board != d->board || t->spec().plan.kind != "rtt") continue;
            const int ch = t->spec().plan.channel;
            if (const auto r = rings.find(ch); r != rings.end() && r->second.ring().size) t->ring_is(r->second.ring(), r->second.most(), r->second.waited());
            if (const auto l = lost.find(ch); l != lost.end()) t->lost(l->second);
        }
        if (found.empty()) continue;
        const std::optional<BuildTask> named = config(d->board);
        if (!named) continue;
        const BuildTask* c = &*named;
        const std::string root = workspace_.build_root();
        const std::string elf = c->elf(root);
        const RttElf re = says(elf);
        for (size_t i = 0; i < found.size() && i < ports.size(); ++i) {
            const RttChannel& ch = found[i];
            StreamPlan p;
            p.kind = "rtt";
            p.channel = ch.number;
            p.port = ports[i];
            p.defmt = rtt_defmt(c->board.rtt_defmt, re, ch.number, ch.name);
            p.sysview = ch.name == "SysView";  // (SEGGER SystemView's own: its packets for the RTOS timeline)
            if (p.sysview) p.defmt = false;
            p.input = !p.defmt;
            p.name = "RTT " + std::to_string(ch.number) + (ch.name.empty() ? std::string() : ": " + ch.name);
            tab(*c, elf, p);
        }
    }
    for (auto it = u.servers.begin(); it != u.servers.end();) {
        RttServer& s = **it;
        std::string refused;
        {
            std::lock_guard lock(s.mu);
            refused = swo_refused(&s.err);
        }
        if (!refused.empty()) status_.notify(refused, 1);
        if (!s.ended) {
            ++it;
            continue;
        }
        std::string err;
        {
            std::lock_guard lock(s.mu);
            err = s.err;
        }
        std::string why;
        if (const size_t m = err.find("blit-missing: "); m != std::string::npos) {
            std::string names = err.substr(m + 14, err.find('\n', m) - m - 14);
            for (char& ch : names)
                if (ch == ' ') ch = '|';
            why = board_missing(names, s.host);
        } else {
            while (!err.empty() && (err.back() == '\n' || err.back() == '\r')) err.pop_back();
            why = s.preset + " ended (exit " + std::to_string(s.code) + ")" + (err.empty() ? std::string() : ": " + err.substr(err.rfind('\n') == std::string::npos ? 0 : err.rfind('\n') + 1));
        }
        status_.notify(why, 1);
        it = u.servers.erase(it);
    }
    if (u.prs) {
        for (const Dap::Message& m : u.prs->poll()) {
            const json::Value b = m.body();
            if (m.name == "probe-rs-rtt-channel-config") {
                // (A channel, or a semihosting stream: probe-rs numbers those
                // from 1024, named "stdout" and "stderr": core_data.rs lines
                // 542-597.) Opened, then told it is: probe-rs sends a
                // channel's data only once its window is open (debugger.rs
                // lines 834-852).
                const i64 ch = b["channelNumber"].integer(-1);
                const std::string name(b["channelName"].str());
                const bool semi = ch >= 1024;
                const std::optional<BuildTask> named = config(u.prs_board);
                if (!named) continue;
                const BuildTask* c = &*named;
                StreamPlan p;
                p.kind = semi ? "semihosting" : "rtt";
                p.channel = semi ? -1 : static_cast<int>(ch);
                p.name = semi ? std::string("Board output") : "RTT " + std::to_string(ch) + (name.empty() ? std::string() : ": " + name);
                p.input = false;  // (probe-rs 0.32's DAP server takes nothing for a down-channel)
                p.sysview = name == "SysView";  // (the target starts it itself here: SEGGER_SYSVIEW_Start())
                u64 doc = 0;
                for (const auto& [d, t] : terms_.term_links())
                    if (t->is(c->name, p.kind, p.channel)) doc = d->id, t->retarget(p), t->rename(p.name), t->push_back();
                if (!doc) {
                    LinkSpec spec;
                    spec.board = c->name;
                    spec.plan = p;
                    spec.pushed = true;
                    spec.dir = workspace_.build_root();
                    doc = debug_.link_tab_open(std::move(spec), board_.crash_options(c), false);
                }
                u.prs_tabs[ch] = doc;
                u.prs->request("rttWindowOpened", "{\"channelNumber\":" + std::to_string(ch) + ",\"windowIsOpen\":true}");
            } else if (m.name == "probe-rs-rtt-data") {
                const auto t = u.prs_tabs.find(b["channelNumber"].integer(-1));
                if (t == u.prs_tabs.end()) continue;
                for (const auto& [d, l] : terms_.term_links())
                    if (d->id == t->second) l->push(b["data"].str());
            } else if (m.name == "probe-rs-show-message" || (m.name == "output" && b["category"].str() == "important")) {
                std::string text(b["message"].exists() ? b["message"].str() : b["output"].str());
                while (!text.empty() && text.back() == '\n') text.pop_back();
                if (!text.empty()) status_.notify("probe-rs: " + text, 1);
            }
        }
        if (u.prs->ended()) {
            std::string why = u.prs->errors();
            while (!why.empty() && (why.back() == '\n' || why.back() == '\r')) why.pop_back();
            if (const size_t nl = why.rfind('\n'); nl != std::string::npos) why = why.substr(nl + 1);
            status_.notify("probe-rs ended" + (why.empty() ? std::string() : ": " + why), 1);
            for (const auto& [ch, doc] : u.prs_tabs)
                for (const auto& [d, t] : terms_.term_links())
                    if (d->id == doc) t->push_gone("probe-rs ended");
            u.prs.reset();
        }
    }
    terms_.term_sync();
}

// The run configuration of that name, as the folder has it now.
std::optional<BuildTask> RttFeature::config(const std::string& name) {
    for (const BuildTask& t : build_.build_tasks())
        if (t.config && t.name == name) return t;
    return std::nullopt;
}

// A stream's tab brought to the front of its split (shown, if hidden).
void RttFeature::show(u64 doc) { terms_.tab_show_docked(doc, false); }

bool RttFeature::show_board(const std::string& name, bool keys) {
    u64 first = 0;
    for (const auto& [d, t] : terms_.term_links())
        if (t->spec().board != name) continue;
        else if (!first) first = d->id;
        else show(d->id);
    if (first) terms_.tab_show_docked(first, keys);
    return first != 0;
}

// (The tests: the link tabs, each "TITLE: dump", and the drivers' steps.)
std::string RttFeature::dump() {
    terms_.term_sync();
    std::string out;
    for (const auto& [d, t] : terms_.term_links()) out += (out.empty() ? "" : " | ") + d->title + ": " + t->dump();
    if (rttui_)
        for (const std::shared_ptr<RttDriver>& d : rttui_->drivers) {
            std::lock_guard lock(d->mu);
            static const char* const kStep[] = {"idle", "setup", "start", "channels", "waiting", "servers", "done", "none"};
            out += std::string(out.empty() ? "" : " | ") + "driver " + d->board + " " + kStep[d->step] + " tries " + std::to_string(d->tries) + " opens " +
                   std::to_string(d->link ? d->link->opens() : 0);
        }
    return out.empty() ? "no rtt tab" : out;
}

}  // namespace blit
