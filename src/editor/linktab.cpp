#include "linktab.hpp"
#include "process.hpp"

#include <fcntl.h>
#include <poll.h>
#include <sys/stat.h>
#include <sys/wait.h>
#include <unistd.h>

#include <cerrno>
#include <cstdlib>
#include <chrono>
#include <cstring>
#include <thread>
#include <utility>

#include "missing.hpp"
#include "paths.hpp"
#include "threadstart.hpp"

namespace blit {

namespace {

constexpr size_t kRecordsMost = 200'000;  // defmt's records kept, at most (the oldest go)

// defmt-print where cargo installs it, when it is not on the PATH:
// $CARGO_HOME/bin, else ~/.cargo/bin ("" when it is in neither).
std::string cargo_defmt_print() {
    const char* c = std::getenv("CARGO_HOME");
    const std::string dir = c && *c ? std::string(c) : home_dir() + "/.cargo";
    const std::string path = dir + "/bin/defmt-print";
    return is_program(path) ? path : std::string();
}

}  // namespace

LinkTab::LinkTab(LinkSpec spec, SerialReturn ret, std::mutex& mu, Term& term) : StreamTab(ret, mu, term), spec_(std::move(spec)) {
    raw_apart_ = true;  // (got: a defmt or SWO stream's text is made here)
    waiting_ = spec_.pushed               ? std::string("waiting for the session")
               : !spec_.plan.file.empty() ? "waiting for " + spec_.plan.file
               : spec_.plan.listen        ? "waiting for a connection on " + std::to_string(spec_.plan.port)
                                          : "waiting for " + LoopbackEnd{spec_.host, spec_.plan.port}.text();
}

LinkTab::~LinkTab() {
    link_.reset();  // (its thread stopped first: it calls into the tab)
    if (tail_.joinable()) {
        tail_.request_stop();
        tail_.join();
    }
    if (defmt_thread_.joinable()) {
        defmt_thread_.request_stop();
        if (defmt_wake_[1] >= 0) {
            const char c = 1;
            [[maybe_unused]] const ssize_t k = ::write(defmt_wake_[1], &c, 1);
        }
        defmt_thread_.join();
    }
    spawn_end(defmt_);
    for (const int fd : defmt_wake_)
        if (fd >= 0) ::close(fd);
}

void LinkTab::make_link() {
    Loopback::Options o;
    o.mode = spec_.plan.listen ? Loopback::Mode::kListen : Loopback::Mode::kConnect;
    o.end = {spec_.host, spec_.plan.port};
    o.dial = spec_.dial;
    o.greeting = spec_.plan.greeting;
    Loopback::Events e;
    e.data = [this](const char* p, size_t n) { got(p, n); };
    e.opened = [this] { link_open(); };
    e.closed = [this](const std::string& why) { link_closed(why); };
    link_ = std::make_unique<Loopback>(std::move(o), std::move(e));
    link_made_ = true;
    if (sysview_due_.exchange(false)) link_->send(std::string_view("\x01\x04\x05", 3));
}

void LinkTab::start() {
    {
        std::lock_guard lock(mu_);
        status("[" + waiting_ + "]");
    }
    if (spec_.plan.defmt) {
        std::string why;
        defmt_ = spawn_piped({"defmt-print", "-e", spec_.elf, "--json", "--show-skipped-frames", "stdin"}, spec_.dir, true, true, true, &why);
        if (const std::string cargo = defmt_.pid < 0 ? cargo_defmt_print() : std::string(); !cargo.empty())
            defmt_ = spawn_piped({cargo, "-e", spec_.elf, "--json", "--show-skipped-frames", "stdin"}, spec_.dir, true, true, true, &why);
        if (defmt_.pid < 0) {
            if (why.find("is not installed") != std::string::npos) why += " (nor in ~/.cargo/bin: cargo install defmt-print)";
            std::lock_guard lock(mu_);
            say(why, 1);
            note("[" + why + "]", wall_ns());
        } else if (pipe_cloexec(defmt_wake_)) {
            for (const int fd : defmt_wake_) ::fcntl(fd, F_SETFL, ::fcntl(fd, F_GETFL) | O_NONBLOCK);
            defmt_thread_ = jthread_start([this](std::stop_token stop) { defmt_run(stop); });
        }
    }
    if (!spec_.plan.file.empty()) tail_ = jthread_start([this](std::stop_token stop) { tail_run(stop); });
    else if (!spec_.pushed) make_link();
    if (told) told();
}

// A file a tool writes: read from its start as it grows (looked at every
// 30 ms); made anew (another inode, or shorter than what was read: the
// next session's), read from its start again, a line marking the gap.
void LinkTab::tail_run(std::stop_token stop) {
    int fd = -1;
    u64 at = 0;
    ino_t ino = 0;
    char buf[65536];
    auto drain = [&] {
        for (ssize_t k; (k = ::pread(fd, buf, sizeof buf, static_cast<off_t>(at))) > 0;) {
            at += static_cast<u64>(k);
            got(buf, static_cast<size_t>(k));
        }
    };
    while (!stop.stop_requested()) {
        struct stat st;
        if (fd < 0) {
            fd = ::open(spec_.plan.file.c_str(), O_RDONLY | O_CLOEXEC);
            if (fd >= 0 && ::fstat(fd, &st) == 0) {
                ino = st.st_ino;
                at = 0;
                link_open();
            }
        } else if (::stat(spec_.plan.file.c_str(), &st) != 0 || st.st_ino != ino || (::fstat(fd, &st) == 0 && static_cast<u64>(st.st_size) < at)) {
            drain();  // (what the last session wrote to it since)
            ::close(fd);
            fd = -1;
            link_closed("started again");
            continue;
        } else {
            drain();
        }
        std::this_thread::sleep_for(std::chrono::milliseconds(30));
    }
    if (fd >= 0) ::close(fd);
}

// ---------------------------------------------------------------- asked by the main thread

std::string LinkTab::title() {
    std::lock_guard lock(mu_);
    return spec_.plan.name + (state_ == kOpen ? "" : " (waiting)") + (book_.any() ? " (lost " + book_.sum() + ")" : std::string());
}

std::string LinkTab::name() {
    std::lock_guard lock(mu_);
    return spec_.plan.name;
}

std::string LinkTab::dump() {
    std::lock_guard lock(mu_);
    lose_due(true);
    static const char* const kState[] = {"waiting", "open", "gone"};
    std::string out = std::string(kState[state_]) + " " + spec_.plan.kind + (spec_.plan.channel >= 0 ? " " + std::to_string(spec_.plan.channel) : std::string()) +
                      (spec_.pushed               ? std::string(" events")
                       : !spec_.plan.file.empty() ? std::string(" file")
                                                  : (spec_.plan.listen ? " listening " : " port ") + std::to_string(link_ ? link_->port() : spec_.plan.port)) +
                      (spec_.board.empty() ? std::string() : " of " + spec_.board) + " kept " + std::to_string(kept_bytes()) + " gaps " + std::to_string(gap_count());
    if (link_) out += " opens " + std::to_string(link_->opens());
    if (spec_.plan.defmt) out += " defmt from " + std::string(defmt_level_name(lowest_)) + " records " + std::to_string(records_.size());
    if (stamps_on()) out += " times";
    if (hex_on()) out += " hex";
    out += watch_sum();
    if (sysview()) out += " sysview " + sysview_summary();
    if (book_.any()) out += " lost " + book_.sum();
    return out;
}

bool LinkTab::is(const std::string& board, const std::string& kind, int channel) const {
    return spec_.board == board && spec_.plan.kind == kind && (kind != "rtt" || spec_.plan.channel == channel);
}

void LinkTab::rename(const std::string& name) {
    std::lock_guard lock(mu_);
    spec_.plan.name = name;
}

void LinkTab::retarget(const StreamPlan& plan) {
    if (spec_.pushed) {  // (no link of its own, and push() is this thread's: only what the channel carries)
        std::lock_guard lock(mu_);
        spec_.plan.sysview = plan.sysview, spec_.plan.input = plan.input;
        return;
    }
    if (!spec_.plan.file.empty() || (plan.port == spec_.plan.port && plan.listen == spec_.plan.listen && plan.greeting == spec_.plan.greeting &&
                                     plan.sysview == spec_.plan.sysview && plan.input == spec_.plan.input))
        return;  // (what a channel carries can be known only once the target runs: another kind is another link)
    link_made_ = false;
    link_.reset();
    sysview_due_ = false;
    {
        std::lock_guard lock(mu_);
        const std::string name = spec_.plan.name;
        const bool defmt = spec_.plan.defmt;
        spec_.plan = plan;
        spec_.plan.name = name;
        spec_.plan.defmt = defmt;  // (its records' engine stays as it started)
    }
    make_link();
}

bool LinkTab::open() {
    std::lock_guard lock(mu_);
    return state_ == kOpen;
}

bool LinkTab::send(std::string_view bytes) {
    if (!spec_.plan.input || !link_) return false;
    return link_->send(bytes);
}

void LinkTab::retry_now() {
    if (link_) link_->retry_now();
}

void LinkTab::push(std::string_view bytes) {
    {
        std::lock_guard lock(mu_);
        if (state_ != kOpen) {
            if (state_ == kGone) gap_end(wall_ns());
            else status_end({});
            state_ = kOpen;
        }
    }
    got(bytes.data(), bytes.size());
}

void LinkTab::push_gone(const std::string& why) { link_closed(why); }

void LinkTab::push_back() { link_open(); }

// ---------------------------------------------------------------- the link's thread

void LinkTab::got(const char* p, size_t n) {
    {
        std::lock_guard lock(mu_);
        came_ += n;
        log_raw(p, n);
        lose_due(false);
    }
    if (sysview()) {
        // (Kept, 256 MB at most; the tab's one line says how much, written
        // over as each read comes: a line, however fast the target sends.)
        std::string line;
        u64 dropped = 0;
        {
            std::lock_guard lock(sv_mu_);
            dropped = sv_dec_.dropped();
            if (!sv_full_ && sv_bytes_.size() + n <= (256u << 20)) {  // (none after one left out: a recording with a hole cannot be read on)
                sv_bytes_.append(p, n);
                sv_dec_.feed(std::string_view(p, n));
            } else {
                sv_full_ = true;
            }
            line = "\r\x1b[2K" + sv_dec_.summary() + (sv_full_ ? " (256 MB kept: Restart the SystemView recording for more)" : " (Show the RTOS timeline)");
            dropped = sv_dec_.dropped() - dropped;
        }
        if (dropped) {
            std::lock_guard lock(mu_);
            lose({wall_ns(), 0, dropped, StreamLoss::kPackets, StreamLoss::kExact, "the RTT buffer was full"}, true);
        }
        {  // (what the tab shows, not what came: none of it is for the log)
            std::lock_guard lock(mu_);
            take_quiet(line.data(), line.size(), wall_ns());
        }
        if (told) told();
        return;
    }
    if (spec_.plan.defmt) {
        defmt_feed(p, n);
        return;
    }
    if (swo()) {
        // (The ITM's packets: the stimulus ports' writes the tab's text, what the DWT says counted.)
        std::string text;
        u64 stamped = 0, overflows = 0;
        {
            std::lock_guard lock(swo_mu_);
            swo_events_.clear();
            itm_.feed(reinterpret_cast<const u8*>(p), n, &swo_events_);
            for (const ItmEvent& e : swo_events_) {
                if (e.kind == ItmEvent::kStim) swo_text(e, &swo_pending_, &text);
                else swo_stats_.take(e);
                if (e.time) stamped = e.time;
                if (e.kind == ItmEvent::kOverflow) ++overflows;
            }
        }
        if (stamped) {  // (the last local timestamp beside the host's time: the board's clock, for the time bus)
            std::lock_guard lock(clock_mu_);
            clock_.add(stamped, static_cast<i64>(wall_ns()));
        }
        if (!text.empty()) (void)take(text.data(), text.size(), wall_ns());
        if (overflows) {  // (each says one packet was lost, or more)
            std::lock_guard lock(mu_);
            lose({wall_ns(), 0, overflows, StreamLoss::kPackets, StreamLoss::kAtLeast, "the ITM had no room for them (it makes more than the SWO pin carries)"}, false);
        }
        if (told) told();
        return;
    }
    const std::string reply = take(p, n, wall_ns());
    if (!reply.empty() && link_ && spec_.plan.input) link_->send(reply);  // (the Term's answers: where the cursor is)
    std::vector<StreamLoss> said;
    loss_lines_.feed(std::string_view(p, n), wall_ns(), &said);
    if (!said.empty()) {
        std::lock_guard lock(mu_);
        for (const StreamLoss& l : said) lose(l, true);
    }
    if (told) told();
}

// ---------------------------------------------------------------- what it did not deliver

// A loss, gathered with others that come at once; each second's noted in
// the tab where it is missing (unless the stream's own text says so), and
// said on the bottom line, once a minute at most.
void LinkTab::lose(const StreamLoss& l, bool in_text) {
    gather_.add(l);
    gathered_noted_ = !in_text;
    lose_due(false);
}

void LinkTab::lose_due(bool end) {
    StreamLoss l;
    const u64 now = wall_ns();
    if (!gather_.take(now, &l, end)) return;
    if (gathered_noted_) note("[lost here: " + loss_words(l) + "]", l.ns + l.for_ns);
    if (!lost_said_ || now > lost_said_ + 60'000'000'000ull) say(spec_.plan.name + " lost " + loss_words(l) + " (\"Show the streams' health\")", 1), lost_said_ = now;
    l.noted = now;
    book_.add(std::move(l));
}

void LinkTab::lost(const std::vector<StreamLoss>& losses) {
    if (losses.empty() || sysview()) return;  // (SystemView counts its own, exactly)
    {
        std::lock_guard lock(mu_);
        for (const StreamLoss& l : losses) lose(l, false);
    }
    if (told) told();
}

void LinkTab::ring_is(const RttRing& ring, u64 most, u64 waited) {
    std::lock_guard lock(mu_);
    has_ring_ = true, ring_ = ring, ring_most_ = most, ring_waited_ = waited;
}

StreamHealth LinkTab::health() {
    std::lock_guard lock(mu_);
    lose_due(false);
    StreamHealth h;
    h.open = state_ == kOpen, h.came = came_;
    h.has_ring = has_ring_, h.ring = ring_, h.most = ring_most_, h.waited = ring_waited_;
    h.sum = book_.sum(), h.losses = book_.count();
    h.last.assign(book_.losses().begin(), book_.losses().end());
    return h;
}

void LinkTab::health_clear() {
    std::lock_guard lock(mu_);
    lose_due(true);
    book_.clear();
    lost_said_ = 0;
}

bool LinkTab::clock_pairs(u64* gen, std::vector<TimePair>* out, bool* ticks) {
    std::lock_guard lock(clock_mu_);
    if (clock_.gen == *gen) return false;
    *gen = clock_.gen;
    *out = clock_.pairs;
    *ticks = clock_.ticks;
    return true;
}

std::string LinkTab::swo_report(const std::function<std::string(u32)>& function_of) {
    SwoStats copy;
    {
        std::lock_guard lock(swo_mu_);
        copy = swo_stats_;
    }
    return blit::swo_report(copy, function_of);
}

void LinkTab::swo_clear() {
    {
        std::lock_guard lock(clock_mu_);
        clock_.reset();  // (a session begun again: the board's clock from its start)
    }
    std::lock_guard lock(swo_mu_);
    swo_stats_ = {};
    swo_pending_.clear();
    itm_ = {};
}

void LinkTab::link_open() {
    {
        std::lock_guard lock(mu_);
        if (state_ == kGone) gap_end(wall_ns());
        else status_end({});
        state_ = kOpen;
    }
    if (sysview()) sysview_start();
    if (told) told();
}

// SystemView's host commands (SEGGER_SYSVIEW_Int.h): 1 start, 2 stop, 4 the
// task list, 5 the system's description; down the channel's own down-buffer.
void LinkTab::sysview_start() {
    if (spec_.pushed || !spec_.plan.file.empty()) {  // (no link of its own made: one pushed to it, a file)
        if (link_) link_->send(std::string_view("\x01\x04\x05", 3));
        return;
    }
    if (!link_made_) {
        sysview_due_ = true;
        if (!link_made_ || !sysview_due_.exchange(false)) return;  // (make_link sends it)
    }
    link_->send(std::string_view("\x01\x04\x05", 3));
}

std::string LinkTab::sysview_bytes() {
    std::lock_guard lock(sv_mu_);
    return sv_bytes_;
}

std::string LinkTab::sysview_summary() {
    std::lock_guard lock(sv_mu_);
    return sv_dec_.summary();
}

void LinkTab::sysview_restart() {
    {
        std::lock_guard lock(sv_mu_);
        sv_bytes_.clear();
        sv_dec_ = SysviewDecoder(false);
        sv_full_ = false;
    }
    if (link_) link_->send(std::string_view("\x02", 1));
    sysview_start();
}

void LinkTab::link_closed(const std::string& why) {
    const std::string where = spec_.pushed || !spec_.plan.file.empty() ? std::string()
                              : spec_.plan.listen                      ? "waiting for a connection on " + std::to_string(spec_.plan.port)
                                                                       : "trying " + LoopbackEnd{spec_.host, spec_.plan.port}.text();
    bool was_open;
    {
        std::lock_guard lock(mu_);
        was_open = state_ == kOpen;
    }
    if (was_open) scan_gone();  // (a line cut short is none; a dump it was in is over)
    {
        std::lock_guard lock(mu_);
        if (was_open) {
            state_ = kGone;
            gap_begin(why, wall_ns(), where);
        } else if (state_ == kGone) {
            // (Still gone, tried again: its line says what it waits for already.)
        } else if (why.starts_with("waiting for")) {
            waiting_ = why;
            status("[" + why + "]");
        } else {
            status("[" + waiting_ + ": " + why + ", trying again]");
        }
    }
    if (told) told();
}

// ---------------------------------------------------------------- defmt

void LinkTab::defmt_feed(const char* p, size_t n) {
    {
        std::lock_guard lock(defmt_mu_);
        if (defmt_.pid < 0) return;
        defmt_in_.append(p, n);
        if (defmt_in_.size() > (16u << 20)) defmt_in_.erase(0, defmt_in_.size() - (16u << 20));  // (defmt-print not keeping up: the oldest go)
    }
    const char c = 1;
    [[maybe_unused]] const ssize_t k = ::write(defmt_wake_[1], &c, 1);
}

// defmt-print's output read a line at a time (its records, after a schema
// line), its errors kept for when it ends, and what came written to it.
void LinkTab::defmt_run(std::stop_token stop) {
    std::string out_line, err;
    char buf[65536];
    bool out_open = true, err_open = defmt_.err >= 0;
    while (!stop.stop_requested() && out_open) {
        bool pending;
        int in;
        {
            std::lock_guard lock(defmt_mu_);
            pending = !defmt_in_.empty();
            in = defmt_.in;
        }
        pollfd p[4] = {{defmt_.out, POLLIN, 0}, {err_open ? defmt_.err : -1, POLLIN, 0}, {pending ? in : -1, POLLOUT, 0}, {defmt_wake_[0], POLLIN, 0}};
        if (::poll(p, 4, 1000) < 0 && errno != EINTR) break;
        if (p[3].revents)
            while (::read(defmt_wake_[0], buf, sizeof buf) > 0) {
            }
        if (p[2].revents & (POLLOUT | POLLERR | POLLHUP)) {
            std::lock_guard lock(defmt_mu_);
            const ssize_t k = ::write(defmt_.in, defmt_in_.data(), defmt_in_.size());
            if (k > 0) defmt_in_.erase(0, static_cast<size_t>(k));
            else if (k < 0 && errno != EAGAIN && errno != EINTR) defmt_in_.clear();
        }
        if (p[1].revents) {
            const ssize_t k = ::read(defmt_.err, buf, sizeof buf);
            if (k > 0) {
                err.append(buf, static_cast<size_t>(k));
                if (err.size() > 8192) err.erase(0, err.size() - 8192);
            } else if (k == 0 || (errno != EAGAIN && errno != EINTR)) {
                err_open = false;
            }
        }
        if (p[0].revents) {
            const ssize_t k = ::read(defmt_.out, buf, sizeof buf);
            if (k > 0) {
                out_line.append(buf, static_cast<size_t>(k));
                size_t at = 0;
                for (size_t nl; (nl = out_line.find('\n', at)) != std::string::npos; at = nl + 1) {
                    DefmtRecord r;
                    int schema = 0;
                    if (defmt_parse(std::string_view(out_line).substr(at, nl - at), &r, &schema)) {
                        defmt_record(r);
                    } else if (std::string_view(out_line).substr(at, nl - at).starts_with("(HOST) malformed frame skipped")) {
                        // (Cut short, as part of it was never written. Before the first whole one: joined in the middle of it.)
                        std::lock_guard lock(mu_);
                        if (!records_.empty()) lose({wall_ns(), 0, 1, StreamLoss::kFrames, StreamLoss::kAtLeast, "defmt-print met one cut short"}, false);
                    } else if (schema) {
                        schema_ = schema;
                        if (schema != 1) {
                            std::lock_guard lock(mu_);
                            say("defmt-print speaks its JSON schema " + std::to_string(schema) + "; blit reads schema 1", 1);
                        }
                    }
                }
                out_line.erase(0, at);
            } else if (k == 0 || (errno != EAGAIN && errno != EINTR)) {
                out_open = false;
            }
        }
    }
    if (stop.stop_requested()) return;
    // It ended: why, from the last line of its errors (a defmt version it
    // does not read, an ELF with no .defmt), on the tab and said.
    for (int waited = 0; waited < 500 && err_open; waited += 20) {
        const ssize_t k = ::read(defmt_.err, buf, sizeof buf);
        if (k > 0) err.append(buf, static_cast<size_t>(k));
        else if (k == 0 || errno != EAGAIN) break;
        else ::usleep(20'000);
    }
    while (!err.empty() && (err.back() == '\n' || err.back() == '\r' || err.back() == ' ')) err.pop_back();
    std::string last = err.substr(err.rfind('\n') == std::string::npos ? 0 : err.rfind('\n') + 1);
    std::string why = "defmt-print ended" + (last.empty() ? std::string() : ": " + last);
    {
        std::lock_guard lock(mu_);
        say(why, 1);
        note("[" + why + "]", wall_ns());
    }
    {
        std::lock_guard lock(defmt_mu_);
        spawn_end(defmt_);
    }
    if (told) told();
}

void LinkTab::defmt_record(const DefmtRecord& r) {
    if (r.host_ns && !r.target_ts.empty()) {  // (the target's time beside the host's: the board's clock, for the time bus)
        std::lock_guard lock(clock_mu_);
        clock_track_add(clock_, r.target_ts, static_cast<i64>(r.host_ns));
    }
    std::lock_guard order(order_);
    std::string line;
    u64 ns;
    {
        std::lock_guard lock(mu_);
        records_.push_back(r);
        if (records_.size() > kRecordsMost) records_.pop_front();
        if (r.level && r.level < lowest_) return;
        line = defmt_line(r);
        ns = r.host_ns ? r.host_ns : wall_ns();
    }
    // (Its line looked at for crashes and logged, as any stream's.)
    take(line.data(), line.size(), ns);
    if (told) told();
}

void LinkTab::set_level(int lowest) {
    std::lock_guard order(order_);
    std::lock_guard lock(mu_);
    if (lowest < 1 || lowest > 5 || lowest == lowest_) return;
    lowest_ = lowest;
    forget();
    for (const DefmtRecord& r : records_) {
        if (r.level && r.level < lowest_) continue;
        const std::string line = defmt_line(r);
        take_quiet(line.data(), line.size(), r.host_ns ? r.host_ns : wall_ns());
    }
}

int LinkTab::level() {
    std::lock_guard lock(mu_);
    return lowest_;
}

}  // namespace blit
