#include "dap.hpp"

#include <signal.h>
#include <unistd.h>

#include <atomic>
#include <charconv>
#include <chrono>
#include <deque>
#include <mutex>
#include <stop_token>
#include <thread>

#include "childlink.hpp"
#include "pty.hpp"
#include "rpc.hpp"
#include "threadstart.hpp"

namespace blit {

namespace {

u64 steady_ns() { return static_cast<u64>(std::chrono::duration_cast<std::chrono::nanoseconds>(std::chrono::steady_clock::now().time_since_epoch()).count()); }

// A value as JSON text for the log, no more than about `room` bytes of it
// (a readMemory's base64, a variables answer of thousands, are cut short:
// the log keeps 400 characters of a line).
void dump_short(std::string& out, json::Value v, size_t room) {
    if (out.size() >= room) return;
    switch (v.type()) {
        case json::Type::String: json::quote(out, v.str().substr(0, room - out.size())); break;
        case json::Type::Array:
        case json::Type::Object: {
            const bool object = v.type() == json::Type::Object;
            out += object ? '{' : '[';
            bool first = true;
            for (json::Value e : v) {
                if (out.size() >= room) break;
                if (!first) out += ',';
                first = false;
                if (object) {
                    json::quote(out, e.key());
                    out += ':';
                }
                dump_short(out, e, room);
            }
            out += object ? '}' : ']';
            break;
        }
        default: json::dump(out, v);
    }
}

// The commands not watched for an answer that does not come (overdue): a
// pause and an ending are waited for otherwise, and a step's or a run's
// answer is not the stop, which may take as long as the program takes.
bool watched(std::string_view command) {
    for (const char* c : {"pause", "disconnect", "terminate", "cancel", "continue", "next", "stepIn", "stepOut", "stepBack", "reverseContinue", "goto", "restart",
                          "launch", "attach", "configurationDone", "initialize"})
        if (command == c) return false;
    return true;
}

// Why a request failed: its message, or where it has none (lldb-dap's way
// with a launch it refuses) the long form, body.error.format, its {names}
// filled in from body.error.variables.
std::string failure(const json::Value& v) {
    if (const std::string_view m = v["message"].str(); !m.empty()) return std::string(m);
    const json::Value e = v["body"]["error"];
    const std::string_view format = e["format"].str();
    std::string out;
    for (size_t at = 0; at < format.size();) {
        const size_t open = format.find('{', at), close = open == std::string_view::npos ? open : format.find('}', open);
        const json::Value var = close == std::string_view::npos ? json::Value() : e["variables"][format.substr(open + 1, close - open - 1)];
        if (!var.is_string()) {  // (none, or none of that name: as written)
            const size_t to = close == std::string_view::npos ? format.size() : close + 1;
            out += format.substr(at, to - at);
            at = to;
            continue;
        }
        out += format.substr(at, open - at);
        out += var.str();
        at = close + 1;
    }
    return out;
}

}  // namespace

// The adapter's end of things, shared by the Dap (on the main thread), the
// thread that reads it, and the one that lets go of it: the Dap can go at
// once while the other two finish with it.
struct Dap::Link {
    std::function<void()> notify;
    ChildLink child;  // the adapter: a process here, or a program the agent runs there
    // On another machine: where, and what is run there (by the reader).
    std::string remote_dir;
    std::vector<std::string> argv;
    // What it has said, for poll().
    std::mutex mu;
    std::deque<Message> queue;
    std::atomic<bool> ended{false};
    std::atomic<u64> wake_at{0};  // (a steady clock's ns: the client woken then, a request's deadline; 0 none)
    std::function<void(const json::Value&)> serve;  // (an adapter that is part of blit: no process, no reader, none of the rest)
    std::jthread reader;  // (last: it is stopped and joined by end(), never by the Dap)

