// blit's agent: the part of blit that runs on another machine, so that blit
// can work on that machine's files as though they were its own. It reads
// and writes files, lists folders, walks a folder and searches its files
// with the finder's own code (finder.cpp), and runs programs (git, language
// servers, shells) with their input and output carried to and fro
// (protocol.hpp says how).
//
// It outlives the connection. What ssh runs is `blit-agent --attach`, which
// only carries bytes: between ssh and the agent itself, which it finds by
// its socket (in a folder of this user's that only they can enter), and
// starts if it is not running (`--serve`, in a session of its own, and on
// Linux in a systemd scope where there is one, so that neither the
// connection's end nor the login's ends it). blit names itself in its
// hello, so that when it connects again the programs it left running (a
// terminal, a task, a profiling run, the kernel: those started kKeep) are
// its own again, with what they wrote meanwhile. What else it started ends
// with the connection, as before. The agent ends once nothing holds it:
// nobody attached and nothing working for the idle time blit gives it, or
// nobody attached for the longer time it keeps what is working, or when
// blit quits with nothing working, or is told to stop. Where no socket can
// be made, it is the agent of one connection, on ssh's input and output, as
// it always was (and is, run with no argument). `blit-agent --usb` prints
// the machine's USB devices and ends (usb.hpp: blit's probe and port
// pickers on an ssh project); `--serial PATH CONFIG`, `--connect
// HOST:PORT` and `--accept PORT` are pumps (pump.hpp), started by blit as
// programs here, for a serial port or a TCP port on this machine to behave
// as one on blit's, and a port here to reach one on blit's. `--edit`,
// `--askpass` and `--pinentry` (and the links to it named for them) are
// EDITOR, the askpass and gpg-agent's pinentry for what it starts: they ask
// the blit that started it, through the agent.
//
// Built here, with the compiler blit is built with: for this machine by
// CMake (the tests' stand-in for a server, and Macs), and for Linux by
// build.sh (GCC 16 in a container, linked statically, so that it runs on
// any Linux). blit copies it to a machine the first time it goes there.
#include <dirent.h>
#include <fcntl.h>
#include <poll.h>
#include <spawn.h>
#include <sys/file.h>
#if defined(__linux__)
#include <sys/inotify.h>
#include <sys/syscall.h>
#include <sys/vfs.h>
#endif
#include <sys/resource.h>
#include <sys/socket.h>
#include <sys/stat.h>
#include <sys/un.h>
#include <sys/utsname.h>
#include <sys/wait.h>
#if defined(__APPLE__)
#include <libproc.h>
#endif
#include <termios.h>
#include <unistd.h>

#include <algorithm>
#include <array>
#include <atomic>
#include <cctype>
#include <chrono>
#include <cerrno>
#include <climits>
#include <condition_variable>
#include <csignal>
#include <cstdio>
#include <cstdlib>
#include <cstring>
#include <ctime>
#include <deque>
#include <format>
#include <functional>
#include <map>
#include <set>
#include <memory>
#include <optional>
#include <span>
#include <mutex>
#include <string>
#include <string_view>
#include <thread>
#include <vector>

#include <sqlite3.h>

#include "finder.hpp"
#include "protocol.hpp"
#include "pty.hpp"
#include "pump.hpp"
#include "safewrite.hpp"
#include "sample.hpp"
#include "table.hpp"
#include "usb.hpp"
#include "wave.hpp"
#include "wavewire.hpp"

// The hash of the sources this agent was built from (src/agent/check.sh
// --hash, which src/agent/build.sh passes), kept in the binary as a string
// so that check.sh can read it without running it: the agents built or
// fetched are checked against these sources, and a release of them is
// named for it (src/agent/publish.sh).
#ifndef BLIT_AGENT_SOURCE
#define BLIT_AGENT_SOURCE "unknown"
#endif
[[gnu::used]] static const char kAgentSource[] = "blit-agent-source " BLIT_AGENT_SOURCE;

extern char** environ;

namespace {

using namespace blit_wire;
using Clock = std::chrono::steady_clock;

const std::string kAgentVersion = std::format("blit-agent {}", kAgentLevel);

// ---------------------------------------------------------------- sending

// The main loop is woken (a byte into this pipe) when a thread has given a
// connection something to send that could not all go at once.
int wake_r = -1, wake_w = -1;

void wake_loop() {
    if (wake_w < 0) return;
    const char b = 1;
    [[maybe_unused]] const ssize_t n = ::write(wake_w, &b, 1);  // (full: it is awake already)
}

struct Session;
struct Serial;
struct Writes;
struct Polled;

// A blit at the other end: through blit-agent --attach, on the socket; or,
// for the agent of one connection, on this process's input and output.
struct Client {
    int in = -1, out = -1;
    std::string got;  // (main loop) what has come and is not yet a whole frame
    std::shared_ptr<Session> session;  // (main loop) once it has said hello (or asked for anything)
    std::vector<std::string> env;      // (main loop) from blit-agent --attach: the environment of the connection there
    std::atomic<uint32_t> level{0};  // what it says of itself in kHello (5: it puts kPart frames together)
    // Folders watched for it (kWatch), by their numbers (main loop): each
    // with inotify's descriptor, what each of its watches is (a folder, or
    // a file told as its folder), and what has been heard and not yet told.
    struct Watching {
        int fd = -1;
        std::map<int, std::pair<std::string, bool>> wds;  // (path, a file's)
        std::set<std::string> heard;
        bool all = false, lost = false;
        Clock::time_point since{};
        // Those on a network or FUSE file system (NFS, Lustre, GPFS, sshfs),
        // where inotify hears only this machine's changes: looked at every
        // few seconds instead, by a thread of their own.
        std::shared_ptr<Polled> polled;
    };
    std::map<uint32_t, Watching> watches;
    // Tables read for it (kTable), by their numbers: each worked on by one
    // thread at a time (its own mutex), on threads of their own.
    struct Table {
        std::mutex mu;
        std::unique_ptr<blit::CsvSource> src;
        std::vector<uint32_t> order;  // (its rows shown, by number; all of them in order while `all`)
        bool all = true;
    };
    std::mutex tables_mu;
    std::map<uint32_t, std::shared_ptr<Table>> tables;
    uint32_t next_table = 1;
    // Dumps opened for it (kWaveOpen), by their numbers: each read here on
    // its load's thread, followed as it grows, and sent a few lanes at a
    // time as blit asks for them (kWaveLanes). At most kWavesOpen; past that
    // the oldest is closed.
    struct WaveOpen {
        std::shared_ptr<blit::Wave> wave = std::make_shared<blit::Wave>();
        struct Told {  // the load has read further (its own, shared with the load's thread)
            std::mutex mu;
            std::condition_variable cv;
            bool heard = false;
        };
        std::shared_ptr<Told> told = std::make_shared<Told>();
        std::unique_ptr<blit::WaveLoad> load;
    };
    std::mutex waves_mu;
    std::map<uint32_t, std::shared_ptr<WaveOpen>> waves;
    uint32_t next_wave = 1;
    // Files it is writing (kWrite, kWritePart), in the order asked, on a
    // thread of their own (made on the main loop when first wanted).
    std::shared_ptr<Writes> writes;
    // Its searches (kGrep, kWalk): no more than kSearchesMost at once, each
    // waiting its turn; a search it no longer wants (kCancel) stops.
    std::mutex search_mu;
    std::condition_variable search_cv;
    int searches = 0;
    std::map<uint32_t, std::shared_ptr<std::atomic<bool>>> cancels;
    // What is to go to it, from any thread: a frame goes out whole. What
    // cannot go now waits here, for the main loop to send as it can.
    std::mutex mu;
    std::condition_variable room;  // little is waiting to go (kPartRoom), or it has gone
    std::string pending;
    size_t at = 0;
    bool gone = false;

