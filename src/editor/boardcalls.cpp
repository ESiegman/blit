#include "boardcalls.hpp"

#include <fcntl.h>
#include <poll.h>
#include <sys/socket.h>
#include <sys/stat.h>
#include <sys/un.h>
#include <unistd.h>

#include <algorithm>
#include <atomic>
#include <cerrno>
#include <cmath>
#include <cstdio>
#include <cstdlib>
#include <cstring>
#include <ctime>
#include <deque>
#include <filesystem>
#include <mutex>
#include <optional>
#include <thread>
#include <utility>

#include "embcheck.hpp"
#include "json.hpp"
#include "process.hpp"

namespace blit {

namespace {

constexpr u64 kMs = 1'000'000;
constexpr size_t kMost = 1u << 16;  // a message of the logic's (blit_host.c's MOST)

std::string hex(std::string_view b) {
    static constexpr char kDigits[] = "0123456789abcdef";
    std::string s;
    s.reserve(b.size() * 2);
    for (const char c : b) s += kDigits[static_cast<u8>(c) >> 4], s += kDigits[static_cast<u8>(c) & 15];
    return s;
}

std::string now_text() {
    const std::time_t t = std::time(nullptr);
    std::tm at{};
    localtime_r(&t, &at);
    char b[32];
    return std::string(b, std::strftime(b, sizeof b, "%Y-%m-%d %H:%M", &at));
}

std::string cut(std::string s, size_t most) {
    if (s.size() <= most) return s;
    s.resize(most);
    return s + "...";
}

}  // namespace

// ---------------------------------------------------------------- a recording

std::string call_recording_head(const CallRecording& r) {
    json::Writer w;
    w.begin_object().member("blit calls", 1).member("name", r.name).member("link", r.link).member("when", r.when);
    w.member("base_us", r.cost.base_us).member("byte_us", r.cost.byte_us).key("functions").begin_array();
    for (const HwFunction& f : r.functions) w.value(f.text());
    w.end_array().end_object();
    return w.out + "\n";
}

std::string call_recording_line(const CallMade& c) {
    std::string s = "[";
    s += std::to_string(c.at_us) + "," + std::to_string(c.took_us) + "," + std::to_string(c.call) + ",\"" + hex(c.asked) + "\",\"" + hex(c.told) + "\"]\n";
    return s;
}

bool call_recording_read(std::string_view text, CallRecording* out, std::string* why) {
    *out = {};
    size_t line = 0;
    while (!text.empty()) {
        const size_t end = text.find('\n');
        const std::string_view row = text.substr(0, end);
        const bool whole = end != std::string_view::npos;
        text.remove_prefix(whole ? end + 1 : text.size());
        ++line;
        if (row.empty()) continue;
        json::Doc doc;
        const bool read = doc.parse(std::string(row));
        const json::Value v = doc.root();
        if (line == 1) {
            if (!read || !v["blit calls"].is_number()) return *why = "it is no recording of a board's calls", false;
            if (v["blit calls"].integer() != 1) return *why = "it was made by a newer blit", false;
            out->name = v["name"].str(), out->link = v["link"].str(), out->when = v["when"].str();
            out->cost = {v["base_us"].number(), v["byte_us"].number()};
            for (const json::Value t : v["functions"]) {
                HwFunction f;
                if (!hw_function_read(t.str(), &f)) return *why = "it has a function that cannot be read: " + std::string(t.str()), false;
                out->functions.push_back(std::move(f));
            }
            continue;
        }
        if (!read && !whole) break;  // (the last line of a recording that was cut off as it was written)
        CallMade c;
        const i64 which = v.at(2).integer(-1);
        const auto bytes = [](json::Value t, std::string* b) { return t.is_string() && (t.str().empty() || hex_bytes(t.str(), b)); };
        if (!read || v.size() != 5 || which < 0 || which >= static_cast<i64>(out->functions.size()) || !bytes(v.at(3), &c.asked) || !bytes(v.at(4), &c.told))
            return *why = "line " + std::to_string(line) + " is no call of a recording's", false;
        c.at_us = static_cast<u64>(v.at(0).integer()), c.took_us = static_cast<u32>(v.at(1).integer()), c.call = static_cast<u32>(which);
        out->calls.push_back(std::move(c));
    }
    if (!line) return *why = "it is empty", false;
    return true;
}

// ---------------------------------------------------------------- a replay

CallReplay::CallReplay(std::shared_ptr<const CallRecording> r) : r_(std::move(r)) {
    for (size_t i = 0; i < r_->functions.size(); ++i) by_text_.emplace(r_->functions[i].text(), static_cast<u32>(i));
}

bool CallReplay::answer(const HwFunction& f, std::string_view asked, CallMade* made) {
    constexpr size_t kAhead = 64;  // (calls the logic no longer makes are stepped over, this many at most)
    ++made_;
    const auto n = by_text_.find(f.text());
    const std::vector<CallMade>& all = r_->calls;
    const auto is = [&](size_t i) { return all[i].call == n->second && all[i].asked == asked; };
    const auto give = [&](size_t i, bool step) {
        *made = all[i];
        if (step) next_ = i + 1;
        return true;
    };
    if (n != by_text_.end() && next_ < all.size() && is(next_)) return give(next_, true);
    ++apart_;
    if (first_.empty()) {
        first_ = "call " + std::to_string(made_) + " is " + f.name + "(" + cut(hw_asked_text(f, asked), 120) + "), and the recording ";
        if (next_ < all.size()) first_ += "has " + r_->functions[all[next_].call].name + "(" + cut(hw_asked_text(r_->functions[all[next_].call], all[next_].asked), 120) + ")";
        else first_ += "ends there";
    }
    if (n == by_text_.end()) return false;
    for (size_t i = next_; i < std::min(all.size(), next_ + kAhead); ++i)
        if (is(i)) return give(i, true), made->apart = true, true;
    // (The nearest one before, then any after; and with other arguments, the function's last answer.)
    for (size_t i = next_; i-- > 0;)
        if (is(i)) return give(i, false), made->apart = true, true;
    for (size_t i = next_; i < all.size(); ++i)
        if (is(i)) return give(i, false), made->apart = true, true;
    for (size_t i = std::min(next_ + kAhead, all.size()); i-- > 0;)
        if (all[i].call == n->second && all[i].asked.size() == asked.size()) return give(i, false), made->asked = asked, made->apart = true, true;
    return false;
}

// ---------------------------------------------------------------- the times

void CallTally::add(const CallMade& c, double limit_us) {
    if (last.size() < kCallTallyLast) last.push_back(c.took_us);
    else last[made % kCallTallyLast] = c.took_us;
    ++made;
    if (c.took_us > limit_us) ++late;
    bytes += c.asked.size() + c.told.size();
    total_us += c.took_us;
    worst_us = std::max(worst_us, c.took_us);
}

u32 CallTally::typical_us() const {
    if (last.empty()) return 0;
    std::vector<u32> v = last;
    const auto mid = v.begin() + static_cast<std::ptrdiff_t>(v.size() / 2);
    std::nth_element(v.begin(), mid, v.end());
    return *mid;
}

double CallLimits::of(std::string_view function) const {
    const auto i = own_us.find(function);
    return i == own_us.end() ? all_us : i->second;
}

std::string call_time(double us) {
    char b[48];
    if (us < 999.5) std::snprintf(b, sizeof b, "%.0f us", us);
    else if (us < 999'500) std::snprintf(b, sizeof b, us < 99'950 ? "%.2f ms" : "%.0f ms", us / 1000);
    else std::snprintf(b, sizeof b, "%.2f s", us / 1e6);
    return b;
}

void calls_text(ChipText* out, const CallsShown& s) {
    static const std::vector<HwFunction> kNone;
    static const std::vector<CallTally> kNoTallies;
    static const std::vector<CallMade> kNoCalls;
    const auto& fs = s.functions ? *s.functions : kNone;
    const auto& ts = s.tallies ? *s.tallies : kNoTallies;
    const auto& cs = s.calls ? *s.calls : kNoCalls;
    out->put(s.title, 3);
    out->end();
    for (const std::string& n : s.notes) out->put(n, 4), out->end();
    out->end();
    size_t wide = 8;
    for (const HwFunction& f : fs) wide = std::max(wide, f.name.size());
    wide = std::min<size_t>(wide, 40) + 2;
    const auto right = [&](std::string_view text, size_t to, u8 style) {
        out->to(to - std::min(to, text.size()));
        out->put(text, style);
    };
    out->put("Function", 4);
    right("Calls", wide + 8, 4);
    right("Typical", wide + 19, 4);
    right("Worst", wide + 30, 4);
    right("Limit", wide + 41, 4);
    out->end();
    for (size_t i = 0; i < fs.size(); ++i) {
        const HwFunction& f = fs[i];
        const CallTally t = i < ts.size() ? ts[i] : CallTally{};
        const double limit = s.limits.of(f.name);
        const double link = s.cost.of(t.made ? static_cast<double>(t.bytes) / static_cast<double>(t.made) : 0);
        const bool slow = s.measured && link > limit;
        const u8 plain = t.made ? 0 : 4;
        out->put(cut(f.name, 37), s.only == static_cast<i64>(i) ? 3 : plain);
        right(std::to_string(t.made), wide + 8, plain);
        right(t.made ? call_time(t.typical_us()) : "-", wide + 19, t.made && t.typical_us() > limit ? 5 : plain);
        right(t.made ? call_time(t.worst_us) : "-", wide + 30, t.made && t.worst_us > limit ? 5 : plain);
        right(call_time(limit), wide + 41, 4);
        if (slow) out->put("  too slow for this link, which takes " + call_time(link) + " by itself", 5);
        else if (t.late) out->put("  over its limit " + (t.late == t.made ? std::string(t.made == 1 ? "the one time" : "each time") : std::to_string(t.late) + " of " + std::to_string(t.made) + " times"), 5);
        out->end({static_cast<i64>(i), 0});
    }
    out->end();
    if (s.only >= 0 && s.only < static_cast<i64>(fs.size())) out->put("Calls of " + fs[static_cast<size_t>(s.only)].name + ", the latest first", 3);
    else out->put("Calls, the latest first", 3);
    if (s.made > cs.size()) out->put("  (the last " + std::to_string(cs.size()) + " of " + std::to_string(s.made) + ")", 4);
    out->end();
    for (size_t k = cs.size(); k-- > 0;) {
        const CallMade& c = cs[k];
        if (c.call >= fs.size() || (s.only >= 0 && static_cast<i64>(c.call) != s.only)) continue;
        const HwFunction& f = fs[c.call];
        char at[32];
        std::snprintf(at, sizeof at, "%10.4f s", static_cast<double>(c.at_us) / 1e6);
        out->put(at, 4);
        right(call_time(c.took_us), 23, c.took_us > s.limits.of(f.name) ? 5 : 4);
        out->put("  " + f.name + "(" + cut(hw_asked_text(f, c.asked), 160) + ")");
        const std::string told = cut(hw_told_text(f, c.asked, c.told), 240);
        if (!told.empty()) out->put(" = " + told);
        if (c.apart) out->put("  not the recording's next call", 5);
        out->end({static_cast<i64>(c.call), 1});
    }
}

// ---------------------------------------------------------------- the broker

struct CallBroker::Shared {
    CallsSpec spec;
    std::unique_ptr<CallLink> board;
    std::string dir, path;  // the socket's
    u32 newest = 0;         // (the main thread's) the last layer it was given
    std::atomic<bool> stop{false};
    int wake[2] = {-1, -1};
    int listener = -1;

