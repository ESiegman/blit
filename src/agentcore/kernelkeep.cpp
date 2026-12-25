#include "kernelkeep.hpp"

#include <fcntl.h>
#include <poll.h>
#include <signal.h>
#include <sys/wait.h>
#include <unistd.h>
#if defined(__linux__)
#include <sys/prctl.h>
#endif

#include <algorithm>
#include <cerrno>
#include <cstdio>
#include <cstring>
#include <ctime>
#include <deque>
#include <memory>
#include <optional>

#include "pty.hpp"
#include "treemem.hpp"

namespace blit {

namespace {

constexpr int kTidyMs = 60'000;            // its socket's name looked at this often
constexpr u64 kMs = 1'000'000ull;
constexpr u64 kAloneNs = 30'000 * kMs;     // started and joined by no blit for this long: not wanted
constexpr u64 kStuckNs = 2'000 * kMs;      // a blit that takes nothing for this long does not hold the kernel up
constexpr size_t kHeldMost = 64u << 20;    // what is held of what it said
constexpr size_t kWaitsMost = 1u << 20;    // what is on its way to a blit at a time
constexpr size_t kBehindMost = 8u << 20;   // a blit this far behind: the kernel's output waits for it
constexpr u64 kLookNs = 100 * kMs;         // the memory looked at, a cell running

KeepFields fields_of(const std::map<std::string, std::string>& labels) {
    KeepFields f;
    for (const auto& [name, value] : labels) f.emplace_back("label." + name, value);
    return f;
}
void labels_from(const KeepFields& f, std::map<std::string, std::string>* labels) {
    for (const auto& [name, value] : f)
        if (name.starts_with("label.")) (*labels)[name.substr(6)] = value;
}
u64 count_of(const KeepFields& f, std::string_view name) { return static_cast<u64>(std::max<i64>(keep_number(f, name), 0)); }

bool write_all(int fd, std::string_view s) {
    while (!s.empty()) {
        const ssize_t k = ::write(fd, s.data(), s.size());
        if (k > 0) {
            s.remove_prefix(static_cast<size_t>(k));
        } else if (k < 0 && errno == EINTR) {
            continue;
        } else if (k < 0 && would_block(errno)) {
            pollfd p{fd, POLLOUT, 0};
            if (::poll(&p, 1, 10'000) <= 0) return false;
        } else {
            return false;
        }
    }
    return true;
}
std::string read_all(int fd, int ms) {
    std::string s;
    const u64 until = now_ns() + static_cast<u64>(ms) * kMs;
    char buf[4096];
    for (;;) {
        const u64 now = now_ns();
        pollfd p{fd, POLLIN, 0};
        if (now >= until || (::poll(&p, 1, static_cast<int>((until - now) / kMs) + 1) < 0 && errno != EINTR)) return s;
        if (!p.revents) continue;
        const ssize_t k = ::read(fd, buf, sizeof buf);
        if (k > 0) s.append(buf, static_cast<size_t>(k));
        else if (k == 0 || (errno != EINTR && !would_block(errno))) return s;
    }
}

}  // namespace

// ---------------------------------------------------------------- blit's side, and the agent's

std::string kernel_keep_pack(const KernelKeep& k, const std::string& id, const std::string& socket) {
    KeepFields f = fields_of(k.labels);
    f.insert(f.end(), {{"id", id}, {"socket", socket}, {"cwd", k.cwd}, {"keep", k.keep ? "1" : "0"}, {"idle", std::to_string(k.idle_s)}, {"lines", k.lines ? "1" : "0"},
                       {"begin", k.begin}, {"done", k.done}, {"stop", k.stop}, {"good", k.good}, {"bulk", k.bulk}, {"alone", k.alone}, {"greets", k.greets ? "1" : "0"}, {"measure", k.measure ? "1" : "0"}});
    for (const std::string& a : k.argv) f.emplace_back("arg", a);
    for (const std::string& e : k.env) f.emplace_back("env", e);
    for (const std::string& p : k.pass) f.emplace_back("pass", p);
    return keep_pack(f);
}

static KernelKeep keep_of(const KeepFields& f) {
    KernelKeep k;
    labels_from(f, &k.labels);
    k.cwd = keep_field(f, "cwd"), k.keep = keep_number(f, "keep") != 0, k.idle_s = count_of(f, "idle"), k.lines = keep_number(f, "lines") != 0;
    k.begin = keep_field(f, "begin"), k.done = keep_field(f, "done"), k.stop = keep_field(f, "stop"), k.good = keep_field(f, "good");
    k.bulk = keep_field(f, "bulk"), k.alone = keep_field(f, "alone"), k.greets = keep_number(f, "greets") != 0, k.measure = keep_number(f, "measure") != 0;
    for (const auto& [name, value] : f) {
        if (name == "arg") k.argv.push_back(value);
        if (name == "env") k.env.push_back(value);
        if (name == "pass") k.pass.push_back(value);
    }
    return k;
}

KernelKept kernel_kept_of(const KeepFields& f) {
    KernelKept k;
    k.id = keep_field(f, "id");
    labels_from(f, &k.labels);
    k.pid = keep_number(f, "pid"), k.keeper = keep_number(f, "keeper"), k.started = keep_number(f, "started");
    k.quiet_s = count_of(f, "quiet"), k.idle_s = count_of(f, "idle"), k.memory = count_of(f, "memory"), k.waiting = static_cast<u32>(count_of(f, "waiting"));
    k.busy = keep_number(f, "busy") != 0, k.joined = keep_number(f, "joined") != 0, k.ended = keep_number(f, "ended") != 0;
    k.status = static_cast<int>(keep_number(f, "status"));
    return k;
}

std::vector<KernelKept> kernel_kept_list(int ms) {
    std::vector<KernelKept> all;
    keep_each(keep_dir("kernels"), kKeepAsk, kKeepIs, ms, [&](const std::string& id, const KeepFields& f) {
        all.push_back(kernel_kept_of(f));
        all.back().id = id;
    });
    std::ranges::stable_sort(all, [](const KernelKept& a, const KernelKept& b) { return a.started != b.started ? a.started < b.started : a.keeper < b.keeper; });
    return all;
}

// A line each: "blit-kernel", then its fields, each a name, = and its
// value, a tab between, with what would end one written %XX.
std::string kernel_kept_text(const std::vector<KernelKept>& all) {
    std::string out;
    for (const KernelKept& k : all) {
        KeepFields f = fields_of(k.labels);
        f.insert(f.end(), {{"id", k.id}, {"pid", std::to_string(k.pid)}, {"keeper", std::to_string(k.keeper)}, {"started", std::to_string(k.started)}, {"quiet", std::to_string(k.quiet_s)},
                           {"idle", std::to_string(k.idle_s)}, {"memory", std::to_string(k.memory)}, {"waiting", std::to_string(k.waiting)}, {"busy", k.busy ? "1" : "0"},
                           {"joined", k.joined ? "1" : "0"}, {"ended", k.ended ? "1" : "0"}, {"status", std::to_string(k.status)}});
        out += "blit-kernel";
        for (const auto& [name, value] : f) {
            out += "\t" + name + "=";
            for (const char c : value) {
                const auto u = static_cast<unsigned char>(c);
                char hex[4];
                if (u < 0x20 || c == '%') std::snprintf(hex, sizeof hex, "%%%02X", u), out += hex;
                else out += c;
            }
        }
        out += "\n";
    }
    return out;
}

std::vector<KernelKept> kernel_kept_read(std::string_view text) {
    std::vector<KernelKept> all;
    for (size_t at = 0; at < text.size();) {
        const size_t nl = std::min(text.find('\n', at), text.size());
        std::string_view line = text.substr(at, nl - at);
        at = nl + 1;
        if (!line.starts_with("blit-kernel\t")) continue;  // (what a login says)
        line.remove_prefix(12);
        KeepFields f;
        while (!line.empty()) {
            const size_t tab = std::min(line.find('\t'), line.size());
            const std::string_view one = line.substr(0, tab);
            line.remove_prefix(std::min(tab + 1, line.size()));
            const size_t eq = one.find('=');
            if (eq == std::string_view::npos) continue;
            const std::string_view raw = one.substr(eq + 1);
            std::string value;
            const auto digit = [](char c) { return c >= '0' && c <= '9' ? c - '0' : c >= 'A' && c <= 'F' ? c - 'A' + 10 : -1; };
            for (size_t k = 0; k < raw.size(); ++k) {
                if (raw[k] == '%' && k + 2 < raw.size() && digit(raw[k + 1]) >= 0 && digit(raw[k + 2]) >= 0) value += static_cast<char>(digit(raw[k + 1]) * 16 + digit(raw[k + 2])), k += 2;
                else value += raw[k];
            }
            f.emplace_back(one.substr(0, eq), std::move(value));
        }
        KernelKept k = kernel_kept_of(f);
        if (keep_good_id(k.id)) all.push_back(std::move(k));
    }
    return all;
}

int kernel_keep_reach(const std::string& id) { return keep_good_id(id) ? keep_reach(keep_dir("kernels") + "/" + id) : -1; }

bool kernel_kept_end(const std::string& id) {
    const int fd = kernel_keep_reach(id);
    if (fd < 0) return false;
    const bool said = keep_put(fd, keep_message(kKeepEnd, {}));
    ::close(fd);
    return said;
}

int kernel_keep_start(const std::string& program, const KernelKeep& k, const KeepRun& run, std::string* id, std::string* why) {
    const std::string dir = keep_dir("kernels");
    if (dir.empty()) return *why = "no folder for its socket", -1;
    *id = keep_new_id();
    int in = -1, out = -1;
    if (!run({program, "--keep-kernel"}, &in, &out, why)) return -1;
    (void)write_all(in, kernel_keep_pack(k, *id, dir + "/" + *id));
    ::close(in);
    std::string said = read_all(out, 10'000);
    ::close(out);
    if (said == "ok\n")
        if (const int fd = kernel_keep_reach(*id); fd >= 0) return fd;
    while (!said.empty() && said.back() == '\n') said.pop_back();
    *why = said.empty() || said == "ok" ? "its keeper did not start" : said;
    return -1;
}

// ---------------------------------------------------------------- the keeper

namespace {

int signal_pipe[2] = {-1, -1};
extern "C" void on_keep_signal(int sig) {
    const int was = errno;
    const char c = sig == SIGCHLD ? 'c' : 't';
    (void)!::write(signal_pipe[1], &c, 1);
    errno = was;
}

struct Keeper {
    KernelKeep k;
    std::string id;
    KeepListener socket;
    Piped child;
    bool exited = false, ending = false;
    int status = 0;
    u64 last = 0;  // (when something last happened)
    i64 started = 0;
    u64 born = 0;
    bool wanted = false;  // (a blit has joined it)
    bool lost = false;    // (its socket's name cannot be made again)

    // What it holds, each with its number, which it keeps: they go up, with
    // gaps where some were let go of.
    struct Record {
        u64 seq = 0;
        u8 kind = 0;
        bool bulk = false, pass = false;
        std::string bytes;
    };
    std::deque<Record> held;
    u64 last_seq = 0;
    u64 saved_upto = 0;  // (what the file has, saved)
    size_t held_bytes = 0;

    struct Conn {
        KeepConn to;
        bool joined = false;
        u64 after = 0;   // (what it says it has had already)
        u64 given = 0;   // the last record it was given,
        u64 now_at = 0;  // and the last there was when it came: kKeepNow is next
        bool told_now = false, told_end = false;
        u64 took = 0;    // when it last took something
        int wants_ms = 0;     // it would have a kernel another blit has: how long that is given to answer,
        u64 wants_until = 0;  // till then
    };
    std::vector<std::unique_ptr<Conn>> conns;

    // Work given it, in order, not done; and what waits for it.
    struct Work {
        bool cell = false, aside = false;
        u64 seq = 0;    // its record
        u64 began = 0;  // (0: not yet)
    };
    std::deque<Work> works;
    struct Waits {
        std::string key, bytes, note;
        i64 count = 1;
        std::string packed;
    };
    std::deque<Waits> waits;
    bool went_well = true;
    std::string pending;  // for the kernel, not taken yet
    size_t pending_at = 0;
    std::string text;     // of what it wrote, a line's or a mark's beginning
    size_t given = 0;     // (not lines: how much of it is held already)

    TreeMemory memory;
    u64 before = 0, look_at = 0;

    Conn* joined() {
        for (const auto& c : conns)
            if (c->joined) return c.get();
        return nullptr;
    }

    // ------------------------------------------------ what is held

    void hold(u8 kind, std::string bytes, bool bulk = false, bool pass = false) {
        ++last_seq;
        if (pass && !joined()) return;
        held_bytes += bytes.size() + sizeof(Record);
        held.push_back({last_seq, kind, bulk, pass, std::move(bytes)});
        if (held_bytes > kHeldMost) make_room();
    }
    size_t after(u64 seq) const {  // (the first held past it)
        return static_cast<size_t>(std::ranges::upper_bound(held, seq, {}, &Record::seq) - held.begin());
    }
    template <class F>
    void let_go(F gone) {
        std::erase_if(held, [&](const Record& r) {
            if (!gone(r)) return false;
            held_bytes -= r.bytes.size() + sizeof(Record);
            return true;
        });
    }

    // The file has all up to there: what the cells before the one running printed is let go of.
    void saved(u64 upto) {
        saved_upto = std::max(saved_upto, std::min(upto, last_seq));
        const u64 before_it = std::min(saved_upto + 1, works.empty() ? last_seq + 1 : works.front().seq);
        let_go([&](const Record& r) { return r.bulk && r.seq < before_it; });
    }
    // Too much held: the oldest output goes, and says that it did.
    void make_room() {
        const size_t want = kHeldMost / 4 * 3;
        size_t left = held_bytes;
        for (Record& r : held) {
            if (left <= want) break;
            if (!r.bulk) continue;
            left -= r.bytes.size(), held_bytes -= r.bytes.size();
            r = {r.seq, kRecordGap, false, false, std::to_string(r.bytes.size())};
            held_bytes += r.bytes.size();
        }
        u64 sum = 0;  // (gaps side by side are one, the last of them)
        for (size_t i = 0; i < held.size(); ++i) {
            if (held[i].kind != kRecordGap) {
                sum = 0;
                continue;
            }
            sum += std::strtoull(held[i].bytes.c_str(), nullptr, 10);
            held_bytes -= held[i].bytes.size();
            held[i].bytes = std::to_string(sum);
            held_bytes += held[i].bytes.size();
            if (i && held[i - 1].kind == kRecordGap) held[i - 1].bulk = true;
        }
        let_go([](const Record& r) { return r.kind == kRecordGap && r.bulk; });
        while (held_bytes > kHeldMost && held.size() > 1) {  // (all of it cells and their ends: the oldest)
            held_bytes -= held.front().bytes.size() + sizeof(Record);
            held.pop_front();
        }
    }

    // ------------------------------------------------ the kernel

    void write_on() {
        while (pending_at < pending.size() && child.in >= 0) {
            const ssize_t n = ::write(child.in, pending.data() + pending_at, pending.size() - pending_at);
            if (n > 0) pending_at += static_cast<size_t>(n);
            else if (n < 0 && errno == EINTR) continue;
            else if (n < 0 && would_block(errno)) return;
            else ::close(std::exchange(child.in, -1));  // (it reads no more: its end says so)
        }
        pending.clear(), pending_at = 0;
    }
    void give(std::string bytes, i64 count, bool cell, const std::string& note, bool aside = false) {
        for (i64 i = 0; i < count; ++i) {
            const bool it = cell && i == 0;
            works.push_back({it, aside, last_seq + 1, 0});
            if (it && works.size() == 1 && k.begin.empty()) begun();
        }
        if (cell || !note.empty()) hold(kRecordAsked, note.empty() ? bytes : note);
        pending += bytes;
        write_on();
        last = now_ns();
    }

    void begun() {
        if (works.empty() || !works.front().cell) return;
        works.front().began = now_ns();
        if (!k.measure) return;
        memory.begin();
        before = memory.now();
        look_at = now_ns() + kLookNs;
    }
    void done(std::string_view how) {
        const u64 now = now_ns();
        last = now;
        went_well = k.good.empty() || how.find(k.good) != std::string_view::npos;
        if (works.empty()) return;
        const Work w = works.front();
        works.pop_front();
        if (w.cell) {
            const u64 most = k.measure ? memory.most() : 0, after = k.measure ? memory.now() : 0;
            char b[120];
            std::snprintf(b, sizeof b, "%.3f %llu %llu %llu", static_cast<double>(now - (w.began ? w.began : now)) / 1e6, static_cast<unsigned long long>(k.measure ? before : 0),
                          static_cast<unsigned long long>(most), static_cast<unsigned long long>(after));
            hold(kRecordCost, b);
        }
        if (k.begin.empty()) begun();  // (the next is its turn now)
    }

    void heard(std::string_view bytes) {
        text += bytes;
        if (k.lines) {
            size_t at = 0;
            for (size_t nl; (nl = text.find('\n', at)) != std::string::npos; at = nl + 1) {
                const std::string_view line = std::string_view(text).substr(at, nl + 1 - at);
                const auto starts = [&](const std::string& s) { return !s.empty() && line.starts_with(s); };
                if (starts(k.begin)) begun();
                const bool ends = starts(k.done);
                hold(kRecordOut, std::string(line), starts(k.bulk), std::ranges::any_of(k.pass, starts));
                if (ends) done(line.substr(k.done.size()));
            }
            text.erase(0, at);
            return;
        }
        for (;;) {
            const size_t at = text.find(k.done), shut = at == std::string::npos ? at : text.find(k.stop, at + k.done.size());
            const bool cell = !works.empty() && works.front().cell, aside = !works.empty() && works.front().aside;
            if (shut == std::string::npos) {
                if (given < text.size()) hold(kRecordOut, text.substr(given), cell && at == std::string::npos, aside);
                size_t from = at;  // (what may be a mark's beginning stays, to be looked at again)
                if (at == std::string::npos) from = text.size() - std::min(text.size(), k.done.size() - 1);
                text.erase(0, from);
                given = text.size();
                return;
            }
            const size_t upto = shut + k.stop.size();
            if (given < upto) {
                if (given < at) hold(kRecordOut, text.substr(given, at - given), cell, aside);
                const size_t from = std::max(given, at);
                hold(kRecordOut, text.substr(from, upto - from), false, aside);
            }
            const std::string how = text.substr(at + k.done.size(), shut - at - k.done.size());
            text.erase(0, upto);
            given -= std::min(given, upto);
            if (!how.empty() && how[0] >= '0' && how[0] <= '9') done(how);  // (else its own prompt, as a listing of its variables has it)
        }
    }

    // With no blit, the next cell that waits, once all it was given is done (and went well).
    void next() {
        if (waits.empty() || joined() || !works.empty() || exited || ending) return;
        if (!went_well) return waits.clear();
        const Waits w = std::move(waits.front());
        waits.pop_front();
        give(w.bytes, w.count, true, w.note);
    }

    void end() {
        ending = true;
        if (exited) return;
        ::kill(static_cast<pid_t>(-child.pid), SIGKILL);  // (its session's group: all it started that is still in it)
        ::kill(child.pid, SIGKILL);
    }

    // ------------------------------------------------ the blits

    std::string is() {
        const u64 now = now_ns();
        KeepFields f = fields_of(k.labels);
        f.insert(f.end(), {{"id", id}, {"pid", std::to_string(child.pid)}, {"keeper", std::to_string(::getpid())}, {"started", std::to_string(started)},
                           {"quiet", std::to_string((now - std::min(now, last)) / (1000 * kMs))}, {"idle", std::to_string(k.idle_s)}, {"memory", std::to_string(exited ? 0 : memory.now())},
                           {"waiting", std::to_string(waits.size())}, {"busy", works.empty() ? "0" : "1"}, {"joined", joined() ? "1" : "0"}, {"ended", exited ? "1" : "0"},
                           {"status", std::to_string(status)}, {"saved", std::to_string(saved_upto)}});
        for (const Waits& w : waits) f.emplace_back("item", w.packed);
        return keep_pack(f);
    }
    void join(Conn& c) {
        c.given = c.after;
        c.joined = wanted = true;
        c.wants_until = 0;
        c.now_at = last_seq;
        c.took = last = now_ns();
        c.to.say(kKeepJoined, is());
        waits.clear();  // (that blit's to send)
    }

    void asked(Conn& c, u8 type, std::string_view body) {
        const KeepFields f = keep_unpack(body);
        if (type == kKeepAsk) return c.to.say(kKeepIs, is());
        if (type == kKeepEnd) return end();
        if (type == kKeepJoin) {
            Conn* const has = joined();
            c.after = count_of(f, "after");
            if (!has) return join(c);
            if (has == &c) return;
            has->to.say(kKeepThere, {});
            c.wants_until = now_ns() + static_cast<u64>(std::clamp<i64>(keep_number(f, "wait"), 100, 60'000)) * kMs;
            return;
        }
        if (!c.joined) return;
        switch (type) {
            case kKeepWrite: {
                const std::string key = keep_field(f, "key");
                if (!key.empty()) std::erase_if(waits, [&](const Waits& w) { return w.key == key; });
                give(keep_field(f, "bytes"), keep_number(f, "works"), keep_number(f, "cell") != 0, keep_field(f, "note"), keep_number(f, "aside") != 0);
                break;
            }
            case kKeepWaits:
                if (keep_number(f, "clear")) waits.clear();
                for (const auto& [name, value] : f) {
                    if (name != "item") continue;
                    const KeepFields one = keep_unpack(value);
                    waits.push_back({keep_field(one, "key"), keep_field(one, "bytes"), keep_field(one, "note"), std::max<i64>(keep_number(one, "works"), 1), value});
                }
                went_well = true;
                break;
            case kKeepMark: saved(count_of(f, "upto")); break;
            case kKeepBelongs:
                k.keep = keep_number(f, "keep") != 0, k.idle_s = count_of(f, "idle");
                labels_from(f, &k.labels);
                break;
            case kKeepSignal:
                if (!exited) ::kill(static_cast<pid_t>(-child.pid), static_cast<int>(std::clamp<i64>(keep_number(f, "sig"), 1, 31)));
                break;
            case kKeepHere:
                for (const auto& o : conns)
                    if (o->wants_until) o->wants_until = 0, o->to.say(kKeepNo, keep_pack({{"why", "another blit window has it"}}));
                break;
            default: break;  // (a later blit's)
        }
    }

    // What is held, on its way to the blit that has it, a part at a time.
    void fill(Conn& c) {
        size_t at = after(c.given);
        bool passed = false;
        while (c.to.waiting() < kWaitsMost) {
            if (!c.told_now && (at == held.size() || held[at].seq > c.now_at)) c.told_now = true, c.to.say(kKeepNow, {});
            if (at == held.size()) break;
            const Record& r = held[at++];
            c.given = r.seq;
            std::string body(1, static_cast<char>(r.kind));
            for (int i = 0; i < 8; ++i) body += static_cast<char>((r.seq >> (8 * i)) & 255);
            body += r.bytes;
            c.to.say(kKeepRecord, body);
            passed = passed || r.pass;
        }
        const bool all = at == held.size();
        if (passed) let_go([&](const Record& r) { return r.pass && r.seq <= c.given; });  // (nobody else's)
        if (exited && child.out < 0 && c.told_now && !c.told_end && all) c.told_end = true, c.to.say(kKeepEnded, keep_pack({{"status", std::to_string(status)}}));
    }
    size_t behind(const Conn& c) const {
        size_t n = c.to.waiting();
        for (size_t at = after(c.given); at < held.size() && n <= kBehindMost; ++at) n += held[at].bytes.size();
        return n;
    }

    // ------------------------------------------------ its loop

    bool idle() const { return exited || (works.empty() && waits.empty()); }
    // (One that has ended, and may stay idle for ever, waits a day to be looked at.)
    u64 idle_most() const { return k.idle_s ? k.idle_s : exited ? 86'400 : 0; }

    void reap() {
        int st = 0;
        for (pid_t gone; (gone = ::waitpid(-1, &st, WNOHANG)) > 0;) {
            if (gone != child.pid) continue;  // (an orphan of its, which is this process's here)
            exited = true;
            status = WIFEXITED(st) ? WEXITSTATUS(st) : 128 + (WIFSIGNALED(st) ? WTERMSIG(st) : 0);
            last = now_ns();
        }
    }
    void read_some(int* fd, bool errors) {
        char buf[65536];
        const ssize_t n = ::read(*fd, buf, sizeof buf);
        if (n > 0) {
            last = now_ns();
            if (errors) hold(kRecordErr, std::string(buf, static_cast<size_t>(n)), true);
            else heard({buf, static_cast<size_t>(n)});
        } else if (n == 0 || (errno != EINTR && !would_block(errno))) {
            ::close(std::exchange(*fd, -1));
        }
    }

    int run() {
        for (;;) {
            next();
            Conn* has = joined();
            if (has) fill(*has);
            const u64 now = now_ns();
            // (Ended, what it started may hold its output open yet: not waited for.)
            if (exited && (ending || now - last > 500 * kMs)) {
                for (int* fd : {&child.out, &child.err})
                    if (*fd >= 0) ::close(std::exchange(*fd, -1));
                if (has) fill(*has);
            }
            if (exited && has && has->told_end && has->to.out.empty()) return 0;  // (its end was heard)
            if (!has) {
                if (exited && ending) return 0;
                if (!k.keep && (wanted || now - born >= kAloneNs)) end();
                if (idle() && !ending && (lost || (idle_most() && now - last >= idle_most() * 1000 * kMs))) end();
                if (exited && ending) return 0;
            }
            // (A blit that is there but behind: the kernel's output waits for it. One that takes nothing is not waited for.)
            const bool wait_for_it = has && behind(*has) > kBehindMost && now - has->took < kStuckNs;

            std::vector<pollfd> p;
            p.push_back({signal_pipe[0], POLLIN, 0});
            p.push_back({socket.fd, POLLIN, 0});
            p.push_back({wait_for_it ? -1 : child.out, POLLIN, 0});
            p.push_back({child.err, POLLIN, 0});
            p.push_back({pending.empty() ? -1 : child.in, POLLOUT, 0});
            constexpr size_t kFirst = 5;
            const size_t n = conns.size();
            for (const auto& c : conns) p.push_back({c->to.fd, static_cast<short>(POLLIN | (c->to.out.empty() ? 0 : POLLOUT)), 0});
            i64 wait = kTidyMs;
            const auto by = [&](u64 when) { wait = std::min<i64>(wait, when > now ? static_cast<i64>((when - now + kMs - 1) / kMs) : 0); };
            const bool looking = k.measure && !works.empty() && works.front().began && !exited;
            if (looking) by(look_at);
            if (wait_for_it) by(has->took + kStuckNs);
            if (exited && (child.out >= 0 || child.err >= 0)) by(last + 501 * kMs);
            if (!has && !k.keep && !ending) by(born + kAloneNs);
            if (!has && idle_most() && idle() && !ending) by(last + idle_most() * 1000 * kMs + kMs);
            for (const auto& c : conns)
                if (c->wants_until) by(c->wants_until);
            const int r = ::poll(p.data(), static_cast<nfds_t>(p.size()), static_cast<int>(wait));
            if (r < 0 && errno != EINTR) return end(), 1;
            if (r == 0 && wait == kTidyMs) lost = !socket.look();
            if (looking && now_ns() >= look_at) {  // (no more than a twentieth of the time spent looking)
                const u64 from = now_ns();
                memory.look();
                const u64 to = now_ns();
                look_at = to + std::max(kLookNs, (to - from) * 20);
            }
            if (r > 0 && p[0].revents) {
                char what[64];
                const ssize_t got = ::read(signal_pipe[0], what, sizeof what);
                for (ssize_t i = 0; i < got; ++i)
                    if (what[i] == 't') end();
            }
            reap();
            if (r > 0) {
                if (p[3].revents) read_some(&child.err, true);
                if (p[2].revents) read_some(&child.out, false);
                if (p[4].revents) write_on();
                for (size_t i = n; i-- > 0;) {
                    Conn& c = *conns[i];
                    const short got = p[kFirst + i].revents;
                    bool there = true;
                    if (got & (POLLIN | POLLHUP | POLLERR)) there = c.to.take([&](u8 type, std::string_view body) { asked(c, type, body); });
                    if (got & POLLOUT) c.took = now_ns();
                    if (there) there = c.to.give();
                    if (there) continue;
                    if (c.joined) {  // (its blit has gone, however it went)
                        last = now_ns();
                        if (!exited && !ending) pending += k.alone, write_on();
                    }
                    ::close(c.to.fd);
                    conns.erase(conns.begin() + static_cast<std::ptrdiff_t>(i));
                }
                if (p[1].revents & POLLIN)
                    if (const int fd = socket.accept(); fd >= 0) {
                        conns.push_back(std::make_unique<Conn>());
                        conns.back()->to.fd = fd;
                    }
            }
            // One that waits for a kernel whose blit does not answer: it is its own now.
            for (size_t i = 0; i < conns.size(); ++i) {
                Conn& c = *conns[i];
                if (!c.wants_until || (joined() && now_ns() < c.wants_until)) continue;
                std::erase_if(conns, [&](const std::unique_ptr<Conn>& o) {
                    if (!o->joined) return false;
                    ::close(o->to.fd);
                    return true;
                });
                join(c);
                break;
            }
            for (const auto& c : conns) {  // (what has been answered since)
                if (c->joined) fill(*c);
                (void)c->to.give();
            }
        }
    }
};

}  // namespace

int keep_kernel_main() {
    const std::string asked = read_all(0, 10'000);
    const KeepFields f = keep_unpack(asked);
    auto keeper = std::make_unique<Keeper>();
    KernelKeep& k = keeper->k;
    k = keep_of(f);
    keeper->id = keep_field(f, "id"), keeper->socket.path = keep_field(f, "socket");
    const auto no = [&](const std::string& why) {
        std::printf("%s\n", why.c_str());
        keeper->socket.remove();
        return 1;
    };
    if (!keep_good_id(keeper->id) || k.argv.empty() || k.done.empty() || (!k.lines && k.stop.empty())) return no("--keep-kernel is started by blit, which says what to run");
    if (::pipe(signal_pipe) != 0) return no(std::strerror(errno));
    for (const int fd : signal_pipe) ::fcntl(fd, F_SETFD, FD_CLOEXEC), keep_not_waiting(fd);
    struct sigaction sa{};
    sa.sa_handler = on_keep_signal;
    sa.sa_flags = SA_RESTART;
    for (const int sig : {SIGCHLD, SIGTERM, SIGINT}) ::sigaction(sig, &sa, nullptr);
    ::signal(SIGPIPE, SIG_IGN);
    ::signal(SIGHUP, SIG_IGN);
#if defined(__linux__)
    ::prctl(PR_SET_NAME, "blit-kernel", 0, 0, 0);
    ::prctl(PR_SET_CHILD_SUBREAPER, 1, 0, 0, 0);  // (what a program of its leaves behind stays with it: a C++ kernel goes on as another process after each cell)
#endif
    if (!keeper->socket.listen()) return no(std::string("cannot make its socket: ") + std::strerror(errno));
    std::string err;
    if (!pipe_spawn(k.argv, k.cwd, k.env, false, &keeper->child, &err, nullptr, true)) return no(err);
    keeper->memory = TreeMemory(keeper->child.pid, true);
    if (k.greets) keeper->works.push_back({});
    keeper->born = keeper->last = now_ns();
    keeper->started = static_cast<i64>(std::time(nullptr));
    std::printf("ok\n");
    std::fflush(stdout);
    if (const int null = ::open("/dev/null", O_RDWR); null >= 0) {
        for (const int fd : {0, 1, 2}) ::dup2(null, fd);
        if (null > 2) ::close(null);
    }
    (void)!::chdir("/");  // (no folder held)
    const int r = keeper->run();
    keeper->socket.remove();
    return r;
}

// ---------------------------------------------------------------- the agent's

int kernel_pump_main(const std::string& program, const KeepRun& run) {
    ::signal(SIGPIPE, SIG_IGN);
    std::string in, first;
    u8 type = 0;
    char buf[65536];
    while (!type) {  // (the first message: which kernel)
        const ssize_t n = ::read(0, buf, sizeof buf);
        if (n < 0 && errno == EINTR) continue;
        if (n < 0 && would_block(errno)) {
            pollfd p{0, POLLIN, 0};
            ::poll(&p, 1, -1);
            continue;
        }
        if (n <= 0) return 1;
        in.append(buf, static_cast<size_t>(n));
        std::string rest;
        if (!keep_messages(&in, [&](u8 t, std::string_view body) {
                if (!type) type = t, first = body;
                else rest += keep_message(t, body);
            }))
            return 1;
        in = rest + in;
    }
    const auto no = [](const std::string& why) {
        (void)write_all(1, keep_message(kKeepNo, keep_pack({{"why", why}})));
        return 1;
    };
    const KeepFields f = keep_unpack(first);
    int fd = -1;
    std::string id = keep_field(f, "id"), why = "it has ended";
    if (type == kKeepStart) {
        fd = kernel_keep_start(program, keep_of(f), run, &id, &why);
    } else if (type == kKeepJoin) {
        fd = kernel_keep_reach(id);
    } else {
        why = "not asked for a kernel";
    }
    if (fd < 0) return no(why);
    if (!keep_put(fd, keep_message(kKeepJoin, type == kKeepJoin ? first : keep_pack({{"wait", "1000"}})) + in)) return no("it has ended");
    // Then each way, as it comes, until either end goes: one that is behind holds up its own way only.
    struct Way {
        int from, to;
        std::string held;
    } ways[2] = {{0, fd, {}}, {fd, 1, {}}};
    for (const int each : {0, 1, fd}) keep_not_waiting(each);
    for (;;) {
        pollfd p[4];
        for (int k = 0; k < 2; ++k) {
            p[k * 2] = {ways[k].held.empty() ? ways[k].from : -1, POLLIN, 0};
            p[k * 2 + 1] = {ways[k].held.empty() ? -1 : ways[k].to, POLLOUT, 0};
        }
        if (::poll(p, 4, -1) < 0) {
            if (errno == EINTR) continue;
            return 1;
        }
        for (const int k : {1, 0}) {
            Way& w = ways[k];
            if (w.held.empty() && p[k * 2].revents) {
                const ssize_t n = ::read(w.from, buf, sizeof buf);
                if (n < 0 && (errno == EINTR || would_block(errno))) continue;
                if (n <= 0) return 0;
                w.held.assign(buf, static_cast<size_t>(n));
            }
            if (w.held.empty()) continue;
            const ssize_t n = ::write(w.to, w.held.data(), w.held.size());
            if (n > 0) w.held.erase(0, static_cast<size_t>(n));
            else if (n < 0 && errno != EINTR && !would_block(errno)) return 0;
        }
    }
}

int kernel_list_main() {
    const std::string s = kernel_kept_text(kernel_kept_list());
    return write_all(1, s) ? 0 : 1;
}

}  // namespace blit