    void read_loop(std::stop_token stop);
    void take(std::shared_ptr<json::Doc> doc);
    void took(Message m);
    void program_wrote(std::string_view text);
    void heard(std::string_view text);
    int due();
    void send(const std::string& body);
    void end(int grace_ms, int ending_ms);
};

Dap::~Dap() { stop(); }

bool Dap::start(const std::vector<std::string>& argv, const std::string& dir, std::function<void()> notify, std::string* err, const std::vector<std::string>& env) {
    auto l = std::make_shared<Link>();
    l->notify = std::move(notify);
    std::string host, there;
    if (split_remote(dir, &host, &there)) {
        l->remote_dir = dir;  // (connected to, and started there, on the reader's thread)
        l->argv = argv;
    } else {
        ProcessSpec spec;
        spec.argv = argv;
        spec.cwd = dir;
        std::vector<std::string> whole;
        if (!env.empty()) whole = merged_env(nullptr, env), spec.env = &whole;
        if (std::string why; !l->child.start(spec, &why)) return *err = "cannot run " + argv[0] + ": " + why, false;
    }
    Link* raw = l.get();  // (alive until end() has joined the reader)
    l->reader = jthread_start([raw](std::stop_token stop) { raw->read_loop(stop); });
    link_ = std::move(l);
    return true;
}

// A message of the adapter's, for poll().
void Dap::Link::take(std::shared_ptr<json::Doc> doc) {
    const json::Value v = doc->root();
    Message m;
    m.type = std::string(v["type"].str());
    m.name = std::string(m.type == "event" ? v["event"].str() : v["command"].str());
    m.seq = v["seq"].integer();
    m.request_seq = v["request_seq"].integer();
    m.success = v["success"].boolean(true);
    m.message = m.success ? std::string(v["message"].str()) : failure(v);
    m.doc = std::move(doc);
    took(std::move(m));
}

void Dap::Link::took(Message m) {
    std::lock_guard lock(mu);
    queue.push_back(std::move(m));
}

std::function<void(std::string)> Dap::start_local(std::function<void(const json::Value&)> serve, std::function<void()> notify) {
    auto l = std::make_shared<Link>();
    l->notify = std::move(notify);
    l->serve = std::move(serve);
    link_ = l;
    return [to = std::weak_ptr<Link>(l)](std::string message) {
        const std::shared_ptr<Link> link = to.lock();
        auto doc = std::make_shared<json::Doc>();
        if (!link || link->ended || !doc->parse(std::move(message))) return;
        link->take(std::move(doc));
        if (link->notify) link->notify();
    };
}

// Text that is not a message is the program's own (gdb lets the program write
// where its messages go): it is told as output.
void Dap::Link::program_wrote(std::string_view text) {
    auto doc = std::make_shared<json::Doc>();
    if (doc->parse(dap_event(0, "output", "{\"category\":\"stdout\",\"output\":" + json::quoted(text) + "}"))) take(std::move(doc));
}

// One message.
void Dap::Link::heard(std::string_view text) {
    auto doc = std::make_shared<json::Doc>();
    if (doc->parse(std::string(text))) return take(std::move(doc));
    // (Not JSON, an adapter that crashed halfway through one, say: logged;
    // and where the request it answers can be read, that request has failed,
    // so that what waits for it is told.)
    Message m;
    m.type = "unreadable";
    m.success = false;
    m.message = "its answer was not JSON: " + std::string(text.substr(0, 300));
    if (const size_t q = text.find("\"request_seq\":"); q != std::string_view::npos) {
        size_t d = q + 14;
        while (d < text.size() && text[d] == ' ') ++d;
        std::from_chars(text.data() + d, text.data() + text.size(), m.request_seq);
        if (m.request_seq > 0) m.type = "response";
    }
    if (const size_t c = text.find("\"command\":\""); c != std::string_view::npos) m.name = text.substr(c + 11, text.find('"', c + 11) - (c + 11));
    took(std::move(m));
}

// How long until a request's deadline, in ms (-1: none is waited for); one that has come is told of.
int Dap::Link::due() {
    u64 at = wake_at.load();
    if (!at) return -1;
    if (const u64 now = steady_ns(); now < at) return static_cast<int>((at - now) / 1'000'000) + 1;
    if (wake_at.compare_exchange_strong(at, 0) && notify) notify();
    return 0;  // (another may have been set meanwhile)
}

void Dap::Link::read_loop(std::stop_token stop) {
    if (remote_dir.empty() || child.start_there(remote_dir, argv, {}, "the debugger", stop)) {
        FrameReader in;
        child.read(stop, {.out = [&](std::string_view bytes) {
            in.feed(bytes);
            bool any = false;
            for (FrameReader::Got m; (m = in.next()).kind != FrameReader::Got::kNone; any = true)
                m.kind == FrameReader::Got::kMessage ? heard(m.text) : program_wrote(m.text);
            if (any && notify) notify();
            return true;
        }, .err = {}, .due = [this] { return due(); }});
        // What the program wrote last, with no line's end after it, is its
        // output too once its output has ended (but not a message cut short).
        if (!stop.stop_requested() && !in.rest().empty()) program_wrote(in.rest());
    }
    ended = true;
    if (notify) notify();
}

// (On the main thread: what the adapter does not take at once, the reader writes when it does.)
void Dap::Link::send(const std::string& body) {
    if (!ended) child.write(rpc_frame(body));
}

// Letting go of the adapter (on a thread of its own: each step may wait).
void Dap::Link::end(int grace_ms, int ending_ms) {
    // (By the clock: 200 usleeps of 10 ms took 6.5 s on GitHub's Macs, and so
    // outlasted the 4.5 s that a quitting blit waits for this.)
    for (const u64 until = steady_ns() + static_cast<u64>(std::max(grace_ms, 0)) * 1'000'000; steady_ns() < until && !ended;) ::usleep(10'000);
    const bool alive = !ended;
    reader.request_stop();  // (one still connecting stops; one starting the adapter there finishes that first)
    if (reader.joinable()) reader.join();
    if (alive) child.kill(SIGTERM);
    child.shut();
    child.end(0, remote_dir.empty() ? ending_ms : std::max(ending_ms, 1000));
}

i64 Dap::request(std::string_view command, std::string_view arguments, Done done) {
    const i64 seq = seq_++;
    if (!link_) return seq;
    std::string json = dap_request(seq, command, arguments);
    if (done) waiting_.emplace_back(seq, std::move(done));
    open_.push_back({seq, std::string(command), steady_ns()});
    wake_for(open_.back());
    log_line("\xE2\x86\x92 " + json);
    if (link_->serve) {
        // (Kept while it is served: what is asked may end the session.)
        const std::shared_ptr<Link> link = link_;
        if (json::Doc doc; doc.parse(std::move(json))) link->serve(doc.root());
        return seq;
    }
    link_->send(json);
    return seq;
}

void Dap::log_line(std::string line) {
    if (line.size() > 400) {
        line.resize(400);
        while (!line.empty() && (static_cast<unsigned char>(line.back()) & 0xC0) == 0x80) line.pop_back();  // (not in the middle of a character)
        if (!line.empty() && static_cast<unsigned char>(line.back()) >= 0xC0) line.pop_back();
        line += "\xE2\x80\xA6";
    }
    log_.push_back(std::move(line));
    if (log_.size() > 2000) log_.pop_front();
    ++log_count_;
}

size_t Dap::cancel_open() {
    size_t n = 0;
    std::vector<i64> ids;
    for (const Open& o : open_)
        if (o.command != "pause" && o.command != "disconnect" && o.command != "terminate" && o.command != "cancel") ids.push_back(o.seq);
    for (const i64 id : ids) {
        request("cancel", "{\"requestId\":" + std::to_string(id) + "}");
        ++n;
    }
    return n;
}

void Dap::respond(const Message& to, bool success, std::string_view body) {
    if (!link_ || link_->serve) return;  // (one that is part of blit asks nothing)
    link_->send(dap_response(seq_++, to.seq, to.name, success, body));
}

std::vector<Dap::Message> Dap::poll() {
    std::deque<Message> got;
    if (link_) {
        std::lock_guard lock(link_->mu);
        got.swap(link_->queue);
    }
    std::vector<Message> events;
    for (Message& m : got) {
        {
            // (Logged as a line: what kind, its name, and its body.)
            std::string line = m.type == "response" ? "\xE2\x86\x90 " + m.name + (m.success ? "" : " (failed: " + m.message + ")")
                               : m.type == "event"  ? "\xE2\x86\x90 event " + m.name
                               : m.type == "unreadable" ? "\xE2\x86\x90 (unreadable) " + m.message
                                                        : "\xE2\x86\x90 asks " + m.name;
            if (m.doc) {
                std::string body;
                dump_short(body, m.doc->root()["body"], 420);  // (the log line keeps 400 characters)
                if (!body.empty() && body != "null") line += " " + body;
            }
            log_line(std::move(line));
        }
        if (m.type == "unreadable") continue;
        if (m.type == "response") {
            if (m.name.empty())  // (one not read: named as it was asked)
                for (const Open& o : open_)
                    if (o.seq == m.request_seq) m.name = o.command;
            std::erase_if(open_, [&](const Open& o) { return o.seq == m.request_seq; });
            for (size_t i = 0; i < waiting_.size(); ++i)
                if (waiting_[i].first == m.request_seq) {
                    Done done = std::move(waiting_[i].second);
                    waiting_.erase(waiting_.begin() + static_cast<std::ptrdiff_t>(i));
                    done(m);
                    break;
                }
        } else {
            events.push_back(std::move(m));
        }
    }
    return events;
}

// (The reader wakes the client when this request's deadline comes, unless it is woken sooner for another's.)
void Dap::wake_for(const Open& o) {
    if (!deadline_ns_ || !link_ || !watched(o.command)) return;
    const u64 when = o.sent_ns + deadline_ns_;
    u64 had = link_->wake_at.load();
    while (had == 0 || had > when)
        if (link_->wake_at.compare_exchange_weak(had, when)) return link_->child.wake();
}

void Dap::deadlines_from_now() {
    const u64 now = steady_ns();
    for (Open& o : open_) o.sent_ns = now;
}

bool Dap::overdue(std::string* command, i64* seq) {
    if (!deadline_ns_) return false;
    const u64 now = steady_ns();
    const Open* oldest = nullptr;
    for (const Open& o : open_)
        if (watched(o.command) && (!oldest || o.sent_ns < oldest->sent_ns)) oldest = &o;
    if (!oldest) return false;
    if (now - oldest->sent_ns < deadline_ns_) {
        wake_for(*oldest);  // (not yet: woken when it is)
        return false;
    }
    *command = oldest->command, *seq = oldest->seq;
    for (const Open& o : open_)  // (the next to come, woken for)
        if (watched(o.command) && now - o.sent_ns < deadline_ns_) wake_for(o);
    return true;
}

bool Dap::ended() const { return !link_ || link_->ended; }

std::string Dap::errors() const {
    return link_ ? link_->child.errors() : std::string();
}

std::shared_ptr<const std::atomic<bool>> Dap::stop(int grace_ms, int ending_ms, std::function<void()> after) {
    auto gone = std::make_shared<std::atomic<bool>>(false);
    if (!link_) {
        if (after) after();
        *gone = true;
        return gone;
    }
    std::shared_ptr<Link> l = std::move(link_);
    if (l->serve) {
        l->ended = true;
        if (after) after();
        *gone = true;
        return gone;
    }
    // With no time to end of itself, it is told to at once, from here (a
    // thread just started may not run before blit itself has gone).
    if (grace_ms <= 0 && !l->ended) l->child.kill(SIGTERM);
    thread_start([l = std::move(l), grace_ms, ending_ms, gone, after = std::move(after)] {
        l->end(grace_ms, ending_ms);
        if (after) after();
        *gone = true;
    }).detach();
    return gone;
}

}  // namespace blit