    mutable std::mutex mu;
    Look look;
    std::deque<CallMade> latest;
    std::optional<HwLayer> next;  // a layer to go on with

    // The thread's:
    HwLayer layer;
    std::vector<std::string> texts;
    u32 number = 0;
    int client = -1;
    bool greeted = false;  // (its first message answered)
    std::string hello;     // (one that waits for the board)
    bool fresh = false;    // (something changed that is not told yet)
    u64 said_at = 0;
    u64 hello_since = 0;
    bool ready = false;
    u32 room = 0;
    u64 again_at = 0;
    u64 began = 0;
    std::FILE* file = nullptr;
    u64 kept = 0;
    std::optional<CallReplay> replay;

    ~Shared() {
        for (const int fd : {wake[0], wake[1], listener, client})
            if (fd >= 0) ::close(fd);
        if (file) std::fclose(file);
    }

    // (Ten times a second at most, for a logic that makes thousands of calls.)
    void news() {
        fresh = true;
        flush();
    }
    void flush() {
        const u64 now = now_ns();
        if (!fresh || stop || now < said_at + 100 * kMs) return;
        fresh = false, said_at = now;
        if (spec.notify) spec.notify();
    }
    template <class F>
    void change(F f) {
        {
            const std::lock_guard l(mu);
            f(look);
        }
        news();
    }