    size_t waiting() {
        std::lock_guard lock(mu);
        return pending.size() - at;
    }
    // What can go without waiting (mu is held). False once it has gone.
    bool flush();
};

// A reply from a request's own thread (a large one's next piece) waits
// until no more than this is waiting to go to its blit ahead of it: what
// else is sent meanwhile (a program's output, another reply) goes between
// them, behind a piece at most.
constexpr size_t kPartRoom = 256u << 10;

bool Client::flush() {
    while (!gone && at < pending.size()) {
        const ssize_t n = ::write(out, pending.data() + at, pending.size() - at);
        if (n > 0) at += static_cast<size_t>(n);
        else if (n < 0 && errno == EINTR) continue;
        else if (n < 0 && errno == EAGAIN) break;
        else gone = true;
    }
    if (at == pending.size() || gone) pending.clear(), at = 0;
    else if (at > (1u << 20) && at * 2 > pending.size()) pending.erase(0, at), at = 0;
    if (gone || pending.size() - at <= kPartRoom) room.notify_all();
    return !gone;
}

// A frame to go (mu is held): its head, then the rest as it is (tail).
void put_frame(Client& c, uint8_t op, uint32_t id, std::string_view payload, std::string_view tail = {}) {
    const bool idle = c.at == c.pending.size();
    Writer h;
    h.u32(static_cast<uint32_t>(5 + payload.size() + tail.size())).u8(op).u32(id);
    c.pending += h.b;
    c.pending += payload;
    c.pending += tail;
    c.flush();
    if (idle && c.at < c.pending.size()) wake_loop();  // (the rest goes when it can)
}

void send_frame(Client& c, uint8_t op, uint32_t id, const std::string& payload) {
    std::lock_guard lock(c.mu);
    if (!c.gone) put_frame(c, op, id, payload);
}

// A reply. To a blit of level 5, one larger than kPartMost goes in kPart
// frames, so that no frame is larger than that. One sent from a request's
// own thread (paced) waits, and each of its pieces, until little is waiting
// to go ahead of it, so that what else is sent (a program's output, other
// replies) goes between them rather than behind all of a large answer, or
// many. (Not the main loop's: it is what sends what waits.)
void reply(Client& c, uint32_t id, const Writer& w, bool paced = false) {
    const std::string_view all(w.b);
    const bool parts = all.size() > kPartMost && c.level.load() >= 5;
    size_t at = 0;
    do {
        const size_t n = parts ? std::min(kPartMost, all.size() - at) : all.size();
        std::unique_lock lock(c.mu);
        if (paced) c.room.wait(lock, [&] { return c.gone || c.pending.size() - c.at <= kPartRoom; });
        if (c.gone) return;
        if (!parts) return put_frame(c, kReply, id, all);
        Writer head;
        head.u8(at + n == all.size()).u32(static_cast<uint32_t>(n));
        put_frame(c, kPart, id, head.b, all.substr(at, n));
        at += n;
    } while (at < all.size());
}

// Requests answered on threads of their own (reading a big file, walking a
// folder, searching it), so that a program's output is never held up.
std::atomic<int> working_threads{0};
template <class F>
void on_its_own(F&& f) {
    ++working_threads;
    std::jthread([f = std::forward<F>(f)] {
        f();
        --working_threads;
    }).detach();
}

// File work that may wait on its file system (a stat, a listing, a
// folder made, a rename, the trash, `which` along the PATH): done by a few
// threads kept for it, never on the main loop, so that a hung NFS or Lustre
// mount, or a slow folder on the PATH, holds up no terminal, program or
// ping. At most kPoolMost at once; what comes past that waits its turn.
// Each thread ends once it has had nothing to do for a while.
constexpr int kPoolMost = 4;
std::mutex pool_mu;
std::condition_variable pool_cv;
std::deque<std::function<void()>> pool_jobs;
int pool_threads = 0, pool_idle = 0;

void in_pool(std::function<void()> f) {
    std::lock_guard lock(pool_mu);
    pool_jobs.push_back(std::move(f));
    if (pool_idle > 0) return pool_cv.notify_one();
    if (pool_threads >= kPoolMost) return;
    ++pool_threads;
    std::thread([] {
        std::unique_lock held(pool_mu);
        for (;;) {
            ++pool_idle;
            const bool some = pool_cv.wait_for(held, std::chrono::seconds(30), [] { return !pool_jobs.empty(); });
            --pool_idle;
            if (!some) break;
            std::function<void()> job = std::move(pool_jobs.front());
            pool_jobs.pop_front();
            held.unlock();
            job();
            held.lock();
        }
        --pool_threads;
    }).detach();
}

// Work done in the order it came, on a thread of its own while there is
// some (a blit's files written: kWrite, and kWritePart's parts, which must
// go in order), so that a large save to a slow disk holds up nothing else.
struct Serial {
    std::mutex mu;
    std::deque<std::function<void()>> jobs;
    bool running = false;
};

void in_order(const std::shared_ptr<Serial>& q, std::function<void()> f) {
    std::lock_guard lock(q->mu);
    q->jobs.push_back(std::move(f));
    if (std::exchange(q->running, true)) return;
    std::thread([q] {
        std::unique_lock held(q->mu);
        while (!q->jobs.empty()) {
            std::function<void()> job = std::move(q->jobs.front());
            q->jobs.pop_front();
            held.unlock();
            job();
            held.lock();
        }
        q->running = false;
    }).detach();
}

// ---------------------------------------------------------------- waves

// kWave: a dump here read as blit reads one (wave.hpp: a VCD from its file,
// in parts at once if it is large; an FST through libfst; an ILA capture's
// CSV), under blit's memory budget, and its lanes written to a file of
// their own for blit to fetch (wavewire.hpp), removed once fetched (or when
// the agent ends). The lanes are written a piece at a time: never a second
// copy of them in memory.
std::mutex wave_files_mu;
std::set<std::string> wave_files;  // (wave_files_mu) those made and not yet fetched

void wave_files_gone() {
    std::lock_guard lock(wave_files_mu);
    for (const std::string& f : wave_files) ::unlink(f.c_str());
    wave_files.clear();
}

void wave_read(const std::string& path, uint64_t most, Writer& out) {
    auto fail = [&](const std::string& why) { out.u8(0).str(why).str(std::string()).u64(0); };
    int fd = ::open(path.c_str(), O_RDONLY | O_CLOEXEC);
    if (fd < 0) return fail(std::strerror(errno));
    char head[blit::kDumpHead] = {};
    const ssize_t got = ::pread(fd, head, sizeof head, 0);
    ::close(fd);
    auto w = std::make_shared<blit::Wave>();
    std::unique_ptr<blit::WaveLoad> load;
    if (got > 0 && blit::dump_kind(std::string_view(head, static_cast<size_t>(got))) == blit::DumpKind::kFst) {
        load = std::make_unique<blit::WaveLoad>(w, path, most);
    } else {
        blit::WaveLoad::ReadAt read_at;
        uint64_t size = 0;
        std::string why;
        if (!blit::WaveLoad::local_file(path, &read_at, &size, &why)) return fail(why);
        load = std::make_unique<blit::WaveLoad>(w, std::move(read_at), size, most);
    }
    load->wait();
    load.reset();
    if (w->vars.empty() && !w->error.empty()) return fail(w->error);
    static std::atomic<uint32_t> seq{0};
    const char* tmp = std::getenv("TMPDIR");
    const std::string file = std::string(tmp && *tmp ? tmp : "/tmp") + "/blit-agent-" + std::to_string(::getpid()) + "-" + std::to_string(seq++) + ".lanes";
    fd = ::open(file.c_str(), O_WRONLY | O_CREAT | O_EXCL | O_CLOEXEC, 0600);
    if (fd < 0) return fail("cannot write " + file + ": " + std::strerror(errno));
    {
        std::lock_guard lock(wave_files_mu);
        wave_files.insert(file);
    }
    uint64_t size = 0;
    std::string err;
    const bool wrote = blit::wave_encode(*w, [&](std::string_view piece) {
        for (size_t at = 0; at < piece.size();) {
            const ssize_t n = ::write(fd, piece.data() + at, piece.size() - at);
            if (n < 0 && errno == EINTR) continue;
            if (n <= 0) return err = std::strerror(errno), false;
            at += static_cast<size_t>(n);
        }
        size += piece.size();
        return true;
    });
    ::close(fd);
    if (!wrote) {
        ::unlink(file.c_str());
        std::lock_guard lock(wave_files_mu);
        wave_files.erase(file);
        return fail("cannot write " + file + ": " + err);
    }
    out.u8(1).str(std::string()).str(file).u64(size);
}

void wave_done(const std::string& file) {
    std::lock_guard lock(wave_files_mu);
    if (wave_files.erase(file)) ::unlink(file.c_str());
}

// kWaveOpen, kWaveLanes, kWaveClose (from agent 12): a dump read here and
// kept open, its header sent first and then only the lanes blit asks for,
// each from the change it has them up to, so that a dump of gigabytes is
// shown without all of it crossing, and one still being written is
// followed (each ask looks at the file again).
constexpr size_t kWavesOpen = 16;

void wave_op(const std::shared_ptr<Client>& cl, uint8_t what, Reader& r, Writer& out) {
    using WaveOpen = Client::WaveOpen;
    if (what == kWaveOpen) {
        const std::string path = r.str();
        const uint64_t most = r.u64();
        auto fail = [&](const std::string& why) { out.u8(0).str(why).u32(0).str(std::string()); };
        auto o = std::make_shared<WaveOpen>();
        int fd = ::open(path.c_str(), O_RDONLY | O_CLOEXEC);
        if (fd < 0) return fail(std::strerror(errno));
        char head[blit::kDumpHead] = {};
        const ssize_t got = ::pread(fd, head, sizeof head, 0);
        ::close(fd);
        auto told = [t = o->told] {
            {
                std::lock_guard l(t->mu);
                t->heard = true;
            }
            t->cv.notify_all();
        };
        if (got > 0 && blit::dump_kind(std::string_view(head, static_cast<size_t>(got))) == blit::DumpKind::kFst) {
            o->load = std::make_unique<blit::WaveLoad>(o->wave, path, most, told);
        } else {
            blit::WaveLoad::ReadAt read_at;
            uint64_t size = 0;
            std::string why;
            if (!blit::WaveLoad::local_file(path, &read_at, &size, &why)) return fail(why);
            const auto follow = size == 0 ? blit::WaveLoad::Follow::kAlways : blit::WaveLoad::Follow::kAfterHeader;
            o->load = std::make_unique<blit::WaveLoad>(o->wave, std::move(read_at), size, most, told, follow);
        }
        // (Until its definitions are read. The wave's lock is never taken
        // holding told's: the load may tell, holding the wave's.)
        // (And a moment more for the rest of it: a small dump is answered read
        // to its end, its times as they will be, as one read whole was.)
        const auto began = Clock::now();
        for (const auto until = began + std::chrono::seconds(30);;) {
            {
                std::shared_lock w(o->wave->mu);
                const bool all = o->wave->done || o->wave->settled || o->load->finished();
                if (all || (o->wave->header && Clock::now() - began >= std::chrono::milliseconds(500))) break;
            }
            std::unique_lock l(o->told->mu);
            if (!o->told->cv.wait_until(l, std::min(until, Clock::now() + std::chrono::milliseconds(100)), [&] { return o->told->heard; }) && Clock::now() >= until) break;
            o->told->heard = false;
        }
        std::string header;
        {
            std::shared_lock w(o->wave->mu);
            if (o->wave->vars.empty() && !o->wave->error.empty()) return fail(o->wave->error);
            if (!o->wave->header) return fail("it has no definitions yet (nothing has written its header)");
            blit::wave_encode_header(*o->wave, &header);
        }
        uint32_t number;
        std::shared_ptr<WaveOpen> gone;  // (closed outside the lock: its load's thread is waited for)
        {
            std::lock_guard lock(cl->waves_mu);
            number = cl->next_wave++;
            cl->waves[number] = o;
            if (cl->waves.size() > kWavesOpen) {
                gone = std::move(cl->waves.begin()->second);
                cl->waves.erase(cl->waves.begin());
            }
        }
        out.u8(1).str(std::string()).u32(number).str(header);
        return;
    }
    const uint32_t number = r.u32();
    std::shared_ptr<WaveOpen> o;
    {
        std::lock_guard lock(cl->waves_mu);
        const auto it = cl->waves.find(number);
        if (it != cl->waves.end()) o = it->second;
        if (what == kWaveClose && it != cl->waves.end()) cl->waves.erase(it);
    }
    if (what == kWaveClose) return;
    if (!o) return void(out.u8(0).str("it is no longer open there").str(std::string()));
    const uint32_t n = r.u32();
    std::vector<std::pair<uint32_t, uint64_t>> ask;
    for (uint32_t k = 0; k < n && r.ok; ++k) {
        const uint32_t lane = r.u32();
        ask.emplace_back(lane, r.u64());
    }
    const uint64_t most = r.u64();
    if (!r.ok) return void(out.u8(0).str("blit asked what the agent cannot read").str(std::string()));
    o->load->more();  // (followed: the file looked at again)
    if (o->load->rewritten()) return void(out.u8(2).str("it was written again from its start").str(std::string()));
    std::string bytes;
    {
        std::shared_lock w(o->wave->mu);
        blit::wave_encode_lanes(*o->wave, ask, static_cast<size_t>(std::min<uint64_t>(most, 64u << 20)), &bytes);
    }
    out.u8(1).str(std::string()).str(bytes);
}

// ---------------------------------------------------------------- tables

// kTable: a CSV or TSV file here read as blit's table tab reads one
// (table.hpp), only the rows asked for, and the answers, going back.
void table_op(const std::shared_ptr<Client>& cl, uint8_t what, Reader& r, Writer& out) {
    using Table = Client::Table;
    if (what == kTableOpen) {
        const std::string path = r.str();
        std::string why;
        auto t = std::make_shared<Table>();
        t->src = blit::CsvSource::open_file(path, {}, {}, &why);
        if (!t->src) return void(out.u8(0).str(why.empty() ? "it could not be read" : why));
        uint32_t number;
        {
            std::lock_guard lock(cl->tables_mu);
            number = cl->next_table++;
            cl->tables[number] = t;
        }
        // (Each column's width from its name and first rows, as the tab works it out.)
        std::vector<blit::TableColumn> cols = t->src->columns();
        out.u8(1).str("").u32(number).u64(t->src->rows()).str(t->src->kind()).u32(static_cast<uint32_t>(cols.size()));
        for (const blit::TableColumn& c : cols) out.str(c.name).u8(static_cast<uint8_t>(c.type)).u32(c.width);
        return;
    }
    const uint32_t number = r.u32();
    std::shared_ptr<Table> t;
    {
        std::lock_guard lock(cl->tables_mu);
        if (const auto it = cl->tables.find(number); it != cl->tables.end()) t = it->second;
        if (what == kTableClose) cl->tables.erase(number);
    }
    if (what == kTableClose) return;
    if (!t) {  // (closed meanwhile: an empty answer of each kind)
        if (what == kTableRows) out.u32(0);
        else if (what == kTableOrder) out.u8(0).str("the table is closed").u64(0).i64(-1);
        else if (what == kTableFind) out.i64(-1);
        else out.str("");
        return;
    }
    std::lock_guard lock(t->mu);
    const blit::CsvSource& src = *t->src;
    if (what == kTableRows) {
        const uint64_t from = r.u64();
        const uint32_t count = std::min<uint32_t>(r.u32(), 100'000);
        const uint64_t n = t->all ? src.rows() : t->order.size();
        const uint64_t to = std::min<uint64_t>(n, from + count);
        out.u32(static_cast<uint32_t>(to > from ? to - from : 0));
        std::vector<std::string> cells;
        for (uint64_t i = from; i < to; ++i) {
            const uint64_t row = t->all ? i : t->order[i];
            src.row(row, cells);
            out.u64(row).u32(static_cast<uint32_t>(cells.size()));
            for (const std::string& c : cells) out.str(c);
        }
    } else if (what == kTableOrder) {
        std::vector<blit::TableFilter> filters;
        std::string why;
        for (uint32_t n = r.u32(); n > 0 && r.ok; --n) {
            const uint32_t col = r.u32();
            const std::string typed = r.str();
            blit::TableFilter f;
            if (!blit::TableFilter::parse(col, typed, &f, &why)) return void(out.u8(0).str(why).u64(0).i64(-1));
            filters.push_back(std::move(f));
        }
        const int64_t col = r.i64();
        const bool asc = r.u8() != 0;
        const int64_t keep = r.i64();
        if (filters.empty() && col < 0) {
            t->all = true;
            t->order.clear();
        } else {
            if (filters.empty()) {
                t->order.resize(src.rows());
                for (uint32_t i = 0; i < t->order.size(); ++i) t->order[i] = i;
            } else {
                t->order = blit::table_filter(src, filters, {});
            }
            if (col >= 0) blit::table_sort(src, t->order, static_cast<uint32_t>(col), asc, {});
            t->all = false;
        }
        int64_t kept = -1;
        if (keep >= 0) {
            if (t->all) kept = keep < static_cast<int64_t>(src.rows()) ? keep : -1;
            else
                for (size_t i = 0; i < t->order.size(); ++i)
                    if (t->order[i] == static_cast<uint64_t>(keep)) {
                        kept = static_cast<int64_t>(i);
                        break;
                    }
        }
        out.u8(1).str("").u64(t->all ? src.rows() : t->order.size()).i64(kept);
    } else if (what == kTableFind) {
        const uint64_t from = r.u64();
        const std::string needle = r.str();
        const int64_t col = r.i64();
        const bool forward = r.u8() != 0;
        static const std::vector<uint32_t> none;
        const std::vector<uint32_t>& order = t->all ? none : t->order;
        out.i64(blit::table_find(src, order, t->all ? src.rows() : order.size(), from, needle, col, forward, {}));
    } else if (what == kTableStats) {
        const uint32_t col = r.u32();
        out.str(blit::table_stats_encode(blit::table_stats(src, t->order, t->all, col, {})));
    }
}

// ---------------------------------------------------------------- databases

// A SQLite database here asked (kQuery), as blit asks one of its own
// (sql.cpp): opened read only, one statement that reads, its cells as text
// (a null empty, a blob's first bytes as hex), each column's kinds of value.
void run_query(const std::string& path, const std::string& sql, uint64_t most, Writer& out) {
    auto fail = [&](const std::string& why) { out.u8(1).str(why); };
    if (FILE* f = std::fopen(path.c_str(), "rb")) {
        char head[16] = {};
        const size_t n = std::fread(head, 1, sizeof head, f);
        std::fclose(f);
        if (n != 0 && (n < sizeof head || std::memcmp(head, "SQLite format 3", 16) != 0)) return fail("not a SQLite database");
    } else {
        return fail(std::strerror(errno));
    }
    sqlite3* db = nullptr;
    if (sqlite3_open_v2(path.c_str(), &db, SQLITE_OPEN_READONLY, nullptr) != SQLITE_OK) {
        const std::string why = db ? sqlite3_errmsg(db) : "out of memory";
        sqlite3_close_v2(db);
        return fail(why);
    }
    sqlite3_busy_timeout(db, 1000);
    struct Close {
        sqlite3* db;
        ~Close() { sqlite3_close_v2(db); }
    } close{db};
    sqlite3_stmt* st = nullptr;
    const char* tail = nullptr;
    if (sqlite3_prepare_v3(db, sql.data(), static_cast<int>(sql.size()), 0, &st, &tail) != SQLITE_OK) return fail(sqlite3_errmsg(db));
    std::unique_ptr<sqlite3_stmt, int (*)(sqlite3_stmt*)> hold(st, sqlite3_finalize);
    if (!st) return fail("no statement");
    for (const char* p = tail; p && p < sql.data() + sql.size(); ++p)
        if (*p != ' ' && *p != '\n' && *p != '\t' && *p != '\r' && *p != ';') return fail("one statement at a time");
    if (!sqlite3_stmt_readonly(st)) return fail("only what reads");
    const int n = sqlite3_column_count(st);
    Writer rows;
    uint64_t count = 0;
    bool cut = false;
    std::vector<uint8_t> seen(static_cast<size_t>(n), 0);
    for (;;) {
        const int rc = sqlite3_step(st);
        if (rc == SQLITE_DONE) break;
        if (rc != SQLITE_ROW) return fail(sqlite3_errmsg(db));
        if (count >= most || rows.b.size() > kQueryMost) {
            cut = true;
            break;
        }
        for (int c = 0; c < n; ++c) {
            uint8_t& k = seen[static_cast<size_t>(c)];
            switch (sqlite3_column_type(st, c)) {
                case SQLITE_NULL: rows.str("", 0); continue;
                case SQLITE_INTEGER: k |= 1; break;
                case SQLITE_FLOAT: k |= 2; break;
                case SQLITE_BLOB: {
                    k |= 4;
                    const auto* b = static_cast<const uint8_t*>(sqlite3_column_blob(st, c));
                    const int len = sqlite3_column_bytes(st, c);
                    std::string s = "x'";
                    char h[3];
                    for (int i = 0; i < len && i < 32; ++i) {
                        std::snprintf(h, sizeof h, "%02x", b[i]);
                        s += h;
                    }
                    s += len > 32 ? "\xE2\x80\xA6' (" + std::to_string(len) + " bytes)" : std::string("'");
                    rows.str(s);
                    continue;
                }
                default: k |= 4; break;
            }
            const auto* t = reinterpret_cast<const char*>(sqlite3_column_text(st, c));
            rows.str(t ? t : "", t ? static_cast<size_t>(sqlite3_column_bytes(st, c)) : 0);
        }
        ++count;
    }
    out.u8(0).str("").u8(cut).u32(static_cast<uint32_t>(n));
    for (int c = 0; c < n; ++c) {
        const char* name = sqlite3_column_name(st, c);
        out.str(name ? name : "");
    }
    out.u64(count);
    out.b += rows.b;
    for (const uint8_t k : seen) out.u8(k);
}

// ---------------------------------------------------------------- files

// ---------------------------------------------------------------- files

int64_t mtime_ns(const struct stat& st) {
#if defined(__APPLE__)
    return static_cast<int64_t>(st.st_mtimespec.tv_sec) * 1'000'000'000 + st.st_mtimespec.tv_nsec;
#else
    return static_cast<int64_t>(st.st_mtim.tv_sec) * 1'000'000'000 + st.st_mtim.tv_nsec;
#endif
}

// A file whole into `out` (no more than `most` bytes). The status as kRead
// has it; with text_only, a file with a zero byte in its first 8 KB is not
// read further (status 2, as for something that is not a file).
uint8_t read_file(const std::string& path, uint64_t most, std::string* out, int64_t* modified, bool text_only = false) {
    const int fd = ::open(path.c_str(), O_RDONLY | O_CLOEXEC);
    if (fd < 0) return errno == ENOENT ? 1 : 4;
    struct stat st{};
    if (::fstat(fd, &st) != 0) {
        ::close(fd);
        return 4;
    }
    if (!S_ISREG(st.st_mode) || static_cast<uint64_t>(st.st_size) > most) {
        const bool file = S_ISREG(st.st_mode);
        ::close(fd);
        return file ? 3 : 2;
    }
    *modified = mtime_ns(st);
    size_t got = 0;
    bool binary = false;
    out->resize_and_overwrite(static_cast<size_t>(st.st_size), [&](char* p, size_t n) {
        constexpr size_t kFirst = 8192;
        while (got < n) {
            const ssize_t k = ::read(fd, p + got, (text_only && got < kFirst ? std::min(n, kFirst) : n) - got);
            if (k > 0) got += static_cast<size_t>(k);
            else if (k < 0 && errno == EINTR) continue;
            else break;
            if (text_only && got <= kFirst && (got == n || got == kFirst) && std::memchr(p, 0, got)) {
                binary = true;
                break;
            }
        }
        return binary ? 0 : got;
    });
    ::close(fd);
    return binary ? 2 : 0;
}

// A part of a file into `out`: from offset, no more than length bytes (none
// past its end), and its whole size. The status as kRead has it.
uint8_t read_part(const std::string& path, uint64_t offset, uint64_t length, std::string* out, uint64_t* size, int64_t* modified) {
    const int fd = ::open(path.c_str(), O_RDONLY | O_CLOEXEC);
    if (fd < 0) return errno == ENOENT ? 1 : 4;
    struct stat st{};
    const bool stated = ::fstat(fd, &st) == 0;
    if (!stated || !S_ISREG(st.st_mode)) {
        ::close(fd);
        return stated ? 2 : 4;
    }
    *size = static_cast<uint64_t>(st.st_size);
    *modified = mtime_ns(st);
    const uint64_t n = offset < *size ? std::min(length, *size - offset) : 0;
    size_t got = 0;
    bool failed = false;
    out->resize_and_overwrite(static_cast<size_t>(n), [&](char* p, size_t want) {
        while (got < want) {
            const ssize_t k = ::pread(fd, p + got, want - got, static_cast<off_t>(offset + got));
            if (k > 0) got += static_cast<size_t>(k);
            else if (k < 0 && errno == EINTR) continue;
            else {
                failed = k < 0;
                break;
            }
        }
        return got;
    });
    ::close(fd);
    return failed ? 4 : 0;
}

// A file being written as safewrite.hpp says: through a new file beside it
// (made under a random name with O_EXCL and O_NOFOLLOW, readable only by its
// owner until it has the file's owner and mode), so that it is never seen
// half written and nobody can plant a link that makes the save write
// somewhere else; through a link to the file it names; where it is when
// that keeps what a new file would lose (hard links, another owner's file, a
// folder that cannot be written in). A read-only file is written all the
// same, as a save from blit asks for (blit asks first on this machine).
// Its text comes whole (kWrite) or a part at a time (kWritePart).
struct Writing {
    blit::SafeWrite file;
    std::string path, err;  // (err: why it failed, once it has: what comes after is dropped)

    bool begin(std::string p) {
        path = std::move(p);
        err.clear();
        if (file.begin(path, blit::SafeWrite::kForce) != blit::SafeWrite::kOpen) {
            err = std::format("cannot save {}: {}", path, file.why());
            return false;
        }
        return true;
    }
    void add(std::string_view data) {
        if (err.empty() && !file.add(data)) err = std::format("cannot save {}: {}", path, file.why());
    }
    bool finish(std::string* why, int64_t* modified) {
        if (err.empty() && !file.commit()) err = std::format("cannot save {}: {}", path, file.why());
        file.abort();
        if (!err.empty()) return *why = err, false;
        struct stat st{};
        if (::stat(file.path().c_str(), &st) == 0) *modified = mtime_ns(st);
        return true;
    }
};

bool write_file(std::string path, std::string_view data, std::string* err, int64_t* modified) {
    Writing w;
    if (w.begin(std::move(path))) w.add(data);
    return w.finish(err, modified);
}

// A blit's files being written a part at a time (kWritePart), by their
// numbers: only ever touched by its writing thread (in_order).
struct Writes : Serial {
    std::map<uint32_t, Writing> open;
};

bool make_dirs(const std::string& path, bool parents, std::string* err) {
    if (parents)
        for (size_t at = 1; (at = path.find('/', at)) != std::string::npos; ++at) ::mkdir(path.substr(0, at).c_str(), 0755);
    if (::mkdir(path.c_str(), 0755) == 0 || (parents && errno == EEXIST)) return true;
    *err = std::format("cannot make {}: {}", path, std::strerror(errno));
    return false;
}

std::string home() {
    const char* h = std::getenv("HOME");
    return h ? h : "";
}

// A path as a URL writes it (the trash's Path=): each byte but the
// unreserved ones and '/' as %XX.
std::string url_escaped(std::string_view p) {
    std::string out;
    for (const char ch : p) {
        const unsigned char c = static_cast<unsigned char>(ch);
        if (std::isalnum(c) || c == '/' || c == '-' || c == '_' || c == '.' || c == '~') out += ch;
        else out += std::format("%{:02X}", c);
    }
    return out;
}

// Into a trash folder (its files/ and info/, made if need be with `mode`)
// under a name not taken in either, with a note of where it came from
// (`noted`: its path as the note has it). 0, or errno's reason it could not
// be moved there (EXDEV: another file system).
int trash_into(const std::string& base, const std::string& path, const std::string& noted, mode_t mode) {
    const std::string files = base + "/files", info = base + "/info";
    ::mkdir(base.c_str(), mode), ::mkdir(files.c_str(), mode), ::mkdir(info.c_str(), mode);
    const std::string leaf = path.substr(path.find_last_of('/') + 1);
    const size_t dot = leaf.rfind('.');
    const std::string stem = dot == std::string::npos || dot == 0 ? leaf : leaf.substr(0, dot), ext = dot == std::string::npos || dot == 0 ? "" : leaf.substr(dot);
    std::string target = leaf, note;
    int fd = -1;
    for (int k = 1; k < 10000; target = std::format("{} {}{}", stem, ++k, ext)) {
        if (::access((files + "/" + target).c_str(), F_OK) == 0) continue;
        note = info + "/" + target + ".trashinfo";
        fd = ::open(note.c_str(), O_WRONLY | O_CREAT | O_EXCL | O_CLOEXEC, 0600);  // (made first, to keep the name, as the desktop's own trash does)
        if (fd >= 0 || errno != EEXIST) break;
    }
    if (fd >= 0) {
        char when[32];
        const time_t now = ::time(nullptr);
        struct tm t;
        ::localtime_r(&now, &t);
        std::strftime(when, sizeof when, "%Y-%m-%dT%H:%M:%S", &t);
        const std::string text = std::format("[Trash Info]\nPath={}\nDeletionDate={}\n", url_escaped(noted), when);
        [[maybe_unused]] const ssize_t put = ::write(fd, text.data(), text.size());
        ::close(fd);
    }
    if (::rename(path.c_str(), (files + "/" + target).c_str()) == 0) return 0;
    const int why = errno;
    if (fd >= 0) ::unlink(note.c_str());
    return why;
}

// Into the freedesktop trash (~/.local/share/Trash), as file managers do,
// with a note of where it came from. What is on another file system than
// home's (/tmp, /scratch, a second disk) goes into that one's own trash,
// .Trash-UID at its top, as the desktop's file managers do.
bool trash(const std::string& named, std::string* err) {
    // What is moved: the last name as it is (a link itself, not what it
    // names) in the folder it is really in, so that the note says where it
    // came from whatever links and ".." led there. A name of "." or ".."
    // (or none: "dir/") names no one thing to move.
    const size_t cut = named.find_last_of('/');
    const std::string leaf = cut == std::string::npos ? named : named.substr(cut + 1);
    if (leaf.empty() || leaf == "." || leaf == "..") {
        *err = std::format("cannot move {} to the trash: it names no file or folder of its own", named);
        return false;
    }
    char real[PATH_MAX];
    const std::string folder = cut == std::string::npos ? "." : cut == 0 ? "/" : named.substr(0, cut);
    if (!::realpath(folder.c_str(), real)) {
        *err = std::format("cannot move {} to the trash: {}", named, std::strerror(errno));
        return false;
    }
    const std::string path = (std::strcmp(real, "/") == 0 ? std::string() : std::string(real)) + "/" + leaf;
    const char* data = std::getenv("XDG_DATA_HOME");
    const std::string base = (data && *data ? std::string(data) : home() + "/.local/share") + "/Trash";
    make_dirs(base, true, err);
    int why = trash_into(base, path, path, 0700);
    if (why == 0) return true;
    std::string also;
    struct stat at{}, up{};
    if (why == EXDEV && ::lstat(path.c_str(), &at) == 0) {
        std::string top = path.substr(0, path.find_last_of('/'));
        while (!top.empty()) {
            const std::string parent = top.substr(0, top.find_last_of('/'));
            if (::stat(parent.empty() ? "/" : parent.c_str(), &up) != 0 || up.st_dev != at.st_dev) break;
            top = parent;
        }
        const std::string vol = top + "/.Trash-" + std::to_string(::getuid());
        // (Its path from the top, as the trash spec has it for a volume's trash.)
        const int vwhy = trash_into(vol, path, path.substr(std::min(path.size(), top.size() + 1)), 0700);
        if (vwhy == 0) return true;
        also = std::format(" (nor to {}: {}; delete it from a terminal to delete it for good)", vol, std::strerror(vwhy));
    }
    *err = std::format("cannot move {} to the trash: {}{}", path, std::strerror(why), also);
    return false;
}

std::string which(const std::string& program, const char* path) {
    if (program.contains('/')) return ::access(program.c_str(), X_OK) == 0 ? program : std::string();
    const std::string_view dirs = path ? path : "/usr/bin:/bin";
    for (size_t at = 0; at <= dirs.size();) {
        const size_t colon = dirs.find(':', at);
        const std::string_view d = dirs.substr(at, colon == std::string_view::npos ? std::string_view::npos : colon - at);
        const std::string full = std::format("{}/{}", d.empty() ? "." : d, program);
        struct stat st;
        if (::stat(full.c_str(), &st) == 0 && S_ISREG(st.st_mode) && ::access(full.c_str(), X_OK) == 0) return full;
        if (colon == std::string_view::npos) break;
        at = colon + 1;
    }
    return {};
}

// A blit's searches (kWalk, kGrep): no more than kSearchesMost at once
// (typing a query starts one for each refinement; those it no longer wants
// it cancels, kCancel), and each thread they run on at a lower priority, so
// that a shared login node and its file servers are not taken over.
constexpr int kSearchesMost = 2;

std::shared_ptr<std::atomic<bool>> search_ask(Client& c, uint32_t id) {
    auto stop = std::make_shared<std::atomic<bool>>(false);
    std::lock_guard lock(c.search_mu);
    c.cancels[id] = stop;
    return stop;
}

// (On its thread) its turn: false if it was cancelled while it waited.
bool search_begin(Client& c, const std::atomic<bool>& stop) {
    std::unique_lock lock(c.search_mu);
    c.search_cv.wait(lock, [&] { return c.searches < kSearchesMost || stop.load(); });
    if (stop.load()) return false;
    ++c.searches;
    return true;
}

void search_end(Client& c, uint32_t id, bool began) {
    std::lock_guard lock(c.search_mu);
    if (began) --c.searches;
    c.cancels.erase(id);
    c.search_cv.notify_all();
}

void search_priority() {
#if defined(__linux__)
    ::setpriority(PRIO_PROCESS, static_cast<id_t>(::syscall(SYS_gettid)), 10);  // (Linux's nice is the thread's own)
#endif
}

// The latest few folders walked, by number, for searches in them.
std::mutex walks_mu;
std::map<uint32_t, std::shared_ptr<const blit::FileIndex>> walks;
uint32_t next_walk = 1;


// ---------------------------------------------------------------- programs

// What a program has been sent and has not yet taken is held here up to
// kInMost: past that, blit is told to hold what it sends until the
// program has taken all but kInLess (kInFlow), so that what is held stays
// a few MB (what was on its way still comes).
constexpr size_t kInMost = 1u << 20, kInLess = 256u << 10;
// What a program kept running writes is kept, the latest kKeptMost of it,
// for blit to have when it comes back (kResume).
constexpr size_t kKeptMost = 4u << 20;
// No program's output is read for a blit that has more than this waiting to
// go to it already (the connection is slower than the program): the
// program waits, as one writing into a full pipe does.
constexpr size_t kOutMost = 1u << 20;

struct Child {
    pid_t pid = -1;
    int in = -1, out = -1, err = -1;  // (on a pseudo-terminal, in and out are one descriptor)
    bool pty = false;
    std::string pending;    // input not written yet (from pending_at)
    size_t pending_at = 0;
    bool in_paused = false; // blit has been told to hold its input (kInFlow)
    bool close_in = false;  // and then its input closes
    bool paused = false;    // blit has more of its output than it has taken yet: none is read until it asks again (kFlow)
    bool exited = false;
    int status = 0;
    // Kept running when blit goes (kKeep), and what it wrote: the latest
    // of it, as it came (stream, bytes), and how much of each stream there
    // has been in all.
    bool keep = false, work = false;
    std::deque<std::pair<uint8_t, std::string>> kept;
    size_t kept_bytes = 0;
    uint64_t total[3] = {0, 0, 0};
    bool behind = false;     // blit has not had what was kept since it went (until kResume)
    bool was_working = false;  // (as blit was last told, kWorking)
    // Given work (kBusy) until it writes `done`: how many pieces, and the
    // end of what it last wrote (done may come in two reads).
    std::string done, tail;
    int busy = 0;
    // Told to end (blit went, or quit): when it is killed if it has not
    // ended, and when it is let go of if something it started still holds
    // its pipes.
    bool ending = false, killed = false;
    Clock::time_point end_at{};

    void keep_output(uint8_t stream, std::string_view b) {
        total[stream] += b.size();
        if (b.size() > kKeptMost) b.remove_prefix(b.size() - kKeptMost);
        kept.emplace_back(stream, std::string(b));
        kept_bytes += b.size();
        while (kept_bytes > kKeptMost && kept.size() > 1) {
            kept_bytes -= kept.front().second.size();
            kept.pop_front();
        }
    }
    void watch_done(std::string_view b) {
        if (done.empty() || busy <= 0) return;
        std::string seen = tail;
        seen.append(b);
        for (size_t at = 0; busy > 0 && (at = seen.find(done, at)) != std::string::npos; at += done.size()) --busy;
        tail = seen.size() >= done.size() ? seen.substr(seen.size() - done.size() + 1) : seen;
    }
    // Working, as quitting asks: a task's while it runs; a shell's while a
    // program is in front of it; one given work until its done.
    bool working() const {
        if (!keep || exited || ending) return false;
        if (work || busy > 0) return true;
        if (!pty || out < 0) return false;
        const pid_t front = ::tcgetpgrp(out);
        return front > 0 && front != pid;
    }
};

// A blit, by the name it gives itself: what it started. One with no name (an older blit, or the agent of
// one connection) does not outlast its connection.
struct Session {
    std::string name;
    uint32_t serial = 0;  // (its own number, for the askpass to name it by: a session with no name has one too)
    uint64_t hello = 0;   // (when its blit last said hello, counted: the latest is the one a pinentry with no session asks)
    std::shared_ptr<Client> client;
    uint32_t level = 0;  // (what blit says of itself in kHello: 3 understands kInFlow, 4 kWorking, 6 kEdit)
    std::map<uint32_t, Child> children;
    std::vector<std::string> env;  // the connection's environment (PATH, SSH_AUTH_SOCK), for what is started on it

    // A variable of that environment (or this process's).
    const char* var(std::string_view called) const {
        for (const std::string& e : env)
            if (e.size() > called.size() && e.starts_with(called) && e[called.size()] == '=') return e.c_str() + called.size() + 1;
        return env.empty() ? std::getenv(std::string(called).c_str()) : nullptr;
    }
};
std::vector<std::shared_ptr<Session>> sessions;

// How long the agent waits for a blit (blit says, in kHello).
std::chrono::seconds idle_for{600}, keep_for{86400};

void in_flow(Session& s, uint32_t id, Child& c, bool paused) {
    if (c.in_paused == paused || (paused && s.level < 3)) return;
    c.in_paused = paused;
    if (!s.client) return;
    Writer w;
    w.u32(id).u8(paused);
    send_frame(*s.client, kInFlow, 0, w.b);
}

// (quiet: what it writes as errors goes nowhere, rather than to blit, which would not read it.)
bool spawn(Session& s, uint32_t id, const std::string& cwd, std::vector<std::string> argv, std::span<const std::string> env, bool quiet, std::string* err) {
    int in[2], out[2], er[2] = {-1, -1};
    if (::pipe(in) != 0) return *err = "cannot make a pipe", false;
    if (::pipe(out) != 0) {
        ::close(in[0]), ::close(in[1]);
        return *err = "cannot make a pipe", false;
    }
    if (!quiet && ::pipe(er) != 0) {
        ::close(in[0]), ::close(in[1]), ::close(out[0]), ::close(out[1]);
        return *err = "cannot make a pipe", false;
    }
    for (const int fd : {in[1], out[0], er[0]}) {
        if (fd < 0) continue;
        ::fcntl(fd, F_SETFD, FD_CLOEXEC);
        ::fcntl(fd, F_SETFL, ::fcntl(fd, F_GETFL) | O_NONBLOCK);
    }
    // Into its folder by way of a shell (posix_spawn has no portable way),
    // which then becomes the program itself.
    std::vector<std::string> words;
    if (!cwd.empty()) {
        words = {"/bin/sh", "-c", "cd \"$1\" && shift && exec \"$@\"", "sh", cwd};
        words.insert(words.end(), argv.begin(), argv.end());
    } else {
        words = std::move(argv);
    }
    std::vector<char*> args;
    for (std::string& w : words) args.push_back(w.data());
    args.push_back(nullptr);
    // The environment: the connection's (the PATH a login there has now,
    // its SSH_AUTH_SOCK), or this process's for one that did not say, and
    // what blit gives over it.
    std::vector<std::string> envs;
    auto given = [&](std::string_view var) {
        const std::string_view name = var.substr(0, var.find('=') + 1);
        return std::ranges::any_of(env, [&](const std::string& e) { return e.starts_with(name); });
    };
    if (!s.env.empty()) {
        for (const std::string& e : s.env)
            if (!given(e)) envs.push_back(e);
    } else {
        for (char** e = environ; e && *e; ++e)
            if (!given(*e)) envs.emplace_back(*e);
    }
    envs.insert(envs.end(), env.begin(), env.end());
    std::vector<char*> envp;
    for (std::string& e : envs) envp.push_back(e.data());
    envp.push_back(nullptr);
    posix_spawn_file_actions_t fa;
    posix_spawn_file_actions_init(&fa);
    posix_spawn_file_actions_adddup2(&fa, in[0], 0);
    posix_spawn_file_actions_adddup2(&fa, out[1], 1);
    if (quiet) posix_spawn_file_actions_addopen(&fa, 2, "/dev/null", O_WRONLY, 0);
    else posix_spawn_file_actions_adddup2(&fa, er[1], 2);
    for (const int fd : {in[0], out[1], er[1]})
        if (fd >= 0) posix_spawn_file_actions_addclose(&fa, fd);
    // (A process group of its own: what it starts in turn, a language
    // server's worker, is ended with it when blit goes.)
    posix_spawnattr_t attr;
    posix_spawnattr_init(&attr);
    posix_spawnattr_setflags(&attr, POSIX_SPAWN_SETPGROUP | POSIX_SPAWN_SETSIGDEF);
    posix_spawnattr_setpgroup(&attr, 0);
    {  // (what the agent ignores, a hangup above all, not ignored by what it starts)
        sigset_t def;
        sigemptyset(&def);
        for (const int sig : {SIGHUP, SIGTERM, SIGINT, SIGQUIT, SIGPIPE}) sigaddset(&def, sig);
        posix_spawnattr_setsigdefault(&attr, &def);
    }
    pid_t pid = 0;
    const int rc = ::posix_spawnp(&pid, args[0], &fa, &attr, args.data(), envp.data());
    posix_spawnattr_destroy(&attr);
    posix_spawn_file_actions_destroy(&fa);
    ::close(in[0]), ::close(out[1]);
    if (er[1] >= 0) ::close(er[1]);
    if (rc != 0) {
        ::close(in[1]), ::close(out[0]);
        if (er[0] >= 0) ::close(er[0]);
        *err = std::format("cannot run {}: {}", words.empty() ? "" : words[0], std::strerror(rc));
        return false;
    }
    Child& c = s.children[id];
    c.pid = pid, c.in = in[1], c.out = out[0], c.err = er[0];
    return true;
}

// Once blit has gone, what it started is told to end; whatever has not by
// kKillAfter is killed, and whatever still holds a pipe open by kLeaveAfter
// (a program that has left its group) is left.
constexpr auto kKillAfter = std::chrono::seconds(2), kLeaveAfter = std::chrono::seconds(3);

// A program's process group (its own: spawn), and the program, if it is
// still there, sent `sig` (signal_group); as the agent ends it
// (signal_child), a terminal's hung up on instead. (The group
// even when the program has exited: what it started may still be running.
// Its pid is not another program's meanwhile: finish_children.)
void signal_group(Child& c, int sig) {
    if (c.pid <= 0) return;
    // (And the program in front of a terminal's shell, which a shell with
    // job control puts in a group of its own.)
    if (c.pty && c.out >= 0)
        if (const pid_t front = ::tcgetpgrp(c.out); front > 0 && front != c.pid) ::kill(-front, sig);
    ::kill(-c.pid, sig);
    if (!c.exited) ::kill(c.pid, sig);
}

void signal_child(Child& c, int sig) {
    signal_group(c, c.pty && sig == SIGTERM ? SIGHUP : sig);  // (a shell does not end on SIGTERM; a terminal that hangs up ends it)
}

void end_child(Child& c) {
    if (c.ending) return;
    c.ending = true;
    c.was_working = false;  // (not working from now: what holds the agent is looked at again at once, not at the next look)
    c.paused = false;  // (what it still writes is read, so that it can end)
    c.end_at = Clock::now();
    signal_child(c, SIGTERM);
}

// The ending programs that have not ended in time: killed, and then let go of.
void hurry_children(Session& s) {
    const Clock::time_point now = Clock::now();
    for (auto it = s.children.begin(); it != s.children.end();) {
        Child& c = it->second;
        if (c.ending && !c.killed && now - c.end_at >= kKillAfter) {
            c.killed = true;
            signal_child(c, SIGKILL);
        }
        if (c.ending && now - c.end_at >= kLeaveAfter) {
            for (int* fd : {&c.out, &c.err})
                if (*fd >= 0) ::close(*fd), *fd = -1;
            if (c.in >= 0 && c.in != c.out) ::close(c.in);
            c.in = -1;
            if (c.pid > 0 && !c.exited) {
                ++it;  // (killed: it is reaped when it goes)
                continue;
            }
            int st = 0;
            if (c.pid > 0) ::waitpid(c.pid, &st, WNOHANG);
            it = s.children.erase(it);
            continue;
        }
        ++it;
    }
}

// A program's end is told once all it wrote has gone, and it has exited.
// (It is waited for only then: until that its pid, and so its process
// group's, is not given to another program, which signal_child would
// otherwise reach.) One kept running while blit is away keeps its end for
// when blit comes back.
void finish_children(Session& s) {
    for (auto it = s.children.begin(); it != s.children.end();) {
        Child& c = it->second;
        if (!c.exited && c.pid > 0) {
            siginfo_t si{};
            if (::waitid(P_PID, static_cast<id_t>(c.pid), &si, WEXITED | WNOHANG | WNOWAIT) == 0 && si.si_pid == c.pid)
                c.exited = true, c.status = si.si_code == CLD_EXITED ? si.si_status : 128 + si.si_status;
        }
        const bool told_later = c.keep && !c.ending && (!s.client || c.behind);
        if (c.exited && c.out < 0 && c.err < 0 && !told_later) {
            int st = 0;
            if (c.pid > 0) ::waitpid(c.pid, &st, WNOHANG);  // (now let go of)
            if (c.in >= 0) ::close(c.in);
            if (s.client && !c.ending) {
                Writer w;
                w.u32(it->first).u32(static_cast<uint32_t>(c.status));
                send_frame(*s.client, kExit, 0, w.b);
            }
            it = s.children.erase(it);
        } else {
            ++it;
        }
    }
}

// What a program kept running wrote that blit has not had (from `had` of
// each stream), sent; where some of that was let go of, from the first
// line after the gap (a terminal's screen, the kernel's messages: a line
// cut in two would be wrong).
void send_kept(Client& cl, uint32_t id, Child& c, const uint64_t had[3]) {
    uint64_t at[3];
    for (int s = 1; s <= 2; ++s) at[s] = c.total[s];
    for (const auto& [s, b] : c.kept) at[s] -= b.size();  // (where what is kept starts, of each stream)
    bool cut[3] = {false, had[1] < at[1], had[2] < at[2]};
    for (const auto& [s, b] : c.kept) {
        const uint64_t from = at[s];
        at[s] += b.size();
        if (at[s] <= had[s]) continue;
        std::string_view part(b);
        if (had[s] > from) part.remove_prefix(static_cast<size_t>(had[s] - from));
        if (cut[s]) {
            const size_t nl = part.find('\n');
            if (nl == std::string_view::npos) continue;
            part.remove_prefix(nl + 1);
            cut[s] = false;
        }
        if (part.empty()) continue;
        Writer w;
        w.u32(id).u8(s).str(part.data(), part.size());
        send_frame(cl, kOutput, 0, w.b);
    }
}

// blit has gone from a session: what it started ends, but what it asked to
// be kept running (if it is a session that outlasts its connection).
void detach(Session& s) {
    s.client.reset();
    for (auto& [id, c] : s.children) {
        c.paused = false;  // (read now as it comes: kept, or so that it can end)
        if (c.keep && !s.name.empty()) c.behind = true;
        else end_child(c);
    }
}

void end_session(Session& s) {
    for (auto& [id, c] : s.children) end_child(c);
}

// ---------------------------------------------------------------- requests

// The daemon is to end: everything it runs, and then it (the main loop).
bool ending_all = false;
Clock::time_point ending_since{};
bool quick = false;  // a blit quit and left nothing working: the agent ends as soon as nothing holds it

void stop_listening();

void end_all() {
    if (ending_all) return;
    ending_all = true;
    stop_listening();
    ending_since = Clock::now();
    for (const std::shared_ptr<Session>& s : sessions) end_session(*s);
}

std::shared_ptr<Session> session_named(const std::string& name) {
    if (!name.empty())
        for (const std::shared_ptr<Session>& s : sessions)
            if (s->name == name) return s;
    static uint32_t next_serial = 1;
    auto s = std::make_shared<Session>();
    s->name = name;
    s->serial = next_serial++;
    sessions.push_back(s);
    return s;
}

void close_client(Client& c) {
    std::lock_guard lock(c.mu);
    if (c.gone && c.in < 0) return;
    c.gone = true;
    c.pending.clear(), c.at = 0;
    c.room.notify_all();  // (a large reply's pieces waiting to go: they go nowhere)
}

bool listening = false;  // (a daemon: blits come and go; else the agent of one connection)
// Its socket, and the lock that says it is the one serving it: let go of
// as soon as it is ending, so that a blit coming meanwhile starts another.
std::string sock_path;
int listen_fd = -1, lock_fd = -1;

void stop_listening() {
    if (listen_fd < 0) return;
    ::close(listen_fd);
    listen_fd = -1;
    ::unlink(sock_path.c_str());
    ::unlink((sock_path + ".lock").c_str());  // (one that opened it meanwhile serves a socket nobody finds, and ends idle)
    ::close(lock_fd);
    lock_fd = -1;
}

// ---------------------------------------------------------------- EDITOR in its terminals

// The terminals the agent starts have EDITOR (and VISUAL) set to the agent
// itself, `blit-agent --edit`, which asks the blit of the terminal's
// session to open the files given and waits until their tabs are closed:
// git commit's message, crontab -e, a pager's v. It asks on a socket of
// the agent's in its 0700 folder (one for each agent process); a thread
// takes what it asks and hands it to the main loop, which sends it to the
// session's blit (kEdit) and answers when blit says the tabs are closed
// (kEdited), or at once, why not, when there is no blit to ask.
std::string socket_dir();
int connect_to(const std::string& path);
std::string self_path;  // (this program, as a whole path: what EDITOR runs)
std::string edit_path;  // (its socket: "" until a terminal has needed it)
std::string edit_program;  // (what EDITOR is: a link to this program, NAME-edit, which edits as --edit does)
int edit_fd = -1;
struct EditAsk {
    int fd = -1;
    std::string session;
    std::vector<std::string> files;
};
std::mutex edit_mu;
std::vector<EditAsk> edit_asks;  // (edit_mu) come, not yet handed on
struct Editing {
    int fd = -1;
    std::weak_ptr<Session> session;
};
std::map<uint32_t, Editing> editing;  // (main loop) asked of a blit, waiting for its kEdited
uint32_t next_edit = 1;

void edit_answer(int fd, const std::string& line) {
    [[maybe_unused]] const ssize_t n = ::write(fd, line.data(), line.size());
    ::close(fd);
}

// A socket of the agent's own in its 0700 folder (`name`-PID), listened on:
// its descriptor (-1 if it could not be made), and its path.
int listen_local(const char* name, std::string* path) {
    const std::string dir = socket_dir();
    if (dir.empty()) return -1;
    *path = std::format("{}/{}-{}", dir, name, ::getpid());
    if (path->size() >= sizeof(sockaddr_un{}.sun_path)) return -1;
    ::unlink(path->c_str());
    sockaddr_un a{};
    a.sun_family = AF_UNIX;
    std::memcpy(a.sun_path, path->c_str(), path->size() + 1);
    const int fd = ::socket(AF_UNIX, SOCK_STREAM, 0);
    if (fd < 0) return -1;
    ::fcntl(fd, F_SETFD, FD_CLOEXEC);
    const mode_t was = ::umask(077);
    const bool bound = ::bind(fd, reinterpret_cast<sockaddr*>(&a), sizeof a) == 0 && ::listen(fd, 16) == 0;
    ::umask(was);
    if (!bound) {
        ::close(fd);
        return -1;
    }
    return fd;
}

// One that connected to such a socket (accept's): whether it is this user's.
bool peer_is_mine(int c) {
#if defined(__linux__)
    ucred cred{};
    socklen_t len = sizeof cred;
    return ::getsockopt(c, SOL_SOCKET, SO_PEERCRED, &cred, &len) == 0 && cred.uid == ::getuid();
#else
    uid_t uid = 0;
    gid_t gid = 0;
    return ::getpeereid(c, &uid, &gid) == 0 && uid == ::getuid();
#endif
}

// A link beside this program, named for what it is for (blit-agent-...-edit,
// as EDITOR is run: a whole path with nothing after it), to this program,
// which then knows by its name what it is to do: `name` beside it (false if
// it cannot be made there).
bool link_beside(const std::string& name) {
    const std::string target = self_path.substr(self_path.rfind('/') + 1);
    char linked[PATH_MAX];
    const ssize_t length = ::readlink(name.c_str(), linked, sizeof linked - 1);
    if (length > 0 && std::string_view(linked, static_cast<size_t>(length)) == target) return true;
    const std::string part = std::format("{}.{}", name, ::getpid());
    ::unlink(part.c_str());
    if (::symlink(target.c_str(), part.c_str()) != 0 || ::rename(part.c_str(), name.c_str()) != 0) {
        ::unlink(part.c_str());
        return false;
    }
    return true;
}

bool edit_server() {
    if (edit_fd >= 0) return true;
    if (self_path.empty()) return false;
    std::string path;
    const int fd = listen_local("edit", &path);
    if (fd < 0) return false;
    // EDITOR a program's whole path with nothing after it, as `"$EDITOR" file`
    // needs: a link beside this program whose name says what it is for.
    // (Where it cannot be made, the program and --edit, which most run with a shell.)
    edit_program = self_path + "-edit";
    if (!link_beside(edit_program)) edit_program = self_path + " --edit";
    edit_fd = fd, edit_path = path;
    std::thread([fd] {
        for (;;) {
            const int c = ::accept(fd, nullptr, nullptr);
            if (c < 0) {
                if (errno == EINTR) continue;
                return;
            }
            ::fcntl(c, F_SETFD, FD_CLOEXEC);
            if (!peer_is_mine(c)) {
                ::close(c);
                continue;
            }
            // What it asks: its session's name, then a whole path a line, then its end (5 s at most).
            timeval tv{5, 0};
            ::setsockopt(c, SOL_SOCKET, SO_RCVTIMEO, &tv, sizeof tv);
            std::string got;
            char buf[4096];
            for (ssize_t k; got.size() < (1u << 20) && (k = ::read(c, buf, sizeof buf)) > 0;) got.append(buf, static_cast<size_t>(k));
            EditAsk ask;
            ask.fd = c;
            size_t at = 0;
            for (bool first = true; at < got.size(); first = false) {
                size_t nl = got.find('\n', at);
                if (nl == std::string::npos) nl = got.size();
                std::string line = got.substr(at, nl - at);
                at = nl + 1;
                if (first) ask.session = std::move(line);
                else if (!line.empty() && line[0] == '/') ask.files.push_back(std::move(line));
            }
            if (ask.files.empty()) {
                edit_answer(c, "error no file to open\n");
                continue;
            }
            {
                std::lock_guard lock(edit_mu);
                edit_asks.push_back(std::move(ask));
            }
            wake_loop();
        }
    }).detach();
    return true;
}

// (Main loop) what the helper asked, handed to its session's blit.
void edit_hand_on() {
    std::vector<EditAsk> asks;
    {
        std::lock_guard lock(edit_mu);
        asks.swap(edit_asks);
    }
    for (EditAsk& a : asks) {
        std::shared_ptr<Session> s;
        for (const std::shared_ptr<Session>& x : sessions)
            if (x->name == a.session && !a.session.empty()) s = x;
        if (!s || !s->client || s->level < 6) {
            edit_answer(a.fd, "error no blit is attached to open it\n");
            continue;
        }
        const uint32_t id = next_edit++;
        Writer w;
        w.u32(id).u32(static_cast<uint32_t>(a.files.size()));
        for (const std::string& f : a.files) w.str(f);
        editing[id] = {a.fd, s};
        send_frame(*s->client, kEdit, 0, w.b);
    }
}

// (Main loop) a session's blit gone: what it was asked to open is not waited for.
void edit_lost(const Session* s) {
    for (auto it = editing.begin(); it != editing.end();) {
        const std::shared_ptr<Session> of = it->second.session.lock();
        if (of && of.get() != s) {
            ++it;
            continue;
        }
        edit_answer(it->second.fd, "error blit went before the files were closed\n");
        it = editing.erase(it);
    }
}

void edit_end() {
    if (!edit_path.empty()) ::unlink(edit_path.c_str());
}

// `blit-agent --edit FILE...` (or its link, blit-agent-...-edit FILE...):
// EDITOR in a terminal the agent started. With no agent to ask (a shell
// that outlived it), vi.
int edit_files(int argc, char** argv, int first) {
    const char* sock = std::getenv("BLIT_EDIT_SOCKET");
    const char* session = std::getenv("BLIT_EDIT_SESSION");
    auto fallback = [&] {
        std::vector<char*> args = {const_cast<char*>("vi")};
        for (int i = first; i < argc; ++i) args.push_back(argv[i]);
        args.push_back(nullptr);
        ::execvp("vi", args.data());
        std::fprintf(stderr, "blit-agent --edit: no blit to ask, and no vi\n");
        return 1;
    };
    if (!sock || !*sock || !session) return fallback();
    sockaddr_un a{};
    a.sun_family = AF_UNIX;
    if (std::strlen(sock) >= sizeof a.sun_path) return fallback();
    std::memcpy(a.sun_path, sock, std::strlen(sock) + 1);
    const int fd = ::socket(AF_UNIX, SOCK_STREAM, 0);
    if (fd < 0 || ::connect(fd, reinterpret_cast<sockaddr*>(&a), sizeof a) != 0) return fallback();
    std::string ask = std::string(session) + "\n";
    char cwd[PATH_MAX];
    const std::string here = ::getcwd(cwd, sizeof cwd) ? std::string(cwd) : std::string();
    for (int i = first; i < argc; ++i) {
        const std::string f = argv[i];
        if (f.empty() || f[0] == '+' || f[0] == '-') continue;  // (vi's +LINE, and options: not files)
        char real[PATH_MAX];
        std::string whole = f[0] == '/' ? f : here + "/" + f;
        if (::realpath(whole.c_str(), real)) whole = real;
        if (whole.find('\n') != std::string::npos) continue;
        ask += whole + "\n";
    }
    for (size_t done = 0; done < ask.size();) {
        const ssize_t k = ::write(fd, ask.data() + done, ask.size() - done);
        if (k <= 0) return 1;
        done += static_cast<size_t>(k);
    }
    ::shutdown(fd, SHUT_WR);
    std::string said;
    char buf[512];
    for (ssize_t k; (k = ::read(fd, buf, sizeof buf)) > 0;) said.append(buf, static_cast<size_t>(k));
    if (said.starts_with("done")) return 0;
    while (!said.empty() && said.back() == '\n') said.pop_back();
    std::fprintf(stderr, "blit: %s\n", said.starts_with("error ") ? said.c_str() + 6 : said.empty() ? "no answer" : said.c_str());
    return 1;
}


// ---------------------------------------------------------------- questions asked there (the askpass)

// What blit starts with kAskpass is given an askpass: GIT_ASKPASS,
// SSH_ASKPASS (with SSH_ASKPASS_REQUIRE=force, so that ssh asks through it
// whether there is a terminal or not) and SUDO_ASKPASS (sudo -A) are a link
// to this program, NAME-askpass, which asks the blit of its session in
// blit's own box: a server's password for git, a key's passphrase, whether
// to trust a host ssh has not seen. It asks on a socket of the agent's (as
// the editor does); a thread takes the question and hands it to the main
// loop, which sends it to the session's blit (kAsk) and gives the askpass
// what blit sends back (kAnswer). One whose program goes without waiting
// for the answer (ssh gave up, git was stopped) is heard as its end of the
// socket closing, and blit's box closes (kAskGone). gpg-agent's pinentry
// can be this program too: blit-pinentry, a link beside it that stays put
// when a newer agent comes, which asks the blit that said hello last.
std::string ask_path;     // (its socket: "" until something has needed it)
std::string ask_program;  // (the askpass: a link to this program, NAME-askpass)
int ask_fd = -1;
struct AskReq {
    int fd = -1;
    uint32_t session = 0;  // (0: the blit that said hello last, for a pinentry gpg-agent started)
    uint8_t flags = 0;
    std::string who, prompt;
};
std::mutex ask_mu;
std::vector<AskReq> ask_reqs;  // (ask_mu) come, not yet handed on
struct Asking {
    int fd = -1;
    std::weak_ptr<Session> session;
};
std::map<uint32_t, Asking> asking;  // (main loop) asked of a blit, waiting for its kAnswer
uint32_t next_ask = 1;

void wipe(std::string& s) {  // (an answer is not left lying in memory)
    volatile char* p = s.data();
    for (size_t i = 0; i < s.size(); ++i) p[i] = 0;
    s.clear();
}

void ask_reply(int fd, const std::string& line) {
    for (size_t done = 0; done < line.size();) {
        const ssize_t k = ::write(fd, line.data() + done, line.size() - done);
        if (k > 0) done += static_cast<size_t>(k);
        else if (k < 0 && errno == EINTR) continue;
        else break;
    }
    ::close(fd);
}

// What the askpass sends: four lines (its session's number, kAsk's flags,
// the program asking, the prompt's length) and the prompt. Its end stays
// open while it waits: closed, the program has gone.
bool ask_parse(const std::string& got, AskReq* out) {
    size_t at = 0;
    std::string_view lines[4];
    for (std::string_view& l : lines) {
        const size_t nl = got.find('\n', at);
        if (nl == std::string::npos) return false;
        l = std::string_view(got).substr(at, nl - at);
        at = nl + 1;
    }
    const size_t length = std::strtoul(std::string(lines[3]).c_str(), nullptr, 10);
    if (got.size() - at < length) return false;
    out->session = static_cast<uint32_t>(std::strtoul(std::string(lines[0]).c_str(), nullptr, 10));
    out->flags = static_cast<uint8_t>(std::strtoul(std::string(lines[1]).c_str(), nullptr, 10));
    out->who = lines[2];
    out->prompt = got.substr(at, length);
    return true;
}

bool ask_server() {
    if (ask_fd >= 0) return true;
    if (self_path.empty()) return false;
    std::string path;
    const int fd = listen_local("ask", &path);
    if (fd < 0) return false;
    // (SSH_ASKPASS and SUDO_ASKPASS are run as they are, without a shell:
    // a whole path, or there is no askpass.)
    ask_program = self_path + "-askpass";
    if (!link_beside(ask_program)) {
        ::close(fd);
        ::unlink(path.c_str());
        return false;
    }
    link_beside(self_path.substr(0, self_path.rfind('/')) + "/blit-pinentry");
    ask_fd = fd, ask_path = path;
    std::thread([fd] {
        for (;;) {
            const int c = ::accept(fd, nullptr, nullptr);
            if (c < 0) {
                if (errno == EINTR) continue;
                return;
            }
            ::fcntl(c, F_SETFD, FD_CLOEXEC);
            if (!peer_is_mine(c)) {
                ::close(c);
                continue;
            }
            timeval tv{5, 0};  // (what it asks comes at once: 5 s at most)
            ::setsockopt(c, SOL_SOCKET, SO_RCVTIMEO, &tv, sizeof tv);
            std::string got;
            AskReq req;
            char buf[4096];
            bool whole = false;
            for (ssize_t k; !(whole = ask_parse(got, &req)) && got.size() < (64u << 10) && (k = ::read(c, buf, sizeof buf)) > 0;)
                got.append(buf, static_cast<size_t>(k));
            if (!whole) {
                ask_reply(c, "error the question did not come whole\n");
                continue;
            }
            req.fd = c;
            {
                std::lock_guard lock(ask_mu);
                ask_reqs.push_back(std::move(req));
            }
            wake_loop();
        }
    }).detach();
    return true;
}

// (kSpawn, kSpawnPty with kAskpass) the askpass, asking this session's blit,
// where blit has not given one of its own.
void give_askpass(const Session& s, std::vector<std::string>& env) {
    if (!s.client || s.level < 7 || !ask_server()) return;
    auto given = [&](std::string_view name) { return std::ranges::any_of(env, [&](const std::string& e) { return e.starts_with(name); }); };
    for (const char* var : {"GIT_ASKPASS=", "SSH_ASKPASS=", "SUDO_ASKPASS="})
        if (!given(var)) env.push_back(var + ask_program);
    if (!given("SSH_ASKPASS_REQUIRE=")) env.emplace_back("SSH_ASKPASS_REQUIRE=force");
    env.push_back("BLIT_ASK_SOCKET=" + ask_path);
    env.push_back(std::format("BLIT_ASK_SESSION={}", s.serial));
}

// (Main loop) what the askpass asked, handed to its session's blit.
void ask_hand_on() {
    std::vector<AskReq> reqs;
    {
        std::lock_guard lock(ask_mu);
        reqs.swap(ask_reqs);
    }
    for (AskReq& a : reqs) {
        std::shared_ptr<Session> s;
        for (const std::shared_ptr<Session>& x : sessions) {
            if (!x->client || x->level < 7) continue;
            if (a.session ? x->serial == a.session : !s || x->hello > s->hello) s = x;
        }
        if (!s) {
            ask_reply(a.fd, "error no blit is attached to ask\n");
            continue;
        }
        const uint32_t id = next_ask++;
        Writer w;
        w.u32(id).str(a.prompt).str(a.who).u8(a.flags);
        asking[id] = {a.fd, s};
        send_frame(*s->client, kAsk, 0, w.b);
    }
}

// (Main loop) blit's answer, to the askpass waiting for it.
void ask_answered(const Session& s, uint32_t id, uint8_t how, std::string text) {
    const auto it = asking.find(id);
    if (it != asking.end() && it->second.session.lock().get() == &s) {
        std::string line = how == kAnswered ? "answer\n" + text : how == kTimedOut ? std::string("error no answer was typed in time\n") : std::string("cancel\n");
        ask_reply(it->second.fd, line);
        wipe(line);
        asking.erase(it);
    }
    wipe(text);
}

// (Main loop) an askpass that went before it was answered: its blit's box closes.
void ask_gone(uint32_t id) {
    const auto it = asking.find(id);
    if (it == asking.end()) return;
    ::close(it->second.fd);
    if (const std::shared_ptr<Session> s = it->second.session.lock(); s && s->client) {
        Writer w;
        w.u32(id);
        send_frame(*s->client, kAskGone, 0, w.b);
    }
    asking.erase(it);
}

// (Main loop) a session's blit gone: what it was asked is answered, why not.
void ask_lost(const Session* s) {
    for (auto it = asking.begin(); it != asking.end();) {
        const std::shared_ptr<Session> of = it->second.session.lock();
        if (of && of.get() != s) {
            ++it;
            continue;
        }
        ask_reply(it->second.fd, "error blit went before it was answered\n");
        it = asking.erase(it);
    }
}

void ask_end() {
    if (!ask_path.empty()) ::unlink(ask_path.c_str());
}

// The program asking (the askpass's parent: git, ssh, sudo, gpg-agent), for blit to say.
std::string parent_name() {
#if defined(__linux__)
    std::string name;
    if (FILE* f = std::fopen(std::format("/proc/{}/comm", ::getppid()).c_str(), "r")) {
        char buf[64] = {};
        name.assign(buf, std::fread(buf, 1, sizeof buf - 1, f));
        std::fclose(f);
    }
    while (!name.empty() && (name.back() == '\n' || name.back() == ' ')) name.pop_back();
    return name;
#elif defined(__APPLE__)
    char buf[256] = {};
    return ::proc_name(::getppid(), buf, sizeof buf) > 0 ? std::string(buf) : std::string();
#else
    return {};
#endif
}

// A question asked of blit, as the askpass and the pinentry ask: of the
// session named by the environment their program was given, or (a
// pinentry gpg-agent started, which has none of it) on the agent's newest
// socket, of the blit that said hello there last. True with the answer; false
// with why, or none if the person cancelled.
bool ask_blit(const std::string& prompt, uint8_t flags, std::string* answer, std::string* why) {
    const char* sock = std::getenv("BLIT_ASK_SOCKET");
    const char* session = std::getenv("BLIT_ASK_SESSION");
    int fd = sock && *sock && std::strlen(sock) < sizeof(sockaddr_un{}.sun_path) ? connect_to(sock) : -1;
    if (fd < 0) {
        session = nullptr;
        std::vector<std::pair<int64_t, std::string>> found;  // (newest first)
        const std::string dir = socket_dir();
        if (DIR* d = dir.empty() ? nullptr : ::opendir(dir.c_str())) {
            while (const dirent* e = ::readdir(d)) {
                const std::string path = dir + "/" + e->d_name;
                struct stat st{};
                if (std::string_view(e->d_name).starts_with("ask-") && ::stat(path.c_str(), &st) == 0 && S_ISSOCK(st.st_mode))
                    found.emplace_back(-mtime_ns(st), path);
            }
            ::closedir(d);
        }
        std::ranges::sort(found);
        for (const auto& [t, path] : found)
            if (path.size() < sizeof(sockaddr_un{}.sun_path) && (fd = connect_to(path)) >= 0) break;
    }
    if (fd < 0) return *why = "no blit to ask", false;
    std::string ask = std::format("{}\n{}\n{}\n{}\n", session ? session : "0", flags, parent_name(), prompt.size()) + prompt;
    for (size_t done = 0; done < ask.size();) {
        const ssize_t k = ::write(fd, ask.data() + done, ask.size() - done);
        if (k > 0) done += static_cast<size_t>(k);
        else if (k < 0 && errno == EINTR) continue;
        else return ::close(fd), *why = "the agent went", false;
    }
    std::string said;
    char buf[512];
    for (ssize_t k; (k = ::read(fd, buf, sizeof buf)) != 0;) {
        if (k > 0) said.append(buf, static_cast<size_t>(k));
        else if (errno != EINTR) break;
    }
    ::close(fd);
    const bool ok = said.starts_with("answer\n");
    if (ok) answer->assign(said, 7);
    else if (said.starts_with("error ")) why->assign(said, 6, said.find('\n') - 6);
    else if (!said.starts_with("cancel")) *why = "no answer";
    wipe(said);
    return ok;
}

// `blit-agent --askpass PROMPT` (or its link, blit-agent-...-askpass
// PROMPT): GIT_ASKPASS, SSH_ASKPASS, SUDO_ASKPASS. The answer on its output,
// as they want it; nothing (and failing) when the person cancels.
int askpass(const char* prompt) {
    const char* kind = std::getenv("SSH_ASKPASS_PROMPT");  // (ssh's: "confirm", a yes or no; "none", only telling)
    if (kind && std::string_view(kind) == "none") return 0;  // (touch the security key: nothing to answer)
    const std::string p = prompt ? prompt : "";
    std::string lower = p;
    for (char& ch : lower) ch = static_cast<char>(std::tolower(static_cast<unsigned char>(ch)));
    // (Hidden as it is typed but for a yes or no, and a name.)
    const bool confirm = kind && std::string_view(kind) == "confirm";
    const bool plain = confirm || lower.find("yes/no") != std::string::npos || lower.starts_with("username");
    std::string answer, why;
    if (!ask_blit(p, static_cast<uint8_t>((plain ? 0 : kAskSecret) | (confirm ? kAskConfirm : 0)), &answer, &why)) {
        if (!why.empty()) std::fprintf(stderr, "blit: %s\n", why.c_str());
        return 1;
    }
    answer += '\n';
    const bool ok = std::fwrite(answer.data(), 1, answer.size(), stdout) == answer.size() && std::fflush(stdout) == 0;
    wipe(answer);
    return ok ? 0 : 1;
}

// `blit-agent --pinentry` (or blit-pinentry, its link beside it): gpg-agent's
// pinentry (pinentry-program in ~/.gnupg/gpg-agent.conf), as much of its
// protocol (Assuan's lines) as gpg-agent asks a passphrase with: what it is
// for (SETDESC, SETPROMPT, SETERROR), then GETPIN, asked of blit as the
// askpass asks; and CONFIRM, a yes or no. The rest is said OK to.
int pinentry() {
    auto say = [](const std::string& s) {
        std::fwrite(s.data(), 1, s.size(), stdout);
        std::fflush(stdout);
    };
    auto unescape = [](std::string_view s) {  // (%XX, as Assuan sends what may not be in a line)
        std::string out;
        for (size_t i = 0; i < s.size(); ++i) {
            if (s[i] == '%' && i + 2 < s.size() && std::isxdigit(static_cast<unsigned char>(s[i + 1])) && std::isxdigit(static_cast<unsigned char>(s[i + 2]))) {
                out += static_cast<char>(std::strtoul(std::string(s.substr(i + 1, 2)).c_str(), nullptr, 16));
                i += 2;
            } else {
                out += s[i];
            }
        }
        for (char& ch : out)
            if (ch == '\n' || ch == '\r') ch = ' ';
        return out;
    };
    constexpr const char* kCancelled = "ERR 83886179 Operation cancelled <Pinentry>\n";  // (GPG_ERR_CANCELED, from a pinentry)
    std::string desc, prompt = "Passphrase:", error;
    say("OK blit's pinentry\n");
    std::string line;
    for (int ch; (ch = std::getchar()) != EOF;) {
        if (ch != '\n') {
            line += static_cast<char>(ch);
            continue;
        }
        const size_t sp = line.find(' ');
        const std::string cmd = line.substr(0, sp);
        const std::string arg = sp == std::string::npos ? std::string() : unescape(std::string_view(line).substr(sp + 1));
        line.clear();
        if (cmd == "SETDESC") desc = arg, say("OK\n");
        else if (cmd == "SETPROMPT") prompt = arg, say("OK\n");
        else if (cmd == "SETERROR") error = arg, say("OK\n");
        else if (cmd == "GETPIN" || cmd == "CONFIRM") {
            std::string text = error.empty() ? std::string() : error + " ";
            text += desc.empty() ? prompt : desc + " " + prompt;
            std::string answer, why;
            const bool pin = cmd == "GETPIN";
            if (!ask_blit(text, pin ? kAskSecret : kAskConfirm, &answer, &why)) {
                say(kCancelled);
            } else if (pin) {
                std::string d = "D ";
                for (const char c : answer) d += c == '%' ? std::string("%25") : c == '\n' ? std::string("%0A") : c == '\r' ? std::string("%0D") : std::string(1, c);
                d += "\nOK\n";
                say(d);
                wipe(d);
            } else {
                say("OK\n");
            }
            wipe(answer);
            error.clear();
        } else if (cmd == "GETINFO") {
            say(arg == "pid" ? std::format("D {}\nOK\n", ::getpid()) : arg == "flavor" ? std::string("D blit\nOK\n") : arg == "version" ? std::string("D 1.0\nOK\n") : std::string("OK\n"));
        } else if (cmd == "BYE") {
            say("OK closing connection\n");
            return 0;
        } else {
            say("OK\n");  // (OPTION, SETTITLE, SETKEYINFO, SETOK, SETCANCEL, MESSAGE, RESET...)
        }
    }
    return 0;
}

// ---------------------------------------------------------------- folders watched (kWatch)

// What changes in a folder is told this long after the first of it, with
// what else changed meanwhile (a build writes many files at once).
constexpr auto kWatchGather = std::chrono::milliseconds(100);

// Folders and files looked at every kPollEvery rather than watched (on a
// network or FUSE file system: inotify there hears only this machine's
// changes, not a compute node's or another login node's), by a thread of
// their own, which wakes the main loop with what changed; and those to be
// said to be polled (kChangedPolled), once.
constexpr auto kPollEvery = std::chrono::seconds(2);
struct Polled {
    std::mutex mu;
    std::condition_variable cv;
    std::map<std::string, std::pair<uint64_t, bool>> items;  // (path: its signature as last seen, a file's)
    std::set<std::string> heard, newly;
    bool stop = false;
};

#if defined(__linux__)
// A file system whose changes inotify does not hear when another machine
// makes them (as watch.cpp has them, by statfs's f_type).
bool network_fs(const std::string& path) {
    struct statfs s;
    if (::statfs(path.c_str(), &s) != 0) return false;
    switch (static_cast<unsigned>(s.f_type)) {
        case 0x6969u:      // NFS
        case 0x517Bu:      // SMB
        case 0xFF534D42u:  // CIFS
        case 0xFE534D42u:  // SMB2
        case 0x65735546u:  // FUSE: sshfs and the like
        case 0x01021997u:  // 9p
        case 0x6B414653u:  // AFS
        case 0x564Cu:      // NCP
        case 0x73757245u:  // Coda
        case 0x47504653u:  // GPFS
        case 0x00C36400u:  // Ceph
        case 0x0BD00BD0u:  // Lustre
        case 0x786F4256u:  // VirtualBox's shared folders
            return true;
        default:
            return false;
    }
}

// What a folder holds, as one number: each entry's name, kind, size and
// time (a file in it written changes it); a file's own; 0 for none there.
uint64_t signature(const std::string& path, bool file) {
    uint64_t h = 0xcbf29ce484222325ull;
    auto mix = [&](const void* p, size_t n) {
        for (size_t i = 0; i < n; ++i) h = (h ^ static_cast<const unsigned char*>(p)[i]) * 0x100000001b3ull;
    };
    auto stamp = [&](const struct stat& st) {
        mix(&st.st_mtim, sizeof st.st_mtim);
        mix(&st.st_size, sizeof st.st_size);
        mix(&st.st_mode, sizeof st.st_mode);
        mix(&st.st_ino, sizeof st.st_ino);
    };
    struct stat st;
    if (file) {
        if (::stat(path.c_str(), &st) != 0) return 0;
        stamp(st);
        return h | 1;
    }
    DIR* d = ::opendir(path.c_str());
    if (!d) return 0;
    std::vector<std::string> names;
    while (const dirent* e = ::readdir(d))
        if (std::strcmp(e->d_name, ".") != 0 && std::strcmp(e->d_name, "..") != 0) names.emplace_back(e->d_name);
    ::closedir(d);
    std::ranges::sort(names);
    for (const std::string& n : names) {
        mix(n.data(), n.size() + 1);
        if (::lstat((path + "/" + n).c_str(), &st) == 0) stamp(st);
    }
    return h | 1;
}

std::string parent_of(const std::string& p) {
    const size_t slash = p.rfind('/');
    return slash == std::string::npos || slash == 0 ? "/" : p.substr(0, slash);
}

// One more folder or file polled (its thread started with the first).
void poll_add(Client::Watching& w, const std::string& path, bool file) {
    if (!w.polled) {
        w.polled = std::make_shared<Polled>();
        std::thread([p = w.polled] {
            std::unique_lock lock(p->mu);
            while (!p->stop) {
                p->cv.wait_for(lock, kPollEvery, [&] { return p->stop; });
                if (p->stop) break;
                std::vector<std::pair<std::string, bool>> todo;
                for (const auto& [where, it] : p->items) todo.emplace_back(where, it.second);
                lock.unlock();
                std::vector<uint64_t> now;
                for (const auto& [where, f] : todo) now.push_back(signature(where, f));
                lock.lock();
                bool any = false;
                for (size_t i = 0; i < todo.size(); ++i) {
                    const auto it = p->items.find(todo[i].first);
                    if (it == p->items.end() || it->second.first == now[i]) continue;
                    it->second.first = now[i];
                    p->heard.insert(it->second.second ? parent_of(it->first) : it->first);
                    any = true;
                }
                if (any) wake_loop();
            }
        }).detach();
    }
    const uint64_t sig = signature(path, file);  // (the first look)
    std::lock_guard lock(w.polled->mu);
    if (w.polled->items.emplace(path, std::make_pair(sig, file)).second) w.polled->newly.insert(file ? parent_of(path) : path);
}
#endif

void watch_end(Client::Watching& w) {
    if (w.fd >= 0) ::close(w.fd);
    w.fd = -1;
    w.wds.clear();
    if (w.polled) {
        {
            std::lock_guard lock(w.polled->mu);
            w.polled->stop = true;
        }
        w.polled->cv.notify_all();
        w.polled.reset();
    }
}

// It cannot watch (no inotify here, or too many folders): told so, and
// what was heard let go of: blit looks itself from now on.
void watch_lost(Client::Watching& w) {
    watch_end(w);
    w.heard.clear();
    w.all = false;
    w.lost = true;
    w.since = Clock::now() - kWatchGather;
}

[[maybe_unused]] void watch_heard(Client::Watching& w, const std::string& dir) {
    if (w.heard.empty() && !w.all) w.since = Clock::now();
    if (w.heard.size() < 4096) w.heard.insert(dir);
    else w.all = true;
}

void watch_op(Client& cl, uint32_t watch, uint8_t what, const std::string& path) {
    Client::Watching& w = cl.watches[watch];
    if (what == kWatchStop) {
        watch_end(w);
        cl.watches.erase(watch);
        return;
    }
    if (w.lost) return;
#if defined(__linux__)
    if (what == kWatchRoot) {
        watch_end(w);
        w.heard.clear();
        w.all = false;
        w.fd = ::inotify_init1(IN_NONBLOCK | IN_CLOEXEC);
        if (w.fd < 0) return watch_lost(w);
    }
    if (w.fd < 0) return;
    for (const auto& [wd, it] : w.wds)
        if (it.first == path) return;  // (watched already)
    const bool file = what == kWatchFile;
    if (network_fs(path)) return poll_add(w, path, file);  // (inotify would hear only this machine's changes there)
    const uint32_t mask = file ? IN_MODIFY | IN_CLOSE_WRITE | IN_ATTRIB | IN_DELETE_SELF | IN_MOVE_SELF
                               : IN_CREATE | IN_DELETE | IN_MOVED_FROM | IN_MOVED_TO | IN_CLOSE_WRITE | IN_ATTRIB | IN_DELETE_SELF | IN_MOVE_SELF | IN_ONLYDIR;
    const int wd = ::inotify_add_watch(w.fd, path.c_str(), mask);
    if (wd >= 0) w.wds[wd] = {path, file};
    else if (errno == ENOSPC) watch_lost(w);  // (the system's most watches for this user: fs.inotify.max_user_watches)
#else
    (void)path;
    watch_lost(w);
#endif
}

// What inotify has heard for a watch.
void watch_read([[maybe_unused]] Client::Watching& w) {
#if defined(__linux__)
    alignas(inotify_event) char buf[16384];
    for (;;) {
        const ssize_t got = ::read(w.fd, buf, sizeof buf);
        if (got <= 0) break;
        for (char* p = buf; p < buf + got;) {
            const auto* e = reinterpret_cast<const inotify_event*>(p);
            p += sizeof(inotify_event) + e->len;
            if (e->mask & IN_Q_OVERFLOW) {
                if (!w.all && w.heard.empty()) w.since = Clock::now();
                w.all = true;
                continue;
            }
            const auto it = w.wds.find(e->wd);
            if (it == w.wds.end()) continue;
            const auto [path, file] = it->second;
            if (file) {
                const size_t slash = path.rfind('/');
                watch_heard(w, slash == 0 ? "/" : path.substr(0, slash));
            } else {
                watch_heard(w, path);
                if (e->mask & (IN_DELETE_SELF | IN_MOVE_SELF)) {  // (the folder itself gone: the one it was in too)
                    const size_t slash = path.rfind('/');
                    if (slash != std::string::npos) watch_heard(w, slash == 0 ? "/" : path.substr(0, slash));
                }
            }
            if (e->mask & IN_IGNORED) w.wds.erase(e->wd);
        }
    }
#endif
}

// What has been heard, told once it has gathered.
void watch_tell(Client& cl) {
    const Clock::time_point now = Clock::now();
    for (auto& [id, w] : cl.watches) {
        if (w.polled) {  // (what the polling found, as though inotify had heard it; and what is polled, said once)
            std::set<std::string> heard, newly;
            {
                std::lock_guard lock(w.polled->mu);
                heard.swap(w.polled->heard);
                newly.swap(w.polled->newly);
            }
            for (const std::string& d : heard) watch_heard(w, d);
            if (!newly.empty() && cl.level.load() >= 8) {
                Writer m;
                m.u32(id).u8(kChangedPolled).u32(static_cast<uint32_t>(newly.size()));
                for (const std::string& d : newly) m.str(d);
                send_frame(cl, kChanged, 0, m.b);
            }
        }
        if (w.heard.empty() && !w.all && !(w.lost && w.since != Clock::time_point{})) continue;
        if (now - w.since < kWatchGather) continue;
        Writer m;
        m.u32(id).u8(static_cast<uint8_t>((w.lost ? kChangedLost : 0) | (w.all ? kChangedAll : 0))).u32(static_cast<uint32_t>(w.heard.size()));
        for (const std::string& d : w.heard) m.str(d);
        send_frame(cl, kChanged, 0, m.b);
        w.heard.clear();
        w.all = false;
        w.since = {};
    }
}

#if defined(BLIT_AGENT_FUZZ)
// (fuzz/agent.cpp's) The requests that name no file and start no program or
// thread, which alone the fuzzer has handled: the rest would do what they
// ask, on the machine it runs on.
bool fuzz_safe(uint8_t op) {
    switch (op) {
        case kHello: case kProxyEnv: case kPing: case kCancel: case kEdited: case kAnswer: case kStdin: case kKill: case kResize:
        case kFlow: case kBusy: case kResume: return true;
        default: return false;
    }
}
#endif

void handle(const std::shared_ptr<Client>& cl, uint8_t op, uint32_t id, std::string_view body) {
#if defined(BLIT_AGENT_FUZZ)
    if (!fuzz_safe(op)) return;
#endif
    Reader r(body.data(), body.size());
    Writer w;
    if (op == kProxyEnv) {
        cl->env.resize(r.count(4));
        for (std::string& e : cl->env) e = r.str();
        return;
    }
    if (op == kHello) {
        r.u32();
        const uint32_t level = r.n >= 4 ? r.u32() : 0;  // (an older blit says only the version)
        std::string name;
        if (r.n > 0) {
            name = r.str();
            const uint32_t idle = r.u32(), keep = r.u32();
            if (r.ok && idle) idle_for = std::chrono::seconds(idle);
            if (r.ok && keep) keep_for = std::chrono::seconds(keep);
        }
        if (!listening) name.clear();  // (the agent of one connection keeps nothing)
        if (cl->session && cl->session->client == cl) detach(*cl->session);
        std::shared_ptr<Session> s = session_named(name);
        if (s->client && s->client != cl) {  // (the connection it came on before, not yet seen to have gone)
            close_client(*s->client);
            s->client->session.reset();
            detach(*s);
        }
        static uint64_t hellos = 0;
        s->client = cl;
        s->level = level;
        s->hello = ++hellos;
        cl->level = level;
        s->env = cl->env;
        cl->session = s;
        quick = false;
        struct utsname u;
        const std::string sys = ::uname(&u) == 0 ? std::format("{} {}", u.sysname, u.machine) : "unknown";
        w.str(std::string(kAgentVersion)).str(home()).str(sys).u32(static_cast<uint32_t>(::getpid())).u8(!name.empty());
        return reply(*cl, id, w);
    }
    if (!cl->session) {  // (asked for something before hello: a session of its own, that does not last)
        cl->session = session_named("");
        cl->session->client = cl;
    }
    Session& s = *cl->session;
    // (File work that may wait on its file system: on the pool's threads,
    // answered from there. `job` fills the answer.)
    auto pooled = [&](auto job) {
        in_pool([cl, id, job = std::move(job)] {
            Writer out;
            job(out);
            reply(*cl, id, out, true);
        });
    };
    switch (op) {
        case kPing:
            return reply(*cl, id, w);  // (on the loop, touching no file system: the link's round trip alone)
        case kCancel: {
            const uint32_t which = r.u32();
            std::lock_guard lock(cl->search_mu);
            if (const auto it = cl->cancels.find(which); it != cl->cancels.end()) it->second->store(true);
            cl->search_cv.notify_all();
            return;
        }
        case kStat: {
            std::string path = r.str();
            auto look = [path](Writer& out) {
                struct stat st;
                if (::stat(path.c_str(), &st) != 0) out.u8(0).u64(0).i64(0).u32(0);
                else out.u8(S_ISREG(st.st_mode) ? 1 : S_ISDIR(st.st_mode) ? 2 : 3).u64(static_cast<uint64_t>(st.st_size)).i64(mtime_ns(st)).u32(st.st_mode);
            };
            if (path != "/") return pooled(std::move(look));
            look(w);  // (an older blit's ping: "/" looked at on the loop, as it always was)
            return reply(*cl, id, w);
        }
        case kRead: {
            std::string path = r.str();
            const uint64_t most = r.u64();
            return on_its_own([cl, id, path = std::move(path), most] {
                std::string data;
                int64_t m = 0;
                const uint8_t status = read_file(path, most, &data, &m);
                Writer out;
                out.u8(status).str(data).i64(m);
                reply(*cl, id, out, true);
            });
        }
        case kReadAt: {
            std::string path = r.str();
            const uint64_t offset = r.u64(), length = std::min(r.u64(), kReadAtMost);
            return on_its_own([cl, id, path = std::move(path), offset, length] {
                std::string data;
                uint64_t size = 0;
                int64_t m = 0;
                const uint8_t status = read_part(path, offset, length, &data, &size, &m);
                Writer out;
                out.u8(status).u64(size).i64(m).str(data);
                reply(*cl, id, out, true);
            });
        }
        case kEdited: {
            const uint32_t number = r.u32();
            if (const auto it = editing.find(number); it != editing.end()) {
                edit_answer(it->second.fd, "done\n");
                editing.erase(it);
            }
            return;
        }
        case kAnswer: {
            const uint32_t number = r.u32();
            const uint8_t how = r.u8();
            return ask_answered(s, number, how, r.str());
        }
        case kWave: {
            const uint8_t what = r.u8();
            if (what == kWaveOpen || what == kWaveLanes || what == kWaveClose) {
                std::string rest(r.p, r.n);
                return on_its_own([cl, id, what, rest = std::move(rest)] {
                    Reader rr(rest.data(), rest.size());
                    Writer out;
                    wave_op(cl, what, rr, out);
                    if (what != kWaveClose) reply(*cl, id, out, true);
                });
            }
            std::string path = r.str();
            if (what == kWaveDone) return wave_done(path);
            const uint64_t most = r.u64();
            return on_its_own([cl, id, path = std::move(path), most] {
                Writer out;
                wave_read(path, most, out);
                reply(*cl, id, out, true);
            });
        }
        case kTable: {
            const uint8_t what = r.u8();
            std::string rest(r.p, r.n);  // (what goes with it, for the thread of its own)
            return on_its_own([cl, id, what, rest = std::move(rest)] {
                Reader rr(rest.data(), rest.size());
                Writer out;
                table_op(cl, what, rr, out);
                reply(*cl, id, out, true);
            });
        }
        case kSample: {
            const uint32_t most = std::min<uint32_t>(r.u32(), 1000);
            return on_its_own([cl, id, most] {
                blit::MachineSample m;
                std::string why;
                const bool ok = blit::machine_sample(most, &m, &why);
                Writer out;
                out.u8(ok).str(why).str(ok ? blit::machine_sample_encode(m) : std::string());
                reply(*cl, id, out);
            });
        }
        case kQuery: {
            std::string path = r.str(), sql = r.str();
            const uint64_t most = r.u64();
            return on_its_own([cl, id, path = std::move(path), sql = std::move(sql), most] {
                Writer out;
                run_query(path, sql, most, out);
                reply(*cl, id, out, true);
            });
        }
        case kWrite: {
            // (Files are written in the order asked, on the client's own
            // writing thread: a large save to a slow disk holds up nothing else.)
            std::string path = r.str(), data = r.str();
            if (!cl->writes) cl->writes = std::make_shared<Writes>();
            in_order(cl->writes, [cl, id, path = std::move(path), data = std::move(data)] {
                std::string err;
                int64_t m = 0;
                const bool ok = write_file(path, data, &err, &m);
                Writer out;
                out.u8(ok).str(err).i64(m);
                reply(*cl, id, out);
            });
            return;
        }
        case kWritePart: {
            const uint32_t number = r.u32();
            const uint8_t part = r.u8();
            std::string path = r.str();
            const uint32_t k = r.u32();
            std::string data(r.p, std::min<size_t>(k, r.n));
            if (!cl->writes) cl->writes = std::make_shared<Writes>();
            in_order(cl->writes, [cl, q = cl->writes, id, number, part, path = std::move(path), data = std::move(data)]() mutable {
                Writing& f = q->open[number];
                if (part & kFirst) f.begin(std::move(path));
                f.add(data);
                if (!(part & kLast)) return;
                std::string err;
                int64_t m = 0;
                const bool ok = f.finish(&err, &m);
                q->open.erase(number);
                Writer out;
                out.u8(ok).str(err).i64(m);
                reply(*cl, id, out);
            });
            return;
        }
        case kList: {
            return pooled([path = r.str()](Writer& out) {
                DIR* d = ::opendir(path.c_str());
                if (!d) {
                    out.u8(0).u32(0);
                    return;
                }
                std::vector<std::pair<std::string, uint8_t>> items;
                while (const dirent* e = ::readdir(d)) {
                    const std::string_view name = e->d_name;
                    if (name == "." || name == "..") continue;
                    uint8_t kind = e->d_type == DT_DIR ? 2 : e->d_type == DT_REG ? 1 : 0;
                    if (e->d_type == DT_UNKNOWN || e->d_type == DT_LNK) {
                        struct stat st;
                        if (::stat(std::format("{}/{}", path, name).c_str(), &st) == 0) kind = S_ISDIR(st.st_mode) ? 2 : S_ISREG(st.st_mode) ? 1 : 0;
                    }
                    if (kind) items.emplace_back(name, kind);
                }
                ::closedir(d);
                out.u8(1).u32(static_cast<uint32_t>(items.size()));
                for (const auto& [name, kind] : items) out.str(name).u8(kind);
            });
        }
        case kMkdir: {
            std::string path = r.str();
            const bool parents = r.u8() != 0;
            return pooled([path = std::move(path), parents](Writer& out) {
                std::string err;
                const bool ok = make_dirs(path, parents, &err);
                out.u8(ok).str(err);
            });
        }
        case kCreate: {
            return pooled([path = r.str()](Writer& out) {
                const int fd = ::open(path.c_str(), O_WRONLY | O_CREAT | O_EXCL | O_CLOEXEC, 0644);
                if (fd >= 0) ::close(fd);
                out.u8(fd >= 0).str(fd >= 0 ? std::string() : std::format("cannot make {}: {}", path, std::strerror(errno)));
            });
        }
        case kRename: {
            std::string from = r.str(), to = r.str();
            return pooled([from = std::move(from), to = std::move(to)](Writer& out) {
                const bool ok = ::rename(from.c_str(), to.c_str()) == 0;
                out.u8(ok).str(ok ? std::string() : std::format("cannot rename {}: {}", from, std::strerror(errno)));
            });
        }
        case kTrash: {
            return pooled([path = r.str()](Writer& out) {
                std::string err;
                const bool ok = trash(path, &err);
                out.u8(ok).str(err);
            });
        }
        case kRealpath: {
            return pooled([path = r.str()](Writer& out) {
                char real[PATH_MAX];
                const bool ok = ::realpath(path.c_str(), real) != nullptr;
                out.u8(ok).str(ok ? std::string(real) : path);
            });
        }
        case kWatch: {
            const uint32_t watch = r.u32();
            const uint8_t what = r.u8();
            const std::string path = r.str();
            if (r.ok) watch_op(*cl, watch, what, path);
            return;
        }
        case kSnapshot: {
            std::string root = r.str();
            const bool deep = r.u8() != 0;
            const uint32_t most = r.u32();
            std::vector<std::string> skip(std::min<uint32_t>(r.u32(), 256));
            for (std::string& k : skip) k = r.str();
            return pooled([root = std::move(root), deep, most, skip = std::move(skip)](Writer& out) {
                // (Each folder's entries, from the root down while deep: as filewatch.cpp's own seed does.)
                Writer folders;
                uint32_t count = 0;
                size_t seen = 0;
                std::vector<std::string> todo{root};
                bool any = false;
                while (!todo.empty() && seen < most) {
                    const std::string dir = std::move(todo.back());
                    todo.pop_back();
                    DIR* d = ::opendir(dir.c_str());
                    if (!d) continue;
                    any = true;
                    Writer entries;
                    uint32_t n = 0;
                    while (const dirent* e = ::readdir(d)) {
                        const std::string name = e->d_name;
                        if (name == "." || name == "..") continue;
                        struct stat st{};
                        if (::lstat((dir + "/" + name).c_str(), &st) != 0) continue;
                        const bool folder = S_ISDIR(st.st_mode);
                        entries.str(name).u8(folder).i64(mtime_ns(st)).i64(static_cast<int64_t>(st.st_size));
                        ++n;
                        if (deep && folder && name != ".git" && std::ranges::find(skip, name) == skip.end()) todo.push_back(dir + "/" + name);
                    }
                    ::closedir(d);
                    seen += n;
                    folders.str(dir).u32(n);
                    folders.b += entries.b;
                    ++count;
                }
                out.u8(any).u32(count);
                out.b += folders.b;
            });
        }
        case kWhich: {
            std::string program = r.str();
            const char* path = s.var("PATH");
            return pooled([program = std::move(program), path = path ? std::optional<std::string>(path) : std::nullopt](Writer& out) {
                out.str(which(program, path ? path->c_str() : nullptr));  // (a stat in each folder of the PATH: one may be slow)
            });
        }
        case kWalk: {
            std::string root = r.str();
            blit::FinderOptions o;
            o.gitignore = r.u8() != 0;
            o.hidden = r.u8() != 0;
            o.max_files = r.u32();
            o.ignore.resize(r.count(4));
            for (std::string& rule : o.ignore) rule = r.str();
            return on_its_own([cl, id, root = std::move(root), o = std::move(o), stop = search_ask(*cl, id)] {
                search_priority();
                const bool began = search_begin(*cl, *stop);
                std::shared_ptr<const blit::FileIndex> ix = blit::Finder::walk(root, o);
                search_end(*cl, id, began);
                uint32_t number;
                {
                    std::lock_guard lock(walks_mu);
                    number = next_walk++;
                    walks[number] = ix;
                    while (walks.size() > 4) walks.erase(walks.begin());
                }
                Writer out;
                out.u32(number).u8(ix->truncated).u32(static_cast<uint32_t>(ix->size()));
                for (size_t i = 0; i < ix->size(); ++i) {
                    const std::string_view p = ix->path(i);
                    out.str(p.data(), p.size());
                }
                reply(*cl, id, out, true);
            });
        }
        case kGrep: {
            const uint32_t number = r.u32();
            std::vector<uint32_t> only(r.count(4));
            for (uint32_t& f : only) f = r.u32();
            const std::string typed = r.str();
            const uint64_t most_bytes = r.u64();
            const uint32_t most_lines = r.u32();
            std::shared_ptr<const blit::FileIndex> ix;
            {
                std::lock_guard lock(walks_mu);
                if (auto it = walks.find(number); it != walks.end()) ix = it->second;
            }
            return on_its_own([cl, id, ix, only = std::move(only), typed, most_bytes, most_lines, stop = search_ask(*cl, id)] {
                search_priority();
                const bool began = search_begin(*cl, *stop);
                const std::vector<blit::FuzzyTerm> terms = blit::fuzzy_terms(typed);
                std::vector<blit::FindHit> hits;
                std::vector<uint32_t> hit_files;
                std::atomic<bool> full{false};
                if (began && ix && !terms.empty()) {
                    // Several threads, each taking the next file (as the finder does).
                    const size_t count = only.empty() ? ix->size() : only.size();
                    std::atomic<size_t> next{0};
                    std::mutex m;
                    auto work = [&] {
                        std::string text;
                        std::vector<blit::FindHit> found;
                        search_priority();
                        for (size_t k; !full.load() && !stop->load() && (k = next.fetch_add(1)) < count;) {  // (a search no longer wanted stops between files)
                            const uint32_t file = only.empty() ? static_cast<uint32_t>(k) : only[k];
                            if (file >= ix->size()) continue;
                            int64_t mt = 0;
                            if (read_file(std::format("{}/{}", ix->root, ix->path(file)), most_bytes, &text, &mt, true) != 0 || text.empty()) continue;
                            found.clear();
                            if (!blit::Finder::grep(text, terms, file, most_lines, &found) || found.empty()) continue;
                            std::lock_guard lock(m);
                            hit_files.push_back(file);
                            for (blit::FindHit& h : found) hits.push_back(std::move(h));
                            if (hits.size() >= most_lines) full.store(true);
                        }
                    };
                    {
                        // (Half the machine's threads, at most 8: a login node is shared.)
                        std::vector<std::jthread> helpers;
                        const unsigned threads = std::clamp(std::thread::hardware_concurrency() / 2, 1u, 8u);
                        for (unsigned t = 1; t < threads; ++t) helpers.emplace_back(work);
                        work();
                    }
                }
                search_end(*cl, id, began);
                std::ranges::sort(hits, [](const blit::FindHit& a, const blit::FindHit& b) { return a.file != b.file ? a.file < b.file : a.line < b.line; });
                if (hits.size() > most_lines) hits.resize(most_lines);
                std::ranges::sort(hit_files);
                Writer out;
                out.u8(full.load()).u32(static_cast<uint32_t>(hits.size()));
                for (const blit::FindHit& h : hits) out.u32(h.file).u32(h.line).u32(h.col).str(h.text);
                out.u32(static_cast<uint32_t>(hit_files.size()));
                for (const uint32_t f : hit_files) out.u32(f);
                reply(*cl, id, out, true);
            });
        }
        case kSpawn: {
            const uint32_t proc = r.u32();
            const std::string cwd = r.str();
            std::vector<std::string> argv(r.count(4));
            for (std::string& a : argv) a = r.str();
            std::vector<std::string> env(r.count(4));
            for (std::string& e : env) e = r.str();
            const uint8_t flags = r.n > 0 ? r.u8() : 0;  // (none from a blit before them)
            std::string done = r.n > 0 ? r.str() : std::string();
            if (flags & kAskpass) give_askpass(s, env);
            std::string err = argv.empty() ? "nothing to run" : "";
            const bool ok = !argv.empty() && spawn(s, proc, cwd, std::move(argv), env, (flags & kQuiet) != 0, &err);
            if (ok) {
                Child& c = s.children[proc];
                c.keep = (flags & kKeep) != 0, c.work = (flags & kWork) != 0;
                c.done = std::move(done);
            }
            w.u8(ok).str(err);
            return reply(*cl, id, w);
        }
        case kSpawnPty: {
            const uint32_t proc = r.u32();
            const std::string cwd = r.str();
            const uint32_t rows = r.u32(), cols = r.u32();
            std::vector<std::string> argv(r.count(4));
            for (std::string& a : argv) a = r.str();
            std::vector<std::string> env(r.count(4));
            for (std::string& e : env) e = r.str();
            const uint8_t flags = r.n > 0 ? r.u8() : 0;
            // (EDITOR: this agent, asking the session's blit to open the files; where blit has not set one.)
            const bool has_editor = std::ranges::any_of(env, [](const std::string& e) { return e.starts_with("EDITOR=") || e.starts_with("VISUAL="); });
            if (!has_editor && !s.name.empty() && edit_server())
                env.insert(env.end(), {"EDITOR=" + edit_program, "VISUAL=" + edit_program, "BLIT_EDIT_SOCKET=" + edit_path, "BLIT_EDIT_SESSION=" + s.name});
            if (flags & kAskpass) give_askpass(s, env);
            blit::Pty p;
            std::string err;
            const bool ok = blit::pty_spawn(argv, cwd, env, rows, cols, &p, &err, s.env.empty() ? nullptr : &s.env);  // (in the connection's environment)
            if (ok) {
                Child& c = s.children[proc];
                c.pid = p.pid, c.in = p.fd, c.out = p.fd, c.pty = true;
                c.keep = (flags & kKeep) != 0, c.work = (flags & kWork) != 0;
            }
            w.u8(ok).str(err);
            return reply(*cl, id, w);
        }
        case kResize: {
            const uint32_t proc = r.u32(), rows = r.u32(), cols = r.u32();
            const uint32_t px_w = r.n >= 8 ? r.u32() : 0, px_h = r.n >= 4 ? r.u32() : 0;  // (in pixels: from blit 3)
            if (auto it = s.children.find(proc); it != s.children.end() && it->second.pty && it->second.out >= 0) blit::pty_resize(it->second.out, rows, cols, px_w, px_h);
            return;
        }
        case kStdin: {
            const uint32_t proc = r.u32();
            const std::string data = r.str();
            if (auto it = s.children.find(proc); it != s.children.end()) {
                Child& c = it->second;
                if (data.empty()) c.close_in = true;
                else c.pending += data;
                if (c.pending.size() - c.pending_at > kInMost) in_flow(s, proc, c, true);
            }
            return;
        }
        case kKill: {
            const uint32_t proc = r.u32();
            const int sig = static_cast<int>(r.u32());
            // (The program's group, as a terminal's hang-up or Ctrl+C reaches the whole job:
            // what it started goes with it, and does not hold its pipes open after it.)
            if (auto it = s.children.find(proc); it != s.children.end() && it->second.pid > 0 && !it->second.exited) signal_group(it->second, sig);
            return;
        }
        case kFlow: {
            const uint32_t proc = r.u32();
            const bool paused = r.u8() != 0;
            if (auto it = s.children.find(proc); it != s.children.end()) it->second.paused = paused;
            return;
        }
        case kBusy: {
            if (auto it = s.children.find(r.u32()); it != s.children.end()) ++it->second.busy;
            return;
        }
        case kResume: {
            std::map<uint32_t, std::array<uint64_t, 3>> had;
            for (uint32_t n = r.u32(); n > 0 && r.ok; --n) {
                const uint32_t proc = r.u32();
                had[proc] = {0, r.u64(), r.u64()};
            }
            // What blit no longer knows of is of no use to anyone: it ends.
            for (auto& [proc, c] : s.children)
                if (c.behind && !had.contains(proc)) c.behind = false, end_child(c);
            w.u32(static_cast<uint32_t>(had.size()));
            for (const auto& [proc, n] : had) {
                const auto it = s.children.find(proc);
                w.u32(proc).u8(it != s.children.end() && !it->second.ending);
            }
            reply(*cl, id, w);
            for (const auto& [proc, n] : had) {
                auto it = s.children.find(proc);
                if (it == s.children.end() || !it->second.behind) continue;
                send_kept(*cl, proc, it->second, n.data());
                it->second.behind = false;
                it->second.was_working = !it->second.working();  // (told again below)
            }
            return;
        }
        case kGoodbye: {
            const bool keep = r.u8() != 0;
            for (auto& [proc, c] : s.children)
                if (!keep || !c.working()) end_child(c);
                else c.behind = true;  // (nobody will come for it: it runs to its end)
            w.u8(1);
            reply(*cl, id, w);
            quick = true;
            return;
        }
        case kStop: {
            end_all();
            return;
        }
        default: {
            w.u8(0).str("unknown request");
            return reply(*cl, id, w);
        }
    }
}

// Each whole frame a blit has sent, handled; what is left kept for more. A
// length no frame has ends the connection: nothing after it can be read.
void take_frames(const std::shared_ptr<Client>& cl) {
    size_t at = 0;
    while (cl->got.size() - at >= 4) {
        const uint32_t size = Reader(cl->got.data() + at, 4).u32();
        if (size < 5 || size > kFrameMost) {
            close_client(*cl);
            at = cl->got.size();
            break;
        }
        if (cl->got.size() - at - 4 < size) break;
        Reader f(cl->got.data() + at + 4, size);
        const uint8_t op = f.u8();
        const uint32_t id = f.u32();
        handle(cl, op, id, std::string_view(cl->got).substr(at + 9, size - 5));
        at += 4 + size;
    }
    cl->got.erase(0, at);
}

// ---------------------------------------------------------------- the loop

// How often what each kept terminal has in front of it is looked at (what
// holds the agent, and what blit is told: kWorking), while there are any.
constexpr auto kLookEvery = std::chrono::seconds(1);

// Told to end (SIGTERM; and SIGHUP for the agent of one connection, which
// is what ssh here is sent): as when blit goes.
volatile std::sig_atomic_t told_to_end = 0;

// Runs until nothing holds it: listening on listen_fd, the socket blits
// come in by; or (none) the agent of one connection, `first`, which ends
// when that does.
void run(std::shared_ptr<Client> first) {
    listening = listen_fd >= 0;
    {
        // A program's end wakes the loop (it waits for ever when nothing
        // has a time: one that closed its pipes before it ended is seen to end).
        struct sigaction a{};
        a.sa_handler = [](int) {
            const int was = errno;
            wake_loop();
            errno = was;
        };
        a.sa_flags = SA_RESTART | SA_NOCLDSTOP;
        sigemptyset(&a.sa_mask);
        ::sigaction(SIGCHLD, &a, nullptr);
    }
    std::vector<std::shared_ptr<Client>> clients;
    if (first) clients.push_back(first);
    char buf[65536];
    Clock::time_point idle_since = Clock::now(), alone_since = Clock::now(), looked{};
    for (;;) {
        const Clock::time_point now = Clock::now();
        if (told_to_end) end_all();
        // Who has gone.
        for (auto it = clients.begin(); it != clients.end();) {
            Client& c = **it;
            bool gone;
            {
                std::lock_guard lock(c.mu);
                gone = c.gone;
            }
            if (!gone) {
                ++it;
                continue;
            }
            if (c.session && c.session->client == *it) {
                edit_lost(c.session.get());
                ask_lost(c.session.get());
                detach(*c.session);
            }
            c.session.reset();
            for (auto& [wid, w] : c.watches) watch_end(w);
            c.watches.clear();
            if (c.writes)  // (what it was writing a part at a time, half written: let go of, after what its thread has yet to do)
                in_order(c.writes, [q = c.writes] {
                    for (auto& [n, f] : q->open) f.file.abort();
                    q->open.clear();
                });
            if (c.in >= 0) ::close(c.in);
            if (c.out >= 0 && c.out != c.in) ::close(c.out);
            c.in = c.out = -1;
            it = clients.erase(it);
        }
        if (!listening && clients.empty()) end_all();  // (the agent of one connection: its blit has gone)
        // What holds the agent: a blit attached, or something working.
        bool working = false;
        const bool look = now - looked >= kLookEvery;  // (each terminal's front program, now and then)
        if (look) looked = now;
        for (const std::shared_ptr<Session>& s : sessions) {
            hurry_children(*s);
            finish_children(*s);
            for (auto& [id, c] : s->children) {
                if (!c.keep) continue;
                const bool w = look ? c.working() : c.was_working;
                working |= w;
                if (w != c.was_working && s->client && !c.behind && s->level >= 4) {
                    Writer m;
                    m.u32(id).u8(w);
                    send_frame(*s->client, kWorking, 0, m.b);
                }
                c.was_working = w;
            }
        }
        std::erase_if(sessions, [](const std::shared_ptr<Session>& s) { return !s->client && s->children.empty(); });
        if (!clients.empty()) alone_since = now;
        if (!clients.empty() || working) idle_since = now;
        if (listening && !ending_all && clients.empty()) {
            if (!working && now - idle_since >= (quick ? std::chrono::seconds(0) : idle_for)) end_all();
            if (now - alone_since >= keep_for) end_all();
        }
        if (ending_all) {
            bool left = false;
            for (const std::shared_ptr<Session>& s : sessions) left |= !s->children.empty();
            if (!left || now - ending_since >= kLeaveAfter) return;
            for (const std::shared_ptr<Client>& c : clients) close_client(*c);
        }
        // What to wait for: blits coming and what they send, each program's output and input.
        std::vector<pollfd> fds;
        std::vector<std::pair<Child*, int>> who;  // for each program's: (it, 0 input / 1 output / 2 errors)
        std::vector<Session*> whose;
        fds.push_back({wake_r, POLLIN, 0});
        const size_t first_client = fds.size();
        if (listen_fd >= 0) fds.push_back({listen_fd, POLLIN, 0});
        // (Each blit's input, and its output where that is another descriptor
        // (the agent of one connection's: this process's own): what waits to
        // go goes when there is room in the one it goes to.)
        const size_t clients_at = fds.size();
        for (const std::shared_ptr<Client>& c : clients) fds.push_back({c->in, static_cast<short>(POLLIN | (c->out == c->in && c->waiting() ? POLLOUT : 0)), 0});
        const size_t outs_at = fds.size();
        for (const std::shared_ptr<Client>& c : clients) fds.push_back({c->out != c->in && c->waiting() ? c->out : -1, POLLOUT, 0});
        const size_t children_at = fds.size();
        for (const std::shared_ptr<Session>& s : sessions) {
            const bool backed = s->client && s->client->waiting() > kOutMost;
            for (auto& [id, c] : s->children) {
                // (A paused program's output waits in its pipe, and once that is full, the program waits.)
                const bool read = !backed && !(c.paused && s->client);
                if (c.out >= 0 && read) fds.push_back({c.out, POLLIN, 0}), who.emplace_back(&c, 1), whose.push_back(s.get());
                if (c.err >= 0 && read) fds.push_back({c.err, POLLIN, 0}), who.emplace_back(&c, 2), whose.push_back(s.get());
                if (c.in >= 0 && c.pending_at < c.pending.size()) fds.push_back({c.in, POLLOUT, 0}), who.emplace_back(&c, 0), whose.push_back(s.get());
                else if (c.in >= 0 && c.close_in && !c.pty) ::close(c.in), c.in = -1;  // (a terminal's input is its output: it stays)
            }
        }
        const size_t watches_at = fds.size();
        std::vector<Client::Watching*> watched;
        for (const std::shared_ptr<Client>& c : clients)
            for (auto& [wid, w] : c->watches)
                if (w.fd >= 0) fds.push_back({w.fd, POLLIN, 0}), watched.push_back(&w);
        // (Each askpass waiting for its answer: its end closing is its program gone.)
        const size_t asks_at = fds.size();
        std::vector<uint32_t> asked;
        for (const auto& [id, a] : asking) fds.push_back({a.fd, POLLIN, 0}), asked.push_back(id);
        // How long to wait: for ever (what comes wakes it: a blit, a
        // program's output or end, a thread's answer through the wake pipe),
        // but while something has a time of its own: programs ending, what
        // a watch heard gathering, a kept terminal looked at, the agent's own
        // end with nobody attached.
        Clock::time_point until = Clock::time_point::max();
        auto by = [&](Clock::time_point t) { until = std::min(until, t); };
        if (ending_all) by(now + std::chrono::milliseconds(50));
        for (const std::shared_ptr<Session>& s : sessions)
            for (const auto& [id, c] : s->children) {
                if (c.ending) by(now + std::chrono::milliseconds(100));
                if (c.keep && !c.exited) by(looked + kLookEvery);
            }
        for (const std::shared_ptr<Client>& c : clients)
            for (const auto& [wid, w] : c->watches)
                if (!w.heard.empty() || w.all || (w.lost && w.since != Clock::time_point{})) by(w.since + kWatchGather);
        if (listening && !ending_all && clients.empty()) {
            by(quick ? now : idle_since + idle_for);
            by(alone_since + keep_for);
        }
        const int wait_ms = until == Clock::time_point::max() ? -1
                            : static_cast<int>(std::clamp<long long>(std::chrono::duration_cast<std::chrono::milliseconds>(until - now).count() + 1, 0, 60'000));
        if (::poll(fds.data(), fds.size(), wait_ms) < 0 && errno != EINTR) return;
        if (fds[0].revents & POLLIN)
            while (::read(wake_r, buf, sizeof buf) > 0) {}
        edit_hand_on();
        ask_hand_on();
        if (listening && listen_fd >= 0 && fds.size() > first_client && fds[first_client].fd == listen_fd && (fds[first_client].revents & POLLIN)) {
            for (;;) {
                const int c = ::accept(listen_fd, nullptr, nullptr);
                if (c < 0) break;
                ::fcntl(c, F_SETFD, FD_CLOEXEC);
                ::fcntl(c, F_SETFL, ::fcntl(c, F_GETFL) | O_NONBLOCK);
#if defined(__linux__)
                ucred cred{};
                socklen_t len = sizeof cred;
                const bool mine = ::getsockopt(c, SOL_SOCKET, SO_PEERCRED, &cred, &len) == 0 && cred.uid == ::getuid();
#else
                uid_t uid = 0;
                gid_t gid = 0;
                const bool mine = ::getpeereid(c, &uid, &gid) == 0 && uid == ::getuid();
#endif
                if (!mine) {  // (only this user's: the folder is theirs alone, but even so)
                    ::close(c);
                    continue;
                }
                auto cl = std::make_shared<Client>();
                cl->in = cl->out = c;
                clients.push_back(cl);
            }
        }
        // What blits sent; and what waits to go to them, sent as it can.
        for (size_t i = 0; outs_at + i < children_at && i < clients.size(); ++i) {
            const std::shared_ptr<Client>& cl = clients[i];
            const short ev = fds[clients_at + i].revents;
            if ((ev | fds[outs_at + i].revents) & POLLOUT) {
                std::lock_guard lock(cl->mu);
                cl->flush();
            }
            if (!(ev & (POLLIN | POLLHUP | POLLERR))) continue;
            for (;;) {
                const ssize_t got = ::read(cl->in, buf, sizeof buf);
                if (got > 0) {
                    cl->got.append(buf, static_cast<size_t>(got));
                    continue;
                }
                if (got == 0 || (errno != EAGAIN && errno != EINTR)) close_client(*cl);
                break;
            }
            take_frames(cl);
        }
        // What the programs wrote, and what they are to be given.
        for (size_t i = 0; i < watched.size(); ++i)
            if (fds[watches_at + i].revents & POLLIN) watch_read(*watched[i]);
        for (size_t i = 0; i < asked.size(); ++i)  // (one answered meanwhile is not there any more)
            if (fds[asks_at + i].revents) {
                const auto it = asking.find(asked[i]);
                if (it != asking.end() && it->second.fd == fds[asks_at + i].fd) ask_gone(asked[i]);
            }
        for (const std::shared_ptr<Client>& c : clients) watch_tell(*c);
        for (size_t i = 0; children_at + i < watches_at; ++i) {
            if (!fds[children_at + i].revents) continue;
            Child& c = *who[i].first;
            Session& s = *whose[i];
            const uint32_t id = [&] {
                for (const auto& [k, v] : s.children)
                    if (&v == &c) return k;
                return 0u;
            }();
            if (who[i].second == 0) {
                if (c.in < 0) continue;
                const ssize_t put = ::write(c.in, c.pending.data() + c.pending_at, c.pending.size() - c.pending_at);
                if (put > 0) c.pending_at += static_cast<size_t>(put);
                else if (put < 0 && errno != EAGAIN && errno != EINTR) c.pending.clear(), c.pending_at = 0, c.close_in = !c.pty;
                if (c.pending_at == c.pending.size()) c.pending.clear(), c.pending_at = 0;
                else if (c.pending_at > (64u << 10) && c.pending_at * 2 > c.pending.size()) c.pending.erase(0, c.pending_at), c.pending_at = 0;  // (taken: let go of)
                if (c.pending.size() - c.pending_at <= kInLess) in_flow(s, id, c, false);
                continue;
            }
            int& fd = who[i].second == 1 ? c.out : c.err;
            if (fd < 0) continue;
            const ssize_t got = ::read(fd, buf, sizeof buf);
            if (got > 0) {
                const std::string_view b(buf, static_cast<size_t>(got));
                if (c.keep) {
                    c.keep_output(static_cast<uint8_t>(who[i].second), b);
                    c.watch_done(b);
                }
                if (s.client && !c.behind && !c.ending) {
                    Writer w;
                    w.u32(id).u8(static_cast<uint8_t>(who[i].second)).str(buf, static_cast<size_t>(got));
                    send_frame(*s.client, kOutput, 0, w.b);
                }
            } else if (got == 0 || (errno != EAGAIN && errno != EINTR)) {
                ::close(fd);
                fd = -1;
                if (c.pty) c.in = -1, c.pending.clear(), c.pending_at = 0, in_flow(s, id, c, false);  // (the same descriptor)
            }
        }
    }
}

// ---------------------------------------------------------------- where it lives

// The folder the agent's socket is in: this user's, which only they can
// enter (none if it is not so: then there is no lasting agent).
std::string socket_dir() {
    const char* run = ::getenv("BLIT_AGENT_RUN");  // (the tests': a folder of their own, or one that will not do)
    const std::string dir = run && *run ? std::string(run) : std::format("/tmp/blit-{}", ::getuid());
    ::mkdir(dir.c_str(), 0700);
    struct stat st{};
    if (::lstat(dir.c_str(), &st) != 0 || !S_ISDIR(st.st_mode) || st.st_uid != ::getuid() || (st.st_mode & 077) != 0) return {};
    return dir;
}

// The agent's socket: one for each agent (each version, each place it was
// copied to: the tests' homes are places of their own).
std::string socket_path(const char* self) {
    char real[PATH_MAX];
    const std::string me = ::realpath(self, real) ? std::string(real) : std::string(self);
    uint64_t h = 1469598103934665603ull;
    for (const char c : me) h = (h ^ static_cast<uint8_t>(c)) * 1099511628211ull;
    const std::string dir = socket_dir();
    if (dir.empty()) return {};
    const std::string path = std::format("{}/{:016x}", dir, h);
    return path.size() < sizeof(sockaddr_un{}.sun_path) ? path : std::string();
}

int connect_to(const std::string& path) {
    sockaddr_un a{};
    a.sun_family = AF_UNIX;
    std::memcpy(a.sun_path, path.c_str(), path.size() + 1);
    const int c = ::socket(AF_UNIX, SOCK_STREAM, 0);
    if (c < 0) return -1;
    if (::connect(c, reinterpret_cast<sockaddr*>(&a), sizeof a) != 0) {
        ::close(c);
        return -1;
    }
    ::fcntl(c, F_SETFD, FD_CLOEXEC);
    return c;
}

// Whether a program can be run in a systemd scope of this user's (where
// logind ends what a login started when it ends, that is what lasts).
bool scope_works() {
#if defined(__linux__)
    if (!::getenv("XDG_RUNTIME_DIR") && ::access(std::format("/run/user/{}/bus", ::getuid()).c_str(), F_OK) != 0) return false;
    const char* argv[] = {"systemd-run", "--user", "--scope", "--quiet", "--collect", "true", nullptr};
    posix_spawn_file_actions_t fa;
    posix_spawn_file_actions_init(&fa);
    for (const int fd : {0, 1, 2}) posix_spawn_file_actions_addopen(&fa, fd, "/dev/null", fd ? O_WRONLY : O_RDONLY, 0);
    pid_t pid = 0;
    const int rc = ::posix_spawnp(&pid, argv[0], &fa, nullptr, const_cast<char* const*>(argv), environ);
    posix_spawn_file_actions_destroy(&fa);
    if (rc != 0) return false;
    int st = 0;
    while (::waitpid(pid, &st, 0) < 0 && errno == EINTR) {}
    return WIFEXITED(st) && WEXITSTATUS(st) == 0;
#else
    return false;
#endif
}

// The lasting agent, started: in a session of its own, away from this
// connection's (whose end, a hangup, is not its end), and in a scope of
// its own where systemd would end it with the login.
void start_daemon(const char* self, const std::string& path) {
    const pid_t pid = ::fork();
    if (pid < 0) return;
    if (pid > 0) {
        while (::waitpid(pid, nullptr, 0) < 0 && errno == EINTR) {}
        return;
    }
    ::setsid();
    if (::fork() != 0) std::_Exit(0);
    const int null = ::open("/dev/null", O_RDWR);
    for (const int fd : {0, 1, 2}) ::dup2(null, fd);
    for (int fd = 3; fd < 1024; ++fd) ::close(fd);
    if (const char* h = ::getenv("HOME"); h && *h) [[maybe_unused]] const int rc = ::chdir(h);
    if (scope_works()) {
        const char* argv[] = {"systemd-run", "--user", "--scope", "--quiet", "--collect", self, "--serve", path.c_str(), nullptr};
        ::execvp(argv[0], const_cast<char* const*>(argv));
    }
    const char* argv[] = {self, "--serve", path.c_str(), nullptr};
    ::execv(self, const_cast<char* const*>(argv));
    std::_Exit(1);
}

void make_wake_pipe() {
    int p[2];
    if (::pipe(p) != 0) return;
    for (const int fd : p) {
        ::fcntl(fd, F_SETFD, FD_CLOEXEC);
        ::fcntl(fd, F_SETFL, ::fcntl(fd, F_GETFL) | O_NONBLOCK);
    }
    wake_r = p[0], wake_w = p[1];
}

// The agent of one connection: on this process's input and output.
int serve_here() {
    for (const int sig : {SIGTERM, SIGHUP}) std::signal(sig, [](int) {
        told_to_end = 1;
        const int was = errno;
        wake_loop();
        errno = was;
    });
    make_wake_pipe();
    auto cl = std::make_shared<Client>();
    cl->in = 0, cl->out = 1;
    for (const int fd : {0, 1}) ::fcntl(fd, F_SETFL, ::fcntl(fd, F_GETFL) | O_NONBLOCK);
    run(cl);
    {
        std::lock_guard lock(cl->mu);  // (what is left to say, said if it can be)
        ::fcntl(1, F_SETFL, ::fcntl(1, F_GETFL) & ~O_NONBLOCK);
        cl->flush();
    }
    edit_end();
    ask_end();
    std::_Exit(0);  // (no waiting for the finder's threads)
}

// The lasting agent: blits come to it by its socket.
int serve(const std::string& path) {
    std::signal(SIGHUP, SIG_IGN);  // (a hangup is a connection's end, not its)
    std::signal(SIGTERM, [](int) {
        told_to_end = 1;
        const int was = errno;
        wake_loop();
        errno = was;
    });
    const std::string lock_path = path + ".lock";
    const int lock = ::open(lock_path.c_str(), O_RDWR | O_CREAT | O_CLOEXEC, 0600);
    if (lock < 0 || ::flock(lock, LOCK_EX | LOCK_NB) != 0) return 0;  // (one is running: it serves)
    ::unlink(path.c_str());
    sockaddr_un a{};
    a.sun_family = AF_UNIX;
    std::memcpy(a.sun_path, path.c_str(), path.size() + 1);
    const int fd = ::socket(AF_UNIX, SOCK_STREAM, 0);
    if (fd < 0) return 1;
    ::fcntl(fd, F_SETFD, FD_CLOEXEC);
    const mode_t was = ::umask(077);
    const bool bound = ::bind(fd, reinterpret_cast<sockaddr*>(&a), sizeof a) == 0 && ::listen(fd, 16) == 0;
    ::umask(was);
    if (!bound) return 1;
    ::fcntl(fd, F_SETFL, ::fcntl(fd, F_GETFL) | O_NONBLOCK);
    make_wake_pipe();
    sock_path = path, listen_fd = fd, lock_fd = lock;
    run(nullptr);
    stop_listening();  // (before the lock goes: a new one makes its own)
    edit_end();
    ask_end();
    std::_Exit(0);
}

// What ssh runs: the bytes between ssh and the lasting agent, which is
// started if it is not running. Where there can be none, this is the agent
// of this connection.
int attach(const char* self) {
    const std::string path = socket_path(self);
    if (path.empty()) return serve_here();
    int fd = -1;
    for (int tries = 0; fd < 0 && tries < 250; ++tries) {  // (5 s: another may be starting, or one ending)
        fd = connect_to(path);
        if (fd >= 0) break;
        if (tries % 50 == 0) start_daemon(self, path);
        ::usleep(20'000);
    }
    if (fd < 0) return serve_here();
    // This connection's environment (the PATH the bootstrap found, its
    // SSH_AUTH_SOCK), for the programs started on it.
    Writer env;
    uint32_t n = 0;
    Writer vars;
    for (char** e = environ; e && *e; ++e) vars.str(*e, std::strlen(*e)), ++n;
    env.u32(n);
    env.b += vars.b;
    const std::string f = frame(kProxyEnv, 0, env.b);
    if (::write(fd, f.data(), f.size()) != static_cast<ssize_t>(f.size())) return 1;
    // Then each way, as it comes, until either end goes.
    char buf[65536];
    pollfd p[2] = {{0, POLLIN, 0}, {fd, POLLIN, 0}};
    auto pass = [&](int from, int to) {
        const ssize_t k = ::read(from, buf, sizeof buf);
        if (k < 0 && errno == EINTR) return true;
        if (k <= 0) return false;
        for (ssize_t done = 0; done < k;) {
            const ssize_t w = ::write(to, buf + done, static_cast<size_t>(k - done));
            if (w > 0) done += w;
            else if (w < 0 && errno == EINTR) continue;
            else return false;
        }
        return true;
    };
    for (;;) {
        if (::poll(p, 2, -1) < 0) {
            if (errno == EINTR) continue;
            break;
        }
        if ((p[0].revents & (POLLIN | POLLHUP | POLLERR)) && !pass(0, fd)) break;
        if ((p[1].revents & (POLLIN | POLLHUP | POLLERR)) && !pass(fd, 1)) break;
    }
    return 0;
}

}  // namespace

#if defined(BLIT_AGENT_FUZZ)
// fuzz/agent.cpp's: `bytes` as a blit's frames, taken as the main loop
// takes them, for a connection whose replies go nowhere (/dev/null); the
// sessions it made forgotten after.
void blit_agent_fuzz(std::string_view bytes) {
    static const int null = ::open("/dev/null", O_WRONLY | O_CLOEXEC);
    auto cl = std::make_shared<Client>();
    cl->out = null;
    cl->got.assign(bytes);
    take_frames(cl);
    if (cl->session) detach(*cl->session);
    cl->session.reset();
    sessions.clear();
}
#endif

#if !defined(BLIT_AGENT_FUZZ)
int main(int argc, char** argv) {
    std::signal(SIGPIPE, SIG_IGN);
    std::atexit(wave_files_gone);  // (lanes written for blit and not fetched)
    const std::string_view mode = argc > 1 ? argv[1] : "";
    if (mode == "--edit") return edit_files(argc, argv, 2);  // (EDITOR in a terminal of the agent's)
    if (std::string_view(argv[0]).ends_with("-edit")) return edit_files(argc, argv, 1);  // (the same, by its link)
    if (std::string_view(argv[0]).ends_with("-askpass")) return askpass(argc > 1 ? argv[1] : "");  // (GIT_ASKPASS, SSH_ASKPASS, SUDO_ASKPASS there)
    if (std::string_view(argv[0]).ends_with("-pinentry")) return pinentry();  // (gpg-agent's pinentry-program)
    if (mode == "--askpass") return askpass(argc > 2 ? argv[2] : "");
    if (mode == "--pinentry") return pinentry();
    {
        char real[PATH_MAX];
        self_path = ::realpath(argv[0], real) ? std::string(real) : std::string();
    }
    if (mode == "--attach") return attach(argv[0]);
    if (mode == "--usb") {  // (this machine's USB devices, for blit's probe picker: usb.hpp)
        const std::string list = blit::usb_text(blit::usb_list());
        return std::fwrite(list.data(), 1, list.size(), stdout) == list.size() ? 0 : 1;
    }
    if (mode == "--serial") return blit::pump_serial(argc - 2, argv + 2);  // (a serial port here, for blit there: pump.hpp)
    if (mode == "--connect" && argc > 2) return blit::pump_connect(argv[2]);  // (a TCP port reached from here)
    if (mode == "--accept" && argc > 2) return blit::pump_accept(argv[2]);    // (a port here listened on, for one on blit's machine: ssh -R)
    if (mode == "--serve" && argc > 2) return serve(argv[2]);
    return serve_here();
}
#endif