    // Where the logic finds blit.
    bool listen(std::string* why) {
        const char* tmp = std::getenv("TMPDIR");
        std::string base = tmp && *tmp ? tmp : "/tmp";
        while (base.size() > 1 && base.back() == '/') base.pop_back();
        sockaddr_un a{};
        const std::string name = "/blit-calls-XXXXXX";
        if (base.size() + name.size() + 7 >= sizeof a.sun_path) base = "/tmp";  // (a socket's path has little room)
        // (A folder of our own: no one else on this machine reaches the board by it.)
        dir = base + name;
        if (!::mkdtemp(dir.data())) return *why = std::string("no folder for the logic's socket: ") + std::strerror(errno), dir.clear(), false;
        path = dir + "/calls";
        a.sun_family = AF_UNIX;
        std::memcpy(a.sun_path, path.c_str(), path.size() + 1);
        listener = ::socket(AF_UNIX, SOCK_STREAM, 0);
        if (listener < 0 || ::bind(listener, reinterpret_cast<const sockaddr*>(&a), sizeof a) != 0 || ::listen(listener, 4) != 0)
            return *why = std::string("no socket for the logic: ") + std::strerror(errno), false;
        own(listener);
        std::FILE* f = std::fopen((spec.folder + "/link").c_str(), "w");
        if (!f) return *why = "cannot write " + spec.folder + "/link: " + std::strerror(errno), false;
        const bool ok = std::fputs(path.c_str(), f) >= 0;
        if (std::fclose(f) != 0 || !ok) return *why = "cannot write " + spec.folder + "/link", false;
        return true;
    }
    static void own(int fd) {
        ::fcntl(fd, F_SETFD, FD_CLOEXEC);
        ::fcntl(fd, F_SETFL, ::fcntl(fd, F_GETFL) | O_NONBLOCK);
#ifdef SO_NOSIGPIPE
        const int on = 1;
        ::setsockopt(fd, SOL_SOCKET, SO_NOSIGPIPE, &on, sizeof on);
#endif
    }

    // The whole of it read or written, however long the logic takes (it may be stopped in a debugger).
    bool whole(char* p, size_t n, bool writing) {
#ifdef MSG_NOSIGNAL
        constexpr int kFlags = MSG_NOSIGNAL;
#else
        constexpr int kFlags = 0;
#endif
        while (n) {
            const ssize_t k = writing ? ::send(client, p, n, kFlags) : ::recv(client, p, n, 0);
            if (k > 0) {
                p += k, n -= static_cast<size_t>(k);
                continue;
            }
            if (k == 0 || (errno != EAGAIN && errno != EINTR) || stop) return false;
            pollfd f{client, static_cast<short>(writing ? POLLOUT : POLLIN), 0};
            ::poll(&f, 1, 100);
        }
        return true;
    }
    bool reply(std::string_view body, bool wrong) {
        std::string s;
        for (const u32 v : {static_cast<u32>(body.size()), static_cast<u32>(wrong)})
            for (int i = 0; i < 4; ++i) s += static_cast<char>(v >> (8 * i));
        s += body;
        return whole(s.data(), s.size(), true);
    }
    void end_client() {
        if (client < 0) return;
        ::close(client);
        client = -1, greeted = false, hello.clear();
        if (file) std::fclose(file), file = nullptr;
        change([&](Look& l) {
            l.running = false;
            if (replay) l.left = replay->left();
        });
    }
    // The logic told why a call cannot be made: it says so and ends.
    void refuse(const std::string& why) {
        change([&](Look& l) { l.failed = why; });
        (void)reply(why, true);
        end_client();
    }

    void take_layer(HwLayer l) {
        layer = std::move(l);
        number = layer.number();
        ready = false;
        texts.clear();
        for (const HwFunction& f : layer.calls) texts.push_back(f.text());
        change([&](Look& k) {
            k.functions = layer.calls, k.tallies.assign(layer.calls.size(), {}), k.calls.clear(), k.made = 0;
            latest.clear();
        });
    }

    // The board's program asked what it is, and the link measured.
    bool meet() {
        const auto not_yet = [&](State state, const std::string& why) {
            change([&](Look& l) { l.state = state, l.why = why; });
            again_at = now_ns() + 1000 * kMs;
            return false;
        };
        std::string told_, why;
        if (!board->ask(std::string(1, '\0'), &told_, &why, std::min(spec.answer_ms, 2000), stop)) return not_yet(board->held() ? kReaching : kGone, why);
        (void)board->opened_again();  // (whatever is there now is what answered)
        size_t at = 1;
        u64 theirs = 0, bytes = 0, pointer = 0;
        if (told_.empty() || told_[0] || !hw_get_u(told_, &at, &theirs) || !hw_get_u(told_, &at, &bytes) || !hw_get_u(told_, &at, &pointer))
            return not_yet(kReaching, "the board answers, but not as blit's program there would");
        if (theirs != number) return not_yet(kOther, "the board's program was built with another hardware header than the logic: build and flash it");
        room = static_cast<u32>(bytes);
        // (The quickest of a few each: what is left is the link's own.)
        const size_t some = std::min<size_t>(128, room > 32 ? room - 16 : 16);
        double none_us = 1e12, some_us = 1e12;
        for (int i = 0; i < 8; ++i) {
            const bool with = i % 2;
            const u64 from = now_ns();
            if (!board->ask(std::string(1, '\1') + std::string(with ? some : 0, '\x55'), &told_, &why, spec.answer_ms, stop)) return not_yet(board->held() ? kReaching : kGone, why);
            double& best = with ? some_us : none_us;
            best = std::min(best, static_cast<double>(now_ns() - from) / 1000);
        }
        ready = true;
        change([&](Look& l) {
            l.state = kReady, l.why.clear(), l.measured = true;
            l.cost = {none_us, std::max(0.0, some_us - none_us) / static_cast<double>(2 * some)};
        });
        return true;
    }

    void begin_run(u32 pid) {
        began = now_ns();
        CallRecording r;
        r.name = spec.name, r.link = spec.link, r.when = now_text(), r.functions = layer.calls;
        change([&](Look& l) {
            l.running = true, l.pid = pid, ++l.runs, l.made = 0, l.failed.clear(), l.unkept.clear(), l.first_apart.clear(), l.apart = l.left = 0;
            l.tallies.assign(layer.calls.size(), {}), latest.clear();
            r.cost = l.cost;
        });
        kept = 0;
        if (spec.replay) return replay.emplace(spec.replay), void();
        // (The run before stays beside it, for as long as a run: what is to be kept is copied.)
        std::error_code ec;
        const std::string last = spec.folder + "/last.calls";
        std::filesystem::rename(last, spec.folder + "/previous.calls", ec);
        file = std::fopen(last.c_str(), "w");
        if (!file) return change([&](Look& l) { l.unkept = "the calls are not recorded: " + last + ": " + std::strerror(errno); });
        ::fcntl(::fileno(file), F_SETFD, FD_CLOEXEC);
        const std::string head = call_recording_head(r);
        std::fwrite(head.data(), 1, head.size(), file);
    }

    void made(CallMade c) {
        if (file) {
            const std::string line = call_recording_line(c);
            const bool ok = std::fwrite(line.data(), 1, line.size(), file) == line.size();
            if (!ok || ++kept == kCallsKept) {
                std::fclose(std::exchange(file, nullptr));
                change([&](Look& l) { l.unkept = ok ? "the recording has this run's first " + std::to_string(kCallsKept) + " calls" : "the recording ends early: the disk is full"; });
            }
        }
        change([&](Look& l) {
            // (A replay's times are the board's, when it was recorded: nothing here is late.)
            if (c.call < l.tallies.size()) l.tallies[c.call].add(c, spec.limits.of(layer.calls[c.call].name));
            ++l.made;
            if (replay) l.apart = replay->apart(), l.left = replay->left(), l.first_apart = replay->first_apart();
            latest.push_back(std::move(c));
            if (latest.size() > kCallsLooked) latest.pop_front();
        });
    }

    std::string status(u8 s) const {
        switch (s) {
            case 1: return "the board's program does not have it: build and flash it";
            case 2: return "it takes more bytes than the board's program has room for (BLIT_BOARD_ROOM, " + std::to_string(room) + " there)";
            case 4: return "it was given a number that does not fit its type on the board";
            default: return "the board could not read what was asked (is its program built from the same header?)";
        }
    }

    // One of the logic's calls, from its message to its answer.
    void call(u32 which, std::string asked) {
        if (!which || which > layer.calls.size()) return refuse("the program asks for a call its header does not have: build it again");
        CallMade c;
        c.call = which - 1, c.asked = std::move(asked);
        const HwFunction& f = layer.calls[c.call];
        const u64 from = now_ns();
        flush();
        c.at_us = (from - began) / 1000;
        if (replay) {
            const u64 at = c.at_us;
            const std::string was = c.asked;
            if (!replay->answer(f, c.asked, &c)) {
                change([&](Look& l) { l.apart = replay->apart(), l.first_apart = replay->first_apart(); });
                return refuse("the recording has no such call to answer it with");
            }
            c.at_us = at, c.call = which - 1, c.asked = was;
        } else {
            std::string why, told_, body;
            hw_put_u(&body, which + 1);
            body += c.asked;
            board->rest();
            if (board->opened_again()) ready = false;  // (it was let go of: another program may be there)
            for (const u64 until = now_ns() + static_cast<u64>(spec.answer_ms) * kMs; !ready;) {
                if (meet()) break;
                if (now_ns() > until || stop || look_state() != kReaching) return refuse(look_why());
                ::poll(nullptr, 0, 50);
            }
            if (body.size() + 1 > room) return refuse(status(2));
            const u64 sent = now_ns();
            if (!board->ask(body, &told_, &why, spec.answer_ms, stop)) {
                ready = false;
                change([&](Look& l) { l.state = board->held() ? kReaching : kGone, l.why = why; });
                return refuse(why + (board->held() ? " (waited " + call_time(spec.answer_ms * 1000.0) + ")" : ""));
            }
            if (told_.empty() || told_[0]) return refuse(status(told_.empty() ? 3 : static_cast<u8>(told_[0])));
            c.took_us = static_cast<u32>(std::min<u64>((now_ns() - sent) / 1000, ~0u));
            c.told = told_.substr(1);
        }
        const bool ok = reply(c.told, false);
        made(std::move(c));
        if (!ok) end_client();
    }
    State look_state() const {
        const std::lock_guard l(mu);
        return look.state;
    }
    std::string look_why() const {
        const std::lock_guard l(mu);
        return look.why;
    }

    // The first message: which layer the program was built with, and its process.
    void greet() {
        const auto word = [&](size_t i) {
            u32 v = 0;
            for (size_t k = 0; k < 4; ++k) v |= static_cast<u32>(static_cast<u8>(hello[i + k])) << (8 * k);
            return v;
        };
        if (hello.size() != 8) return refuse("this program was built by another blit: build it again");
        if (word(0) != number) return refuse("this program was built with another hardware header than the one read last: build it again");
        if (!spec.replay && !ready) {
            const State st = look_state();
            if (st == kOther || st == kGone || now_ns() - hello_since > static_cast<u64>(spec.answer_ms) * kMs) refuse(look_why());
            return;  // (else it waits)
        }
        const u32 pid = word(4);
        hello.clear();
        greeted = true;
        begin_run(pid);
        if (!reply({}, false)) end_client();
    }

    void message() {
        std::string head(8, '\0');
        if (!whole(head.data(), 8, false)) return end_client();
        const auto word = [&](size_t i) {
            u32 v = 0;
            for (size_t k = 0; k < 4; ++k) v |= static_cast<u32>(static_cast<u8>(head[i + k])) << (8 * k);
            return v;
        };
        const u32 n = word(0), which = word(4);
        if (n > kMost) return end_client();
        std::string body(n, '\0');
        if (!whole(body.data(), n, false)) return end_client();
        if (greeted) return call(which, std::move(body));
        if (which) return refuse("this program was built by another blit: build it again");
        hello = std::move(body), hello_since = now_ns();
        greet();
    }

    void run() {
        if (spec.replay) change([](Look& l) { l.state = kReady; });
        while (!stop) {
            std::optional<HwLayer> l;
            {
                const std::lock_guard g(mu);
                l.swap(next);
            }
            if (l) take_layer(std::move(*l));
            if (board) {
                board->rest();
                if (board->opened_again()) ready = false, again_at = 0;
                if (!ready && now_ns() >= again_at) (void)meet();
            }
            if (client >= 0 && !hello.empty()) greet();
            pollfd f[3] = {{wake[0], POLLIN, 0}, {listener, POLLIN, 0}, {client, POLLIN, 0}};
            flush();
            const int n = ::poll(f, client >= 0 && hello.empty() ? 3 : 2, 50);
            if (n <= 0) {
                if (file) std::fflush(file);
                continue;
            }
            if (f[0].revents) {
                char b[64];
                while (::read(wake[0], b, sizeof b) > 0) {}
            }
            if (f[1].revents) {
                if (const int fd = ::accept(listener, nullptr, nullptr); fd >= 0) {
                    own(fd);
                    end_client();  // (the latest program is the one that has the board)
                    client = fd;
                    continue;
                }
            }
            if (client >= 0 && hello.empty() && f[2].revents) message();
        }
        end_client();
        board.reset();
    }
};

CallBroker::CallBroker(CallsSpec spec) : s_(std::make_shared<Shared>()) {
    s_->spec = std::move(spec);
    s_->board = std::move(s_->spec.board);
    std::string why;
    if (!s_->listen(&why)) {
        s_->look.state = kGone, s_->look.why = why;
        return;
    }
    if (pipe_cloexec(s_->wake)) {
        ::fcntl(s_->wake[0], F_SETFL, ::fcntl(s_->wake[0], F_GETFL) | O_NONBLOCK);
        ::fcntl(s_->wake[1], F_SETFL, ::fcntl(s_->wake[1], F_GETFL) | O_NONBLOCK);
    }
    s_->newest = s_->spec.layer.number();
    s_->take_layer(std::move(s_->spec.layer));
    std::thread([s = s_] { s->run(); }).detach();
}

CallBroker::~CallBroker() {
    s_->stop = true;
    if (s_->wake[1] >= 0) (void)!::write(s_->wake[1], "x", 1);
    if (!s_->path.empty()) ::unlink(s_->path.c_str());
    if (!s_->dir.empty()) ::rmdir(s_->dir.c_str());
    ::unlink((s_->spec.folder + "/link").c_str());
}

void CallBroker::layer(const HwLayer& l) {
    if (l.number() == s_->newest) return;
    s_->newest = l.number();
    {
        const std::lock_guard g(s_->mu);
        s_->next = l;
    }
    if (s_->wake[1] >= 0) (void)!::write(s_->wake[1], "x", 1);
}

CallBroker::Look CallBroker::look() const {
    const std::lock_guard g(s_->mu);
    Look l = s_->look;
    l.calls.assign(s_->latest.begin(), s_->latest.end());
    return l;
}

CallLink* CallBroker::board() const { return s_->board.get(); }

}  // namespace blit
