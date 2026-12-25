#include "kernel.hpp"

#include <fcntl.h>
#include <poll.h>
#include <signal.h>
#include <sys/wait.h>
#include <unistd.h>

#include <atomic>
#include <algorithm>
#include <cerrno>
#include <cstdio>
#include <cstdlib>
#include <cstring>
#include <chrono>
#include <condition_variable>
#include <deque>
#include <map>
#include <optional>
#include <mutex>
#include <random>
#include <ranges>
#include <set>
#include <stop_token>
#include <thread>

#include "build.hpp"
#include "fsio.hpp"
#include "json.hpp"
#include "remote.hpp"
#include "process.hpp"
#include "shell.hpp"
#include "shellkernel.hpp"

extern char** environ;

namespace blit {

namespace {

extern const char kHelper[];

// The helper's file's name: named by what is in it, so that another blit's
// (an older one's) is never this one's.
std::string helper_name() {
    u64 h = 1469598103934665603ull;
    for (const char c : std::string_view(kHelper)) h = (h ^ static_cast<u8>(c)) * 1099511628211ull;
    char name[40];
    std::snprintf(name, sizeof name, "kernel-%016llx.py", static_cast<unsigned long long>(h));
    return name;
}

// The helper written to blit's cache here (once; put in place whole): its path, or "".
std::string helper_here(std::string* err) {
    const std::string dir = cache_dir();
    if (dir.empty()) return *err = "no folder for blit's cache", std::string();
    const std::string path = dir + "/" + helper_name();
    if (fs_kind(path) == 1) return path;
    const std::string part = path + ".part" + std::to_string(::getpid());
    if (!fs_mkdirs(dir, err) || !fs_write(part, kHelper, err)) return {};
    if (std::rename(part.c_str(), path.c_str()) != 0) return *err = std::strerror(errno), std::string();
    return path;
}

// The Python there when none is given, chosen as the project's would be
// (apppython.cpp): the folder's virtual environment's, uv's for a uv
// project, else python3.
// A cell sent to run, as the line that sends it starts; and the helper's
// line that says one is done, as it starts (json.dumps' spacing).
constexpr std::string_view kRunOp = "{\"op\":\"run\"";
constexpr const char* kDone = "{\"type\": \"done\"";
constexpr u32 kKeepLevel = 15;  // (the agents that keep kernels: protocol.hpp)
constexpr u64 kOwnIds = 1u << 20;  // (what blit asks has numbers of its own, this many from Link::base: an older blit's answers are not this one's)

std::string& keeper_program() {
    static std::string program;
    return program;
}

// A keeper started as blit's child (its end is waited for by a thread
// nothing waits for).
bool start_keeper(const std::vector<std::string>& argv, int* in, int* out, std::string* why) {
    ProcessSpec spec;
    spec.argv = argv;
    spec.in = spec.out = Stdio::kPipe;
    spec.session = true;
    Process p;
    if (!process_start(spec, &p, why)) return false;
    *in = p.in, *out = p.out;
    std::thread([pid = p.pid] { (void)process_wait(pid); }).detach();
    return true;
}

constexpr const char* kChoose =
    "if [ -x .venv/bin/python ]; then exec .venv/bin/python \"$@\"; fi; "
    "if [ -x venv/bin/python ]; then exec venv/bin/python \"$@\"; fi; "
    "if [ -e uv.lock ] || grep -q -e uv_build -e '\\[tool\\.uv' pyproject.toml 2>/dev/null; then exec uv run python \"$@\"; fi; "
    "exec python3 \"$@\"";

}  // namespace

// The helper's end of things, shared by the Kernel (on the main thread),
// the thread that reads it, and the one that reaps it.
struct Kernel::Link {
    std::function<void()> notify;
    // Here: its process (the leader of a group of its own: uv, the Python
    // it runs, and what the cells start, end together). There: the
    // program the agent runs (mu, set by the reader once it has started).
    pid_t pid = -1;
    std::shared_ptr<Remote> conn;
    RemoteProc proc;
    int out = -1, err = -1;  // (the reader's)
    std::string remote_dir, notebook_dir;  // (on another machine: where it runs, and the notebook's folder there)
    std::string python;                    // (and the Python it runs with there: "", chosen there)
    std::string exports;                   // (the project's environment, as export lines)
    std::string token;                     // (a shell's: what its marks carry)
    std::string wrap;                      // (the words the Python is run under, for a shell, each followed by a space)
    // Under a keeper (kernelkeep.hpp): what it is to run, whose it is, and
    // its number once it is known. `keeper`: what is said to it are messages.
    KernelKeep what;
    std::string id;
    bool rejoined = false, again = false;  // (it was there before this blit; it was this blit's before its connection was lost)
    bool no_keeper = false;  // (none can be had: as it is, on its pipes)
    std::atomic<bool> keeper{false}, ending{false};
    u64 base = 0;
    // What is sent: until it has started, and while its connection is made
    // again, it waits in `pending`; and what has not been answered is kept,
    // to be sent again should it have been lost with the connection.
    struct Out {
        u8 type = kKeepWrite;
        KeepFields f;
        u64 wire = 0;  // its number, where it has one
        bool cell = false, seen = false;
        std::function<void(Out& o)> make;  // (a shell's: made as it is sent, numbered in that order)
    };
    std::mutex write_mu;
    int in = -1;
    bool up = false;
    std::deque<Out> pending, unanswered;
    std::vector<Waiting> waits;  // (as waiting() was last given them)
    u32 waits_columns = 0;
    // The reader's: the last record had, what the file has, whether that
    // is all there was, and the events till then; the cells it ran alone.
    u64 last_seq = 0, saved_seq = 0;
    bool live = false, told_end = false, told_no = false;
    std::vector<Event> past, over;  // (over: a cell's end, till what it took has come after it: both at once)
    std::vector<std::string> held;  // (the cells its keeper had to run next)
    std::set<u64> alone;
    u64 done_cell = 0, asked_cell = 0, began_ns = 0;
    u64 queued_seq = 0, taken = 0;  // (mu: the last record whose events are in `queue`; and the last that poll() has given all of)
    // What it has said, for poll().
    mutable std::mutex mu;
    std::deque<Event> queue;
    std::string errors;  // (the last of what it wrote as errors before it caught its own)
    std::atomic<i64> helper_pid{-1};  // (as it says)
    // Questions asked by asker(): their answers, by id, as they come.
    std::mutex ask_mu;
    std::condition_variable ask_cv;
    std::map<u64, std::optional<std::string>> asked;  // (an id asked for: its answer once it has come)
    std::atomic<u64> ask_ids{1ull << 48};
    std::atomic<bool> ended{false}, stopping{false};
    std::jthread reader;
    // A shell's (start_shell; null: the helper's): what is written to it
    // and what it says (under talk_mu: written on one thread, read on
    // another), and whether the cell running was interrupted.
    std::mutex talk_mu;
    std::unique_ptr<ShellTalk> talk;
    std::atomic<bool> interrupted{false};

    void shell_heard(std::string_view bytes);
    // (Made as they are sent: they are numbered in the order they are written.)
    void tell(std::function<std::string(ShellTalk&)> line, u64 wire, bool cell, std::function<void(json::Writer&)> note = {});
    bool own(u64 wire) const { return wire >= base && wire - base < kOwnIds; }
    u64 name(u64 wire) const { return own(wire) ? wire - base : wire; }
    void put(std::vector<Event> events);
    void message(u8 type, std::string_view body);
    void asked_before(std::string_view bytes);
    void went_live();
    bool open(std::stop_token stop);
    void read(std::stop_token stop);
    bool pump_lost();
    void shut();
    void write_all(std::string_view s);
    void send(Out o);
    void write(Out& o);
    void say(u8 type, KeepFields f);
    void say_waits();
    std::string run_line(u64 cell, std::string_view code, u32 columns, bool reload, u32 at) const;
    bool answered(u64 wire);
    bool start_here(std::string* why);
    bool start_remote(std::stop_token stop);
    void read_loop(std::stop_token stop);
    void heard(std::string_view line);
    void send(const std::string& line, u64 wire = 0, bool cell = false);
    void end();
};

Kernel::~Kernel() { stop(); }

void Kernel::set_keeper(std::string program) { keeper_program() = std::move(program); }

bool Kernel::start(const std::string& python, const std::string& dir, const std::string& notebook_dir, std::function<void()> notify, std::string* err,
                   const std::string& exports, const std::vector<std::string>& wrap) {
    auto l = std::make_shared<Link>();
    l->notify = std::move(notify);
    l->exports = exports;
    for (const std::string& w : wrap) l->wrap += sh_word(w) + " ";
    l->what.begin = "{\"type\": \"start\"", l->what.done = kDone, l->what.good = "\"ok\": true";
    l->what.bulk = "{\"type\": \"output\"", l->what.pass = "{\"type\": \"value\"";
    std::string host, there;
    if (split_remote(dir, &host, &there)) {
        l->remote_dir = dir;  // (connected to, and started there, on the reader's thread)
        l->python = python;
        std::string nb_host;
        if (!split_remote(notebook_dir, &nb_host, &l->notebook_dir)) l->notebook_dir = there;
    } else {
        const std::string helper = helper_here(err);
        if (helper.empty()) return *err = "cannot write the kernel's helper: " + *err, false;
        l->what.argv = {"/bin/sh", "-c", exports + "exec " + l->wrap + python + " \"$@\"", "sh", helper, notebook_dir};
        l->what.cwd = dir;
        if (keeper_program().empty() && !l->start_here(err)) return *err = "cannot run " + python + ": " + *err, false;
    }
    begin(std::move(l));
    return true;
}

// Here, with no keeper: on its own pipes, in a group of its own (a shell: a
// session, so that it has no terminal: a program that asks for a password
// says that it cannot).
bool Kernel::Link::start_here(std::string* why) {
    ProcessSpec spec;
    spec.argv = what.argv;
    spec.cwd = what.cwd;
    spec.in = spec.out = spec.err = Stdio::kPipe;
    (talk ? spec.session : spec.group) = true;
    Process p;
    if (!process_start(spec, &p, why)) return false;
    pid = p.pid;
    out = p.out, err = p.err;
    std::lock_guard lock(write_mu);
    in = p.in;
    up = true;
    for (Out& o : std::exchange(pending, {})) write(o);
    return true;
}

void Kernel::begin(std::shared_ptr<Link> l) {
    ::signal(SIGPIPE, SIG_IGN);
    // (By chance: a blit started within the second another was killed must not have its numbers. Below 2^48, where asker()'s are.)
    l->base = static_cast<u64>((std::random_device{}() & 0x7FFFFFFu) | 1u) << 20;
    l->ask_ids += l->base;
    l->what.labels = owner_.labels, l->what.keep = owner_.keep, l->what.idle_s = owner_.idle_s, l->what.measure = owner_.measure;
    if (l->talk) l->what.labels["token"] = l->token;
    Link* raw = l.get();  // (alive until the reader has been joined)
    l->reader = std::jthread([raw](std::stop_token stop) { raw->read_loop(stop); });
    link_ = std::move(l);
}

bool Kernel::start_shell(std::string_view shell, const std::string& dir, std::function<void()> notify, std::string* err, const std::string& exports) {
    auto l = std::make_shared<Link>();
    l->notify = std::move(notify);
    l->exports = exports + ShellTalk::command(shell);
    std::random_device random;
    char token[20];
    std::snprintf(token, sizeof token, "%08x%08x", static_cast<unsigned>(random()), static_cast<unsigned>(random()));
    l->talk = std::make_unique<ShellTalk>(token);
    l->token = token;
    l->what.lines = false;
    l->what.done = l->talk->done(), l->what.stop = ShellTalk::kEnds, l->what.good = " 0";
    if (is_remote(dir)) {
        l->remote_dir = dir;
    } else {
        l->what.argv = {"/bin/sh", "-c", l->exports};
        l->what.cwd = dir;
        if (std::string why; keeper_program().empty() && !l->start_here(&why)) return *err = "cannot run the shell: " + why, false;
    }
    begin(std::move(l));
    link_->tell([](ShellTalk& t) { return t.hello(); }, 0, false);
    return true;
}

void Kernel::rejoin(const KernelKept& k, const std::string& dir, std::function<void()> notify) {
    auto l = std::make_shared<Link>();
    l->notify = std::move(notify);
    l->id = k.id;
    l->rejoined = true;
    if (const std::string token = k.label("token"); !token.empty()) l->talk = std::make_unique<ShellTalk>(token), l->token = token;
    if (is_remote(dir)) l->remote_dir = dir;
    begin(std::move(l));
}

// On another machine: the connection (waited for, as a worker may, but not
// once it has failed, nor past a request to stop), the helper written to
// blit's cache there, and started; then the cells asked for meanwhile are sent.
bool Kernel::Link::start_remote(std::stop_token stop) {
    std::string host, there;
    split_remote(remote_dir, &host, &there);
    std::shared_ptr<Remote> c = Remote::get(host);
    bool ready = false;
    for (int waited = 0; !ready && waited < kRemoteWaitMs && !stop.stop_requested() && c->state() != Remote::kFailed; waited += 200) ready = c->wait_ready(200);
    auto failed = [&](const std::string& why) {
        std::lock_guard lock(mu);
        errors += why + "\n";
        return false;
    };
    if (stop.stop_requested()) return false;
    if (!ready) return failed(remote_error(remote_dir));
    const std::string cache = c->cache(), helper = cache + "/" + helper_name();
    std::string why;
    RemoteStat st;
    if (!talk && (!c->stat(helper, &st) || st.kind != 1)) {
        // (Its own .part: another blit, from this machine or another, may be writing it there too.)
        char tag[40];
        std::snprintf(tag, sizeof tag, ".part%d-%08x", static_cast<int>(::getpid()), static_cast<unsigned>(std::random_device{}()));
        const std::string part = helper + tag;
        if (!c->make_dir(cache, true, &why) || !c->write(part, kHelper, &why) || !c->rename(part, helper, &why))
            return failed("cannot write the kernel's helper there: " + why);
    }
    std::string choose = kChoose;  // (none given: chosen there, run under the wrap's words all the same)
    for (size_t at = 0; (at = choose.find("exec ", at)) != std::string::npos; at += 5 + wrap.size()) choose.insert(at + 5, wrap);
    if (talk) what.argv = {"/bin/sh", "-c", exports};
    else what.argv = {"/bin/sh", "-c", exports + (python.empty() ? choose : "exec " + wrap + python + " \"$@\""), "sh", helper, notebook_dir};
    what.cwd = there;
    // (It outlives a dropped connection. One that ends with blit counts as
    // working while a cell runs: from each run it is sent until the line
    // that says the cell is done.)
    RemoteProc p;
    p.keep = true;
    if (!what.keep) p.done = what.done;
    const bool can = !no_keeper && c->agent_level() >= kKeepLevel && !remote_system(remote_dir).starts_with("Windows");
    if (can) {  // (a pump of the agent's to its keeper, which is not under the host's wrapper as the kernel is)
        const std::vector<std::string> under = Remote::host_settings(host).wrap;
        what.argv.insert(what.argv.begin(), under.begin(), under.end());
        p.errors = false;
        if (!c->spawn({c->agent_path(), "--kernel"}, {}, {}, &p, &why)) return failed("cannot start the kernel's keeper there: " + why);
    } else if (rejoined) {
        return failed("blit's agent there cannot join it");
    } else if (!c->spawn(what.argv, there, {}, &p, &why)) {
        return failed(std::string(talk ? "cannot start the shell there: " : "cannot start the kernel there: ") + why);
    }
    {
        std::lock_guard lock(mu);
        conn = std::move(c);
        proc = p;
    }
    out = p.out, err = p.err;
    std::lock_guard lock(write_mu);
    in = p.in;
    keeper = can;
    if (can) {
        if (rejoined) say(kKeepJoin, {{"id", id}, {"wait", "4000"}, {"after", std::to_string(last_seq)}});
        else write_all(keep_message(kKeepStart, kernel_keep_pack(what, {}, {})));
        return true;
    }
    up = true;
    for (Out& o : std::exchange(pending, {})) write(o);
    return true;
}

// Started, or joined, here or there: false, and why in `errors`.
bool Kernel::Link::open(std::stop_token stop) {
    live = told_end = told_no = false;
    if (!remote_dir.empty()) return start_remote(stop);
    if (out >= 0) return true;  // (on its pipes: start_here)
    std::string why = "it has ended";
    const int fd = rejoined    ? kernel_keep_reach(id)
                   : no_keeper ? -1
                               : kernel_keep_start(keeper_program(), what, start_keeper, &id, &why);
    if (fd >= 0) {
        out = fd;
        std::lock_guard lock(write_mu);
        in = fd;
        keeper = true;
        say(kKeepJoin, {{"wait", "1500"}});
        return true;
    }
    if (!rejoined && start_here(&why)) return true;
    std::lock_guard lock(mu);
    errors += why + "\n";
    return false;
}

// What a shell said, as the events the helper's lines are.
void Kernel::Link::shell_heard(std::string_view bytes) {
    std::vector<ShellTalk::Said> said;
    {
        std::lock_guard lock(talk_mu);
        said = talk->heard(bytes);
    }
    std::vector<Event> events;
    for (ShellTalk::Said& s : said) {
        Event e;
        e.cell = name(s.cell);
        json::Writer w;
        switch (s.kind) {
            case ShellTalk::Said::kReady:
                e.kind = Event::kReady;
                e.text = s.text + "\n";
                helper_pid = s.pid;
                {
                    std::lock_guard lock(mu);
                    errors.clear();  // (what a shell grumbles when it has no terminal)
                }
                break;
            case ShellTalk::Said::kStart: e.kind = Event::kStart; break;
            case ShellTalk::Said::kText:
                e.kind = Event::kOutput;
                w.begin_object().key("output_type").value("stream").key("name").value("stdout").key("text").value(s.text).end_object();
                e.text = std::move(w.out);
                break;
            case ShellTalk::Said::kDone: {
                (void)answered(s.cell);
                const bool stopped = interrupted.exchange(false);
                e.kind = Event::kDone;
                e.flag = s.status == 0 && !stopped;
                if (e.flag) break;
                Event why;
                why.cell = e.cell;
                why.kind = Event::kOutput;
                std::string text = "exit status " + std::to_string(s.status);
                if (stopped) text = "interrupted";
                else if (const char* name = s.status > 128 && s.status < 160 ? ::strsignal(s.status - 128) : nullptr) text += std::string(" (") + name + ")";
                w.begin_object().key("output_type").value("error").key("ename").value(text).key("evalue").value("").key("traceback").begin_array().value(text).end_array().end_object();
                why.text = std::move(w.out);
                events.push_back(std::move(why));
                break;
            }
            case ShellTalk::Said::kVariables:
                if (!answered(s.cell)) continue;
                e.kind = Event::kValue;
                w.begin_object().key("ok").value(true).key("count").value(static_cast<i64>(s.count)).key("csv").value(s.text).end_object();
                e.text = "{\"vars\": true, " + w.out.substr(1);  // (as the helper's json.dumps writes it)
                break;
        }
        events.push_back(std::move(e));
    }
    put(std::move(events));
}

// Events, for poll(): what a cell took after its end, where no keeper says
// it; and what is past kept until all of it is known.
void Kernel::Link::put(std::vector<Event> events) {
    std::vector<Event> all;
    for (Event& e : events) {
        const Event::Kind kind = e.kind;
        const u64 cell = e.cell;
        if (kind == Event::kStart) began_ns = now_ns();
        if (kind == Event::kDone) done_cell = cell, asked_cell = 0;
        if (kind == Event::kDone && last_seq && last_seq <= saved_seq)
            for (Event& a : past | std::views::reverse)
                if (a.kind == Event::kAsked && a.cell == cell) {
                    a.saved = true;
                    break;
                }
        all.push_back(std::move(e));
        if (kind != Event::kDone || keeper) continue;
        Event cost;
        cost.kind = Event::kCost, cost.cell = cell;
        cost.cost.ms = static_cast<double>(now_ns() - std::exchange(began_ns, 0)) / 1e6;
        all.push_back(std::move(cost));
    }
    if (all.empty()) return;
    if (keeper && live && std::ranges::any_of(all, [](const Event& e) { return e.kind == Event::kDone; })) {
        over.insert(over.end(), std::make_move_iterator(all.begin()), std::make_move_iterator(all.end()));
        return;
    }
    if (keeper && !live) {
        past.insert(past.end(), std::make_move_iterator(all.begin()), std::make_move_iterator(all.end()));
        return;
    }
    std::lock_guard lock(mu);
    for (Event& e : std::exchange(over, {})) queue.push_back(std::move(e));
    for (Event& e : all) queue.push_back(std::move(e));
    queued_seq = last_seq;
}

// Whether this was asked and waits for its answer, which has come.
bool Kernel::Link::answered(u64 wire) {
    std::lock_guard lock(write_mu);
    const auto it = std::ranges::find(unanswered, wire, &Out::wire);
    if (it == unanswered.end()) return !keeper;
    unanswered.erase(it);
    return true;
}

// A line it said, as an event.
void Kernel::Link::heard(std::string_view line) {
    json::Doc doc;
    if (!doc.parse(std::string(line)) || !doc.root().is_object()) return;
    const json::Value v = doc.root();
    const std::string_view type = v["type"].str();
    Event e;
    const u64 wire = static_cast<u64>(v["id"].integer());
    e.cell = name(wire);
    if (type == "ready") {
        e.kind = Event::kReady;
        e.flag = v["ipython"].boolean();
        e.text = std::string(v["version"].str()) + "\n" + std::string(v["python"].str());
        helper_pid = v["pid"].integer(-1);
    } else if (type == "start") {
        e.kind = Event::kStart;
        e.count = v["count"].integer(-1);
    } else if (type == "output") {
        if (!v["output"].is_object()) return;
        e.kind = Event::kOutput;
        json::dump(e.text, v["output"]);
    } else if (type == "clear") {
        e.kind = Event::kClear;
        e.flag = v["wait"].boolean();
    } else if (type == "value") {  // (value(): its answer, as it is)
        if (!answered(wire)) return;  // (another blit's, or one that came twice)
        {
            std::lock_guard lock(ask_mu);
            if (const auto it = asked.find(e.cell); it != asked.end()) {  // (asker()'s: to whoever waits for it)
                it->second = std::string(line);
                ask_cv.notify_all();
                return;
            }
        }
        e.kind = Event::kValue;
        e.text = std::string(line);
        const std::string its = "\"id\": " + std::to_string(wire);
        if (const size_t at = e.text.find(its); at != std::string::npos) e.text.replace(at, its.size(), "\"id\": " + std::to_string(e.cell));
    } else if (type == "done") {
        (void)answered(wire);
        e.kind = Event::kDone;
        e.count = v["count"].integer(-1);
        e.flag = v["ok"].boolean();
        e.text = std::string(line);  // (what it read and wrote: its "stmts" and "changed")
    } else {
        return;
    }
    std::vector<Event> one;
    one.push_back(std::move(e));
    put(std::move(one));
}

// ---------------------------------------------------------------- its keeper's

// A cell written to it, as its keeper has it: one this blit asked for is
// known; another's, or one its keeper ran alone, comes as an event.
void Kernel::Link::asked_before(std::string_view bytes) {
    json::Doc doc;
    if (!doc.parse(std::string(bytes)) || !doc.root().is_object()) return;
    const json::Value v = doc.root();
    const u64 wire = static_cast<u64>(v["id"].integer());
    {
        std::lock_guard lock(write_mu);
        const auto it = std::ranges::find(unanswered, wire, &Out::wire);
        if (wire && it != unanswered.end() && !it->seen) {
            it->seen = true;
            return;
        }
    }
    if (talk) {
        std::lock_guard lock(talk_mu);
        talk->recall(v["n"].str());
    }
    if (!wire) return;  // (a shell's beginning)
    Event e;
    e.kind = Event::kAsked;
    e.cell = asked_cell = name(wire);
    e.count = v["at"].integer();
    e.text = std::string(v["code"].str());
    if (own(wire)) alone.insert(wire);
    std::vector<Event> one;
    one.push_back(std::move(e));
    put(std::move(one));
}

void Kernel::Link::message(u8 type, std::string_view body) {
    switch (type) {
        case kKeepJoined: {
            const KeepFields f = keep_unpack(body);
            saved_seq = static_cast<u64>(std::max<i64>(keep_number(f, "saved"), 0));
            held.clear();
            for (const auto& [field, value] : f)
                if (field == "item") held.push_back(value);
            std::lock_guard lock(write_mu);
            id = keep_field(f, "id");
            break;
        }
        case kKeepNo: {
            told_no = true;
            std::lock_guard lock(mu);
            errors = keep_field(keep_unpack(body), "why") + "\n";
            break;
        }
        case kKeepNow: went_live(); break;
        case kKeepThere: {
            std::lock_guard lock(write_mu);
            say(kKeepHere, {});
            break;
        }
        case kKeepEnded: told_end = true; break;
        case kKeepRecord: {
            if (body.size() < 9) break;
            u64 seq = 0;
            for (size_t k = 8; k > 0; --k) seq = seq << 8 | static_cast<unsigned char>(body[k]);
            last_seq = seq;
            const std::string_view bytes = body.substr(9);
            if (body[0] == kRecordAsked) return asked_before(bytes);
            if (body[0] == kRecordOut) {
                if (talk) return shell_heard(bytes);
                return heard(bytes.substr(0, bytes.size() - bytes.ends_with('\n')));
            }
            if (body[0] == kRecordErr) {
                std::lock_guard lock(mu);
                errors += bytes;
                if (errors.size() > 4096) errors.erase(0, errors.size() - 4096);
                break;
            }
            Event e;
            if (body[0] == kRecordCost) {
                e.kind = Event::kCost;
                e.cell = done_cell;
                unsigned long long before = 0, most = 0, after = 0;
                if (std::sscanf(std::string(bytes).c_str(), "%lf %llu %llu %llu", &e.cost.ms, &before, &most, &after) < 1) break;
                e.cost.before = before, e.cost.most = most, e.cost.after = after;
            } else if (body[0] == kRecordGap && asked_cell) {
                e.kind = Event::kOutput;
                e.cell = asked_cell;
                char b[120];
                std::snprintf(b, sizeof b, "[%.1f MB that it wrote while blit was away have been let go of]\n", std::strtod(std::string(bytes).c_str(), nullptr) / (1 << 20));
                json::Writer w;
                w.begin_object().key("output_type").value("stream").key("name").value("stderr").key("text").value(b).end_object();
                e.text = std::move(w.out);
            } else {
                break;
            }
            std::vector<Event> one;
            one.push_back(std::move(e));
            put(std::move(one));
            break;
        }
        default: break;  // (a later keeper's)
    }
}

// All that was before has come: it is given on, with the cells that still
// wait, and then what waited to be sent is.
void Kernel::Link::went_live() {
    for (const std::string& item : held) {
        const KeepFields f = keep_unpack(item);
        const std::string note = keep_field(f, "note");
        json::Doc doc;
        if (!doc.parse(note.empty() ? keep_field(f, "bytes") : note)) continue;
        const u64 wire = static_cast<u64>(doc.root()["id"].integer());
        if (own(wire)) continue;  // (this blit's own: it has them)
        Event e;
        e.kind = Event::kWaits;
        e.cell = wire;
        e.count = doc.root()["at"].integer();
        e.text = std::string(doc.root()["code"].str());
        past.push_back(std::move(e));
    }
    held.clear();
    if (rejoined && !again) {
        Event e;
        e.kind = Event::kLive;
        past.push_back(std::move(e));
    }
    if (rejoined && !again && talk) {
        std::lock_guard lock(talk_mu);
        talk->recalled();
    }
    live = true;
    {
        std::lock_guard lock(mu);
        for (Event& e : past) queue.push_back(std::move(e));
        queued_seq = last_seq;
    }
    past.clear();
    std::lock_guard lock(write_mu);
    up = true;
    // What was lost on the way (its cell never begun there, or its answer), again; but not what its keeper has run meanwhile.
    std::deque<Out> asked_for = std::exchange(unanswered, {});
    for (Out& o : asked_for)
        if (o.seen) unanswered.push_back(std::move(o));
        else if (!o.wire || !alone.contains(o.wire)) write(o);
    for (Out& o : std::exchange(pending, {}))
        if (!o.cell || !alone.contains(o.wire)) write(o);
    if (!waits.empty()) say_waits();
    alone.clear();
}

// Started and read until it ends; and with the connection to its keeper
// lost (the agent there ended), joined again once there is one.
void Kernel::Link::read_loop(std::stop_token stop) {
    bool lost = false, was_there = false;
    for (;;) {
        if (!open(stop)) break;
        read(stop);
        {
            std::lock_guard lock(mu);
            for (Event& e : std::exchange(over, {})) queue.push_back(std::move(e));
        }
        if (stop.stop_requested() || stopping || told_end) break;
        if (!keeper) {
            lost = pump_lost();
            break;
        }
        was_there = was_there || live;
        if (told_no && !rejoined) {  // (no keeper there: a kernel as they were without)
            {
                std::lock_guard lock(mu);
                errors.clear();
            }
            no_keeper = true;
            shut();
            keeper = false;
            continue;
        }
        lost = !remote_dir.empty() && was_there;
        if (remote_dir.empty() || told_no) break;
        if (!pump_lost()) break;
        {
            std::lock_guard lock(write_mu);
            up = false;
            if (id.empty()) break;
        }
        shut();
        rejoined = true;
        again = true;
    }
    ended = true;
    {
        std::lock_guard lock(ask_mu);
        ask_cv.notify_all();
    }
    {
        std::lock_guard lock(mu);
        for (Event& e : past) queue.push_back(std::move(e));
        past.clear();
        Event e;
        e.text = errors;
        e.flag = lost;
        if (!stopping) queue.push_back(std::move(e));
    }
    if (notify) notify();
}

// (There: how what is read ended. -1 is no exit of its own: the connection
// went with it, or the agent there did, which a machine's restart ends.)
bool Kernel::Link::pump_lost() {
    if (remote_dir.empty() || stopping) return false;
    std::shared_ptr<Remote> c;
    u32 its;
    {
        std::lock_guard lock(mu);
        c = conn, its = proc.id;
    }
    return c && its && c->wait(its, 2000) == -1;
}

// What it was read by, closed.
void Kernel::Link::shut() {
    std::lock_guard lock(write_mu);
    if (in >= 0 && in != out) ::close(in);
    if (out >= 0) ::close(out);
    if (err >= 0) ::close(err);
    in = out = err = -1;
    up = false;
}

// What it says, as it comes: its keeper's messages; or its lines, and what
// it writes as errors, the last of it kept, for why it ended.
void Kernel::Link::read(std::stop_token stop) {
    std::string text;
    char buf[65536];
    pollfd fds[2] = {{out, POLLIN, 0}, {err, POLLIN, 0}};
    nfds_t watched = err >= 0 ? 2 : 1;
    while (!stop.stop_requested()) {
        const int r = ::poll(fds, watched, 1000);  // (idle, it says nothing: seldom woken)
        if (r < 0 && errno != EINTR) break;
        if (r <= 0) continue;
        if (watched == 2 && fds[1].revents) {
            const ssize_t k = ::read(err, buf, sizeof buf);
            if (k <= 0) {
                watched = 1;
            } else {
                std::lock_guard lock(mu);
                errors.append(buf, static_cast<size_t>(k));
                if (errors.size() > 4096) errors.erase(0, errors.size() - 4096);
            }
        }
        if (!fds[0].revents) continue;
        const ssize_t k = ::read(out, buf, sizeof buf);
        if (k == 0 || (k < 0 && errno != EINTR && errno != EAGAIN)) break;
        if (k < 0) continue;
        if (keeper) {
            text.append(buf, static_cast<size_t>(k));
            if (!keep_messages(&text, [&](u8 type, std::string_view body) { message(type, body); })) break;
            if (live && notify) notify();
            continue;
        }
        if (talk) {
            shell_heard({buf, static_cast<size_t>(k)});
            if (notify) notify();
            continue;
        }
        text.append(buf, static_cast<size_t>(k));
        size_t at = 0;
        for (size_t nl; (nl = text.find('\n', at)) != std::string::npos; at = nl + 1) heard(std::string_view(text).substr(at, nl - at));
        text.erase(0, at);
        if (at && notify) notify();
    }
}

// ---------------------------------------------------------------- what is written to it

// (Under write_mu, these: all that is written is written in one order.)
void Kernel::Link::write_all(std::string_view s) {
    while (!s.empty() && in >= 0) {
        const ssize_t k = ::write(in, s.data(), s.size());
        if (k > 0) s.remove_prefix(static_cast<size_t>(k));
        else if (k < 0 && errno == EINTR) continue;
        else break;
    }
}
void Kernel::Link::say(u8 type, KeepFields f) {
    if (keeper) write_all(keep_message(type, keep_pack(f)));
}
void Kernel::Link::write(Out& o) {
    if (o.make) o.make(o), o.make = nullptr;
    if (o.type == kKeepWrite && !what.keep && keep_number(o.f, "works")) {  // (there: it is working until that is done)
        std::lock_guard lock(mu);
        if (conn && proc.id && !proc.done.empty()) conn->busy(proc.id);
    }
    if (keeper) say(o.type, o.f);
    else if (o.type == kKeepWrite) write_all(keep_field(o.f, "bytes"));
    if (o.wire && keeper) unanswered.push_back(std::move(o));
}

void Kernel::Link::send(Out o) {
    std::lock_guard lock(write_mu);
    if (up) return write(o);
    if (!ended) pending.push_back(std::move(o));  // (not started yet: sent when it has, unless it never will be)
}

void Kernel::Link::send(const std::string& line, u64 wire, bool cell) {
    Out o;
    o.wire = wire, o.cell = cell;
    o.f = {{"bytes", line}, {"works", cell ? "1" : "0"}, {"cell", cell ? "1" : "0"}, {"key", cell ? std::to_string(wire) : ""}};
    send(std::move(o));
}

void Kernel::Link::tell(std::function<std::string(ShellTalk&)> line, u64 wire, bool cell, std::function<void(json::Writer&)> note) {
    Out o;
    o.wire = wire, o.cell = cell;
    o.make = [this, line = std::move(line), note = std::move(note), wire, cell](Out& to) {
        std::string bytes, n;
        {
            std::lock_guard lock(talk_mu);
            bytes = line(*talk);
            n = talk->note();
        }
        json::Writer w;
        w.begin_object().key("n").value(n);
        if (note) note(w);
        w.end_object();
        // (What is asked beside the cells is this blit's alone: its answer is not kept for another.)
        const bool aside = wire && !cell;
        to.f = {{"bytes", bytes}, {"works", std::to_string(std::ranges::count(n, ';'))}, {"cell", cell ? "1" : "0"}, {"key", cell ? std::to_string(wire) : ""},
                {"note", aside ? std::string() : w.out}, {"aside", aside ? "1" : "0"}};
    };
    send(std::move(o));
}

void Kernel::Link::say_waits() {
    KeepFields f = {{"clear", "1"}};
    u64 after = 0;
    for (const Waiting& c : waits) {
        const u64 wire = base + c.cell;
        if (alone.contains(wire)) continue;
        KeepFields one = {{"key", std::to_string(wire)}, {"works", "1"}};
        if (talk) {
            std::string n;
            {
                std::lock_guard lock(talk_mu);
                one.emplace_back("bytes", talk->later(wire, c.code, ++after, &n));
            }
            json::Writer w;
            w.begin_object().key("n").value(n).key("id").value(static_cast<i64>(wire)).key("at").value(static_cast<i64>(c.at)).key("code").value(c.code).end_object();
            one.emplace_back("note", w.out);
        } else {
            one.emplace_back("bytes", run_line(c.cell, c.code, waits_columns, false, c.at));
        }
        f.emplace_back("item", keep_pack(one));
    }
    say(kKeepWaits, std::move(f));
}

// Its programs reaped, once they have gone (on a thread of its own).
void Kernel::Link::end() {
    reader.request_stop();  // (one still connecting stops; one starting the helper there finishes that first)
    if (reader.joinable()) reader.join();
    std::shared_ptr<Remote> c;
    u32 its;
    {
        std::lock_guard lock(mu);
        c = conn, its = proc.id;
    }
    bool said = false;
    if (keeper) {  // (it may have started since: told now)
        std::lock_guard lock(write_mu);
        if (ending && in >= 0) say(kKeepEnd, {}), said = true;
    } else if (c && its) {
        c->kill(its, SIGKILL);  // (it may have started there since)
    }
    shut();
    if (pid > 0) ::waitpid(pid, nullptr, 0);
    if (c && its && c->wait(its, 3000) == -2 && !keeper) c->wait(its, 3000);
    // (Its connection was lost, and it goes on there: ended by its number.)
    if (keeper && ending && !said && !remote_dir.empty() && !id.empty()) (void)Kernel::end_kept(remote_dir, id);
}

std::string Kernel::Link::run_line(u64 cell, std::string_view code, u32 columns, bool reload, u32 at) const {
    std::string line = std::string(kRunOp) + ",\"id\":" + std::to_string(base + cell) + ",\"at\":" + std::to_string(at) + ",\"columns\":" + std::to_string(columns) +
                       (reload ? ",\"reload\":true" : "") + ",\"code\":";
    json::quote(line, code);
    return line + "}\n";
}

void Kernel::run(u64 cell, std::string_view code, u32 columns, bool reload, u32 at) {
    if (!link_) return;
    const u64 wire = link_->base + cell;
    {
        std::lock_guard lock(link_->write_mu);
        std::erase_if(link_->waits, [&](const Waiting& w) { return w.cell == cell; });  // (it waits no more)
    }
    if (!link_->talk) return link_->send(link_->run_line(cell, code, columns, reload, at), wire, true);
    link_->tell([wire, code = std::string(code)](ShellTalk& t) { return t.run(wire, code); }, wire, true, [wire, at, code = std::string(code)](json::Writer& w) {
        w.key("id").value(static_cast<i64>(wire)).key("at").value(static_cast<i64>(at)).key("code").value(code);
    });
}

void Kernel::value(u64 id, std::string_view expr) { ask("value", id, "expr", expr); }

void Kernel::variables(u64 id) {
    if (!link_) return;
    const u64 wire = link_->base + id;
    if (link_->talk) return link_->tell([wire](ShellTalk& t) { return t.variables(wire); }, wire, false);
    link_->send("{\"op\":\"vars\",\"id\":" + std::to_string(wire) + "}\n", wire);
}

void Kernel::complete(u64 id, std::string_view code, u32 pos) { ask("complete", id, "code", code, ",\"pos\":" + std::to_string(pos)); }
void Kernel::doc(u64 id, std::string_view expr) { ask("doc", id, "expr", expr); }
void Kernel::picture(u64 id, std::string_view expr, int fit) { ask("picture", id, "expr", expr, fit > 0 ? ",\"fit\":" + std::to_string(fit) : std::string()); }

// What is asked of the helper with a text (`name`'s) and `more` of its JSON.
void Kernel::ask(std::string_view op, u64 id, std::string_view name, std::string_view text, const std::string& more) {
    if (!link_ || link_->talk) return;
    const u64 wire = link_->base + id;
    std::string line = "{\"op\":\"" + std::string(op) + "\",\"id\":" + std::to_string(wire) + more + ",\"" + std::string(name) + "\":";
    json::quote(line, text);
    link_->send(line + "}\n", wire);
}

void Kernel::picture_part(u64 id, u64 of, int y0, int y1, int x0, int x1, int step) {
    if (!link_) return;
    const u64 wire = link_->base + id;
    char b[200];
    std::snprintf(b, sizeof b, "{\"op\":\"picture\",\"id\":%llu,\"of\":%llu,\"region\":[%d,%d,%d,%d,%d]}\n", static_cast<unsigned long long>(wire),
                  static_cast<unsigned long long>(link_->base + of), y0, y1, x0, x1, step);
    link_->send(b, wire);
}

void Kernel::interrupt() {
    if (!link_ || link_->ended) return;
    const i64 helper = link_->helper_pid;
    if (link_->talk) {  // (Ctrl+C to the shell and the program it runs: all its group, here and there)
        if (helper <= 0) return;
        link_->interrupted = true;
        if (link_->keeper) {
            std::lock_guard lock(link_->write_mu);
            return link_->say(kKeepSignal, {{"sig", std::to_string(SIGINT)}});
        }
        if (link_->pid > 0) ::kill(-link_->pid, SIGINT);
        std::lock_guard lock(link_->mu);
        if (link_->conn && link_->proc.id) link_->conn->kill(link_->proc.id, SIGINT);
        return;
    }
    if (link_->remote_dir.empty() && (helper > 0 || link_->pid > 0)) {  // (here: Ctrl+C to the helper itself, not to a uv that runs it)
        ::kill(helper > 0 ? static_cast<pid_t>(helper) : link_->pid, SIGINT);
        return;
    }
    link_->send("{\"op\":\"interrupt\"}\n");  // (there: it sends itself one)
}

void Kernel::belongs(const Owner& o) {
    if (o == owner_) return;
    owner_ = o;
    if (!link_) return;
    KeepFields f = {{"keep", o.keep ? "1" : "0"}, {"idle", std::to_string(o.idle_s)}};
    for (const auto& [name, value] : o.labels) f.emplace_back("label." + name, value);
    Link::Out out;
    out.type = kKeepBelongs, out.f = std::move(f);
    link_->send(std::move(out));
}

void Kernel::saved() {
    if (!link_ || !link_->keeper) return;
    u64 upto;
    {
        std::lock_guard lock(link_->mu);
        upto = link_->taken;
    }
    Link::Out out;
    out.type = kKeepMark, out.f = {{"upto", std::to_string(upto)}};
    link_->send(std::move(out));
}

void Kernel::waiting(const std::vector<Waiting>& cells, u32 columns) {
    if (!link_) return;
    std::lock_guard lock(link_->write_mu);
    if (std::ranges::equal(cells, link_->waits, [](const Waiting& a, const Waiting& b) { return a.cell == b.cell && a.code == b.code && a.at == b.at; })) return;
    link_->waits = cells, link_->waits_columns = columns;
    if (link_->up) link_->say_waits();
}

bool Kernel::kept(const std::string& at, std::vector<KernelKept>* out, std::string* why) {
    out->clear();
    std::string host, there;
    if (!split_remote(at, &host, &there)) {
        *out = kernel_kept_list();
        return true;
    }
    const std::shared_ptr<Remote> r = remote_for(at, &there, kRemoteWaitMs);
    if (!r) return *why = remote_error(at), false;
    if (r->agent_level() < kKeepLevel || remote_system(at).starts_with("Windows")) return true;  // (none can be)
    std::string text;
    if (!fs_run(at, sh_word(r->agent_path()) + " --kernels", &text, 20'000)) return *why = "the kernels on " + host + " cannot be listed", false;
    *out = kernel_kept_read(text);
    return true;
}

bool Kernel::end_kept(const std::string& at, const std::string& id) {
    std::string host, there;
    if (!split_remote(at, &host, &there)) return kernel_kept_end(id);
    const std::shared_ptr<Remote> r = remote_for(at, &there, kRemoteWaitMs);
    std::string text;
    return r && keep_good_id(id) && r->agent_level() >= kKeepLevel && fs_run(at, sh_word(r->agent_path()) + " --kernel-end " + id, &text, 20'000);
}

std::vector<Kernel::Event> Kernel::poll() {
    std::vector<Event> out;
    if (!link_) return out;
    std::lock_guard lock(link_->mu);
    out.assign(std::make_move_iterator(link_->queue.begin()), std::make_move_iterator(link_->queue.end()));
    link_->queue.clear();
    link_->taken = link_->queued_seq;
    return out;
}

bool Kernel::ended() const { return !link_ || link_->ended; }
i64 Kernel::pid() const { return link_ ? link_->helper_pid.load() : -1; }
bool Kernel::remote() const { return link_ && !link_->remote_dir.empty(); }

void Kernel::stop() {
    if (!link_) return;
    std::shared_ptr<Link> l = std::move(link_);
    l->stopping = l->ending = true;
    // Ended now, from here (a thread just started may not run before blit
    // itself has gone): its keeper told to; with none, here its whole group,
    // and there its program, whose input closing ends the helper too, should
    // uv be what was killed.
    if (l->keeper) {
        std::lock_guard lock(l->write_mu);
        l->say(kKeepEnd, {});
    } else {
        if (l->pid > 0) ::kill(-l->pid, SIGKILL);
        {
            std::lock_guard lock(l->mu);
            if (l->conn && l->proc.id) l->conn->kill(l->proc.id, SIGKILL);
        }
        std::lock_guard lock(l->write_mu);
        if (l->in >= 0 && l->in != l->out) ::close(l->in);
        l->in = -1;
        l->up = false;
    }
    std::thread([l = std::move(l)] { l->end(); }).detach();
}

void Kernel::leave() {
    if (!link_ || !link_->keeper || !owner_.keep) return stop();
    std::shared_ptr<Link> l = std::move(link_);
    l->stopping = true;
    std::thread([l = std::move(l)] { l->end(); }).detach();
}

std::string_view Kernel::helper() { return kHelper; }

Kernel::Ask Kernel::asker() const {
    std::shared_ptr<Link> l = link_;
    return [l](const std::string& fields, std::string* answer, int ms) {
        answer->clear();
        if (!l || l->ended) return false;
        const u64 id = l->ask_ids++;
        {
            std::lock_guard lock(l->ask_mu);
            l->asked[id];
        }
        l->send("{\"id\":" + std::to_string(id) + "," + fields + "}\n", id);
        std::unique_lock lock(l->ask_mu);
        const bool got = l->ask_cv.wait_for(lock, std::chrono::milliseconds(ms), [&] { return l->asked[id].has_value() || l->ended.load(); });
        if (got && l->asked[id]) *answer = std::move(*l->asked[id]);
        const bool ok = got && !answer->empty();
        l->asked.erase(id);
        return ok;
    };
}

namespace {

// clang-format off
const char kHelper[] = R"PY(# blit's notebook kernel: runs a notebook's cells for blit, one at a time,
# in IPython's shell when it can be imported, else in plain Python. blit
# and it talk in JSON lines over its standard input and output (the
# program's own output and errors are caught on their way there).
import ast, base64, builtins, json, linecache, os, signal, sys, tempfile, threading, time, traceback

out_lock = threading.Lock()
proto = os.fdopen(os.dup(1), "wb", buffering=0)  # (blit's, kept before the program's output is caught)
listen = os.fdopen(os.dup(0), "rb", buffering=0)
null = os.open(os.devnull, os.O_RDONLY)
os.dup2(null, 0)  # (the program reads nothing of blit's)
os.close(null)
sys.stdin = open(os.devnull)


def plain(o):  # (what JSON has no word for: bytes as base64, as a notebook keeps a picture)
    if isinstance(o, (bytes, bytearray, memoryview)):
        return base64.b64encode(bytes(o)).decode("ascii")
    return str(o)


def finite(o):  # (NaN and the infinities, which JSON has no word for, as null)
    if isinstance(o, float):
        return o if o == o and abs(o) != float("inf") else None
    if isinstance(o, dict):
        return {k: finite(v) for k, v in o.items()}
    if isinstance(o, (list, tuple)):
        return [finite(v) for v in o]
    return o


def send(msg):  # (a line of strict JSON, which blit reads: never NaN, which json.dumps writes by default)
    try:
        line = json.dumps(msg, default=plain, allow_nan=False)
    except ValueError:
        try:
            line = json.dumps(finite(msg), default=plain, allow_nan=False)
        except Exception as e:  # (a value that refers to itself, say: said, in place of it)
            if msg.get("type") != "output":
                return
            line = json.dumps({"type": "output", "id": msg.get("id", 0), "output": {"output_type": "stream", "name": "stderr",
                                                                                     "text": "blit could not send an output: %s\n" % e}})
    with out_lock:
        try:
            proto.write(line.encode() + b"\n")
        except OSError:
            os._exit(0)


def quiet():  # (threads of the helper's own take no Ctrl+C: it goes to the cell's)
    try:
        signal.pthread_sigmask(signal.SIG_BLOCK, {signal.SIGINT})
    except (AttributeError, ValueError, OSError):
        pass


# ------------------------------------------------------------ a Jupyter kernel's

# With BLIT_JUPYTER set, this helper runs no cells itself: it is a bridge to
# a Jupyter kernel, as blit's protocol in and Jupyter's out. BLIT_JUPYTER
# is a kernelspec's name (a kernel started here with jupyter_client, in
# the notebook's folder) or a Jupyter server's URL with its token
# (http://host:8888/?token=..., a kernel started there, BLIT_JUPYTER_KERNEL's
# kernelspec or the server's default, over its REST API and a websocket of
# the standard library's own). Cells run, their outputs come as the kernel
# sends them; Ctrl+C interrupts; completion and K are the kernel's. A
# Python kernel's variables and values are its own code's, run silently,
# its CSV printed and caught.

def jupyter_bridge(target):
    import queue, socket, ssl, struct, urllib.parse, urllib.request, uuid

    class Ws:
        """A websocket's client (RFC 6455): text frames out, masked; frames in,
        put together; pings answered."""
        def __init__(self, url, headers):
            u = urllib.parse.urlsplit(url)
            secure = u.scheme == "wss"
            port = u.port or (443 if secure else 80)
            s = socket.create_connection((u.hostname, port), timeout=30)
            if secure:
                s = ssl.create_default_context().wrap_socket(s, server_hostname=u.hostname)
            key = base64.b64encode(os.urandom(16)).decode()
            lines = ["GET %s HTTP/1.1" % ((u.path or "/") + ("?" + u.query if u.query else "")), "Host: %s:%d" % (u.hostname, port), "Upgrade: websocket",
                     "Connection: Upgrade", "Sec-WebSocket-Key: " + key, "Sec-WebSocket-Version: 13"] + ["%s: %s" % kv for kv in headers.items()]
            s.sendall(("\r\n".join(lines) + "\r\n\r\n").encode())
            buf = b""
            while b"\r\n\r\n" not in buf:
                got = s.recv(4096)
                if not got:
                    raise OSError("the server closed the connection")
                buf += got
            head, self.rest = buf.split(b"\r\n\r\n", 1)
            first = head.split(b"\r\n")[0].decode("latin-1")
            if " 101 " not in first + " ":
                raise OSError("the server would not open the kernel's websocket: " + first)
            s.settimeout(None)
            self.s, self.lock = s, threading.Lock()

        @staticmethod
        def xor(data, mask):
            n = len(data)
            if not n:
                return data
            m = (mask * (n // 4 + 1))[:n]
            return (int.from_bytes(data, "big") ^ int.from_bytes(m, "big")).to_bytes(n, "big")

        def take(self, n):
            while len(self.rest) < n:
                got = self.s.recv(1 << 16)
                if not got:
                    raise EOFError
                self.rest += got
            out, self.rest = self.rest[:n], self.rest[n:]
            return out

        def send(self, data, op=1):
            data = data.encode() if isinstance(data, str) else data
            n = len(data)
            head = bytes([0x80 | op]) + (bytes([0x80 | n]) if n < 126 else bytes([0x80 | 126]) + struct.pack(">H", n) if n < 65536 else bytes([0x80 | 127]) + struct.pack(">Q", n))
            mask = os.urandom(4)
            with self.lock:
                self.s.sendall(head + mask + self.xor(data, mask))

        def recv(self):
            parts = []
            while True:
                b0, b1 = self.take(2)
                op, n = b0 & 15, b1 & 127
                if n == 126:
                    n = struct.unpack(">H", self.take(2))[0]
                elif n == 127:
                    n = struct.unpack(">Q", self.take(8))[0]
                mask = self.take(4) if b1 & 128 else None
                data = self.take(n)
                if mask:
                    data = self.xor(data, mask)
                if op == 9:
                    self.send(data, 10)
                    continue
                if op == 10:
                    continue
                if op == 8:
                    raise EOFError
                parts.append((op, data))
                if b0 & 128:
                    return parts[0][0], b"".join(d for _, d in parts)

    def after_me(code, *args):
        # (blit ends the helper's group at once, with SIGKILL: a process of
        # its own session waits for the helper to go, then does what
        # close() would have, so the kernel does not outlive it.)
        watch = "import os, sys, time\nwhile True:\n    try:\n        os.kill(%d, 0)\n    except OSError:\n        break\n    try:\n        if open('/proc/%d/stat').read().rsplit(')', 1)[1].split()[0] == 'Z':\n            break\n    except OSError:\n        pass\n    time.sleep(0.5)\n" % (os.getpid(), os.getpid())
        try:
            import subprocess
            subprocess.Popen([sys.executable, "-c", watch + code] + [str(a) for a in args], start_new_session=True,
                             stdin=subprocess.DEVNULL, stdout=subprocess.DEVNULL, stderr=subprocess.DEVNULL, close_fds=True)
        except Exception:
            pass

    class Server:
        """A kernel started on a Jupyter server, talked to over its websocket."""
        def __init__(self, url, name):
            u = urllib.parse.urlsplit(url)
            q = urllib.parse.parse_qs(u.query)
            self.token = (q.get("token") or [os.environ.get("JUPYTER_TOKEN", "")])[0]
            self.base = "%s://%s%s" % (u.scheme, u.netloc, u.path.rstrip("/").removesuffix("/tree").removesuffix("/lab"))
            self.headers = {"Authorization": "token " + self.token} if self.token else {}
            if not name:
                name = self.http("GET", "/api/kernelspecs").get("default", "python3")
            self.kernel = self.http("POST", "/api/kernels", {"name": name})["id"]
            self.name = name
            after_me("import urllib.request\ntry:\n    urllib.request.urlopen(urllib.request.Request(sys.argv[1], method='DELETE', headers={'Authorization': 'token ' + sys.argv[2]} if sys.argv[2] else {}), timeout=10)\nexcept Exception:\n    pass\n",
                     self.base + "/api/kernels/" + self.kernel, self.token)
            self.session = uuid.uuid4().hex
            ws = ("wss" if u.scheme == "https" else "ws") + "://%s%s/api/kernels/%s/channels?session_id=%s" % (u.netloc, self.base[len(u.scheme) + 3 + len(u.netloc):], self.kernel, self.session)
            self.ws = Ws(ws, self.headers)
            self.iopub, self.shell = queue.Queue(), queue.Queue()
            threading.Thread(target=self.read, daemon=True).start()

        def http(self, method, path, body=None):
            req = urllib.request.Request(self.base + path, method=method, headers=dict(self.headers, **({"Content-Type": "application/json"} if body is not None else {})),
                                         data=json.dumps(body).encode() if body is not None else None)
            with urllib.request.urlopen(req, timeout=60) as r:
                text = r.read()
            return json.loads(text) if text else {}

        def read(self):
            quiet()
            try:
                while True:
                    op, data = self.ws.recv()
                    if op == 2:  # (a message with buffers: its JSON is the first of its parts)
                        n = struct.unpack("!I", data[:4])[0]
                        offs = struct.unpack("!%dI" % n, data[4:4 + 4 * n])
                        data = data[offs[0]:offs[1] if n > 1 else len(data)]
                    m = json.loads(data)
                    (self.iopub if m.get("channel") == "iopub" else self.shell).put(m)
            except Exception:
                self.iopub.put(None)
                self.shell.put(None)

        def request(self, kind, content, channel="shell"):
            mid = uuid.uuid4().hex
            self.ws.send(json.dumps({"header": {"msg_id": mid, "username": "blit", "session": self.session, "msg_type": kind, "version": "5.3",
                                                "date": time.strftime("%Y-%m-%dT%H:%M:%SZ", time.gmtime())},
                                     "parent_header": {}, "metadata": {}, "content": content, "channel": channel, "buffers": []}))
            return mid

        def interrupt(self):
            self.http("POST", "/api/kernels/%s/interrupt" % self.kernel)

        def close(self):
            try:
                self.http("DELETE", "/api/kernels/" + self.kernel)
            except Exception:
                pass

    class Local:
        """A kernel started here by jupyter_client, from its kernelspec."""
        def __init__(self, name, folder):
            from jupyter_client.manager import start_new_kernel
            self.km, self.kc = start_new_kernel(kernel_name=name, cwd=folder)
            self.name = name
            pid = getattr(getattr(self.km, "provisioner", None), "pid", None) or getattr(getattr(self.km, "kernel", None), "pid", None)
            if pid:  # (its own session, as jupyter_client starts it: its group ended after the helper)
                after_me("import signal\ntry:\n    os.killpg(int(sys.argv[1]), signal.SIGKILL)\nexcept Exception:\n    try:\n        os.kill(int(sys.argv[1]), signal.SIGKILL)\n    except Exception:\n        pass\n", pid)
            self.iopub, self.shell = queue.Queue(), queue.Queue()
            for get, into in ((self.kc.get_iopub_msg, self.iopub), (self.kc.get_shell_msg, self.shell)):
                threading.Thread(target=self.pump, args=(get, into), daemon=True).start()

        def pump(self, get, into):
            quiet()
            while True:
                try:
                    into.put(get(timeout=3600))
                except queue.Empty:
                    continue
                except Exception:
                    into.put(None)
                    return

        def request(self, kind, content, channel="shell"):
            msg = self.kc.session.msg(kind, content)
            self.kc.shell_channel.send(msg)
            return msg["header"]["msg_id"]

        def interrupt(self):
            self.km.interrupt_kernel()

        def close(self):
            try:
                self.km.shutdown_kernel(now=True)
            except Exception:
                pass

    def reply(k, mid, timeout=None):  # (the shell's answer to a request; others' dropped)
        while True:
            m = k.shell.get(timeout=timeout)
            if m is None:
                raise EOFError("the kernel's connection ended")
            if m.get("parent_header", {}).get("msg_id") == mid:
                return m["content"]

    try:
        k = Server(target, os.environ.get("BLIT_JUPYTER_KERNEL", "")) if target.startswith(("http://", "https://")) else Local(target, sys.argv[1] if len(sys.argv) > 1 else os.getcwd())
        info = reply(k, k.request("kernel_info_request", {}), 120)
    except BaseException as e:
        sys.stderr.write("the Jupyter kernel did not start: %s: %s\n" % (type(e).__name__, e))
        sys.stderr.flush()
        os._exit(1)
    lang = info.get("language_info", {}).get("name", "")
    send({"type": "ready", "pid": os.getpid(), "ipython": False, "jupyter": True, "version": "%s (%s)" % (k.name, lang or "?"), "python": info.get("implementation", k.name)})
    todo = queue.Queue()
    running = [False]

    def interrupt():
        quiet()
        try:
            k.interrupt()
        except Exception:
            pass

    # (Ctrl+C is the kernel's, not the bridge's, which waits for its answer.)
    signal.signal(signal.SIGINT, lambda signum, frame: running[0] and threading.Thread(target=interrupt, daemon=True).start())

    def reader():
        quiet()
        for line in listen:
            try:
                msg = json.loads(line)
            except ValueError:
                continue
            if msg.get("op") == "interrupt":
                if running[0]:
                    interrupt()
            else:
                todo.put(msg)
        k.close()
        os._exit(0)

    threading.Thread(target=reader, daemon=True).start()

    def execute(code, silent=False, each=None):
        """A cell run: each iopub message of it given to `each`, until the
        kernel is idle again; its reply's content. (IRkernel says nothing of
        what a silent run prints: R's is one only kept out of the history.)"""
        mid = k.request("execute_request", {"code": code, "silent": silent and lang.lower() != "r", "store_history": not silent, "user_expressions": {}, "allow_stdin": False, "stop_on_error": True})
        while True:
            m = k.iopub.get()
            if m is None:
                raise EOFError("the kernel's connection ended")
            if m.get("parent_header", {}).get("msg_id") != mid:
                continue
            kind, c = m.get("msg_type") or m["header"]["msg_type"], m.get("content", {})
            if kind == "status" and c.get("execution_state") == "idle":
                break
            if each:
                each(kind, c)
        return reply(k, mid)

    def caught(code):  # (what a silent run printed: a Python kernel's answer to blit)
        out, err = [], []

        def each(kind, c):
            if kind == "stream":
                (out if c.get("name") == "stdout" else err).append(c.get("text", ""))
            elif kind == "error":
                err.append("%s: %s" % (c.get("ename", ""), c.get("evalue", "")))
        execute(code, True, each)
        if err and not out:
            raise RuntimeError("".join(err).strip().splitlines()[-1])
        return "".join(out)

    count = 0
    while True:
        msg = todo.get()
        op, cell = msg.get("op"), msg.get("id", 0)
        try:
            if op == "run":
                running[0] = True
                started = [False]

                def each(kind, c):
                    if kind == "execute_input" and not started[0]:
                        started[0] = True
                        send({"type": "start", "id": cell, "count": c.get("execution_count", count)})
                    elif kind == "stream":
                        send({"type": "output", "id": cell, "output": {"output_type": "stream", "name": c.get("name", "stdout"), "text": c.get("text", "")}})
                    elif kind in ("display_data", "update_display_data"):
                        send({"type": "output", "id": cell, "output": {"output_type": "display_data", "data": c.get("data", {}), "metadata": c.get("metadata", {})}})
                    elif kind == "execute_result":
                        send({"type": "output", "id": cell, "output": {"output_type": "execute_result", "execution_count": c.get("execution_count"), "data": c.get("data", {}),
                                                                       "metadata": c.get("metadata", {})}})
                    elif kind == "error":
                        send({"type": "output", "id": cell, "output": {"output_type": "error", "ename": c.get("ename", ""), "evalue": c.get("evalue", ""), "traceback": c.get("traceback", [])}})
                    elif kind == "clear_output":
                        send({"type": "clear", "id": cell, "wait": bool(c.get("wait"))})
                try:
                    r = execute(msg.get("code", ""), False, each)
                finally:
                    running[0] = False
                count = r.get("execution_count", count) or count
                if not started[0]:
                    send({"type": "start", "id": cell, "count": count})
                send({"type": "done", "id": cell, "ok": r.get("status") == "ok", "count": count})
            elif op == "complete":
                code, pos = msg.get("code", ""), int(msg.get("pos", 0))
                c = reply(k, k.request("complete_request", {"code": code, "cursor_pos": pos}), 30)
                types = {t.get("text"): t.get("type", "") for t in c.get("metadata", {}).get("_jupyter_types_experimental", [])}
                send({"type": "value", "id": cell, "complete": True, "items": [[c.get("cursor_start", pos), t, types.get(t, "")] for t in c.get("matches", [])[:500]]})
            elif op == "doc":
                expr = msg.get("expr", "")
                c = reply(k, k.request("inspect_request", {"code": expr, "cursor_pos": len(expr), "detail_level": 0}), 30)
                import re
                text = re.sub(r"\x1b\[[0-9;]*m", "", c.get("data", {}).get("text/plain", ""))
                send({"type": "value", "id": cell, "expr": expr, "doc": True, "ok": bool(c.get("found")), "text": text, "error": "the kernel knows nothing of " + expr})
            elif (op == "vars" and lang.lower() in JUPYTER_VARS) or (op == "value" and lang == "python"):
                if op == "vars":
                    csv_text = caught(JUPYTER_VARS[lang.lower()])
                    send({"type": "value", "id": cell, "ok": True, "vars": True, "count": max(0, csv_text.count("\n") - 1), "csv": csv_text})
                else:
                    expr = msg.get("expr", "")
                    csv_text = caught(JUPYTER_VALUE.replace("BLIT_EXPR", json.dumps(expr)))
                    path = os.path.join(tempfile.gettempdir(), "blit-value-%d-%d.csv" % (os.getpid(), cell))
                    with open(path, "w", encoding="utf-8") as f:
                        f.write(csv_text)
                    rows = max(0, csv_text.count("\n") - 1)
                    send({"type": "value", "id": cell, "expr": expr, "ok": True, "path": path, "rows": rows, "cols": csv_text.split("\n", 1)[0].count(",") + 1, "cut": rows >= 100000})
            else:
                send({"type": "value", "id": cell, "ok": False, "expr": msg.get("expr", ""), "error": "not with a Jupyter kernel of %s's: blit asks that only of a Python kernel" % (lang or "another language")})
        except BaseException as e:
            if op == "run":
                send({"type": "output", "id": cell, "output": {"output_type": "error", "ename": type(e).__name__, "evalue": str(e), "traceback": ["%s: %s" % (type(e).__name__, e)]}})
                send({"type": "done", "id": cell, "ok": False, "count": count})
                if isinstance(e, EOFError):
                    os._exit(1)
            else:
                send({"type": "value", "id": cell, "ok": False, "expr": msg.get("expr", ""), "error": "%s: %s" % (type(e).__name__, e)})


# (What a Python kernel runs, silently, for blit's Variables and values, and
# one of R's or Julia's for the first: CSV printed, which the bridge catches.)
JUPYTER_VARS = {"python": r"""
def _blit_vars():
    import csv, sys, types
    ns = get_ipython().user_ns if 'get_ipython' in globals() else globals()
    hidden = set(getattr(get_ipython(), 'user_ns_hidden', {}) or {}) if 'get_ipython' in globals() else set()
    w = csv.writer(sys.stdout, lineterminator='\n')
    w.writerow(['name', 'type', 'shape', 'value'])
    rows = []
    for k, v in list(ns.items()):
        if k.startswith('_') or k in hidden or k in ('In', 'Out', 'exit', 'quit', 'get_ipython') or isinstance(v, (types.ModuleType, types.FunctionType, types.BuiltinFunctionType, type)):
            continue
        s = getattr(v, 'shape', None)
        shape = ' x '.join(str(n) for n in s) if isinstance(s, tuple) else str(len(v)) if hasattr(v, '__len__') and not isinstance(v, (str, bytes)) else ''
        try:
            text = ' '.join(repr(v).split())[:120]
        except Exception as e:
            text = '(%s)' % type(e).__name__
        rows.append([k, type(v).__name__, shape, text])
    w.writerows(sorted(rows, key=lambda r: r[0].lower()))
_blit_vars()
del _blit_vars
""", "r": r"""
local({
    q <- function(s) paste0('"', gsub('"', '""', substr(gsub("[[:space:]]+", " ", paste(s, collapse = " ")), 1, 120), fixed = TRUE), '"')
    cat("name,type,shape,value\n")
    for (n in ls(globalenv())) {
        v <- tryCatch(get(n, globalenv()), error = function(e) NULL)
        if (is.function(v)) next
        size <- if (!is.null(dim(v))) paste(dim(v), collapse = " x ") else if (length(v) != 1) length(v) else ""
        said <- if (is.atomic(v) && is.null(dim(v))) paste(format(head(v, 20)), collapse = " ") else if (is.list(v) && length(names(v))) paste0("$", names(v), collapse = " ") else trimws(utils::capture.output(utils::str(v, give.attr = FALSE, list.len = 4))[1])
        cat(q(n), q(class(v)[1]), q(size), q(said), sep = ",")
        cat("\n")
    }
})
""", "julia": r"""
let q = s -> "\"" * replace(first(replace(string(s), r"\s+" => " "), 120), "\"" => "\"\"") * "\""
    println("name,type,shape,value")
    for n in sort(names(Main; all = false, imported = false), by = n -> lowercase(string(n)))
        (isdefined(Main, n) && !startswith(string(n), "_") && !(n in (:Base, :Core, :Main, :In, :Out, :ans, :IJulia))) || continue
        v = getfield(Main, n)
        (v isa Module || v isa Function || v isa Type) && continue
        size_of = v isa AbstractArray ? join(size(v), " x ") : v isa Union{AbstractDict, Tuple, AbstractSet} ? length(v) : ""
        said = try sprint(show, v; context = :limit => true) catch e; string("(", nameof(typeof(e)), ")") end
        println(join((q(n), q(nameof(typeof(v))), q(size_of), q(said)), ","))
    end
end
"""}
JUPYTER_VALUE = r"""
def _blit_value(expr):
    import csv, sys
    x = eval(expr, get_ipython().user_ns if 'get_ipython' in globals() else globals())
    if hasattr(x, 'to_csv') and not hasattr(x, 'columns') and hasattr(x, 'to_frame'):
        x = x.to_frame()
    if hasattr(x, 'to_csv'):
        sys.stdout.write(x.head(100000).to_csv())
        return
    if hasattr(x, 'write_csv'):
        sys.stdout.write(x.head(100000).write_csv())
        return
    w = csv.writer(sys.stdout, lineterminator='\n')
    if hasattr(x, '__array__') and not isinstance(x, (list, tuple, dict, str)):
        import numpy as np
        a = np.asarray(x)
        if a.ndim > 2:
            raise TypeError('an array of %d dimensions: a table takes one or two' % a.ndim)
        a = a.reshape(-1, 1) if a.ndim < 2 else a
        w.writerow([''] + [str(j) for j in range(a.shape[1])])
        for i, r in enumerate(a[:100000]):
            w.writerow([i] + r.tolist())
        return
    if isinstance(x, (list, tuple)) and x and all(isinstance(r, dict) for r in x):
        cols = []
        for r in x:
            cols += [k for k in r if k not in cols]
        w.writerow([str(c) for c in cols])
        for r in x[:100000]:
            w.writerow([r.get(c, '') for c in cols])
        return
    if isinstance(x, (list, tuple)) and x and all(isinstance(r, (list, tuple)) for r in x):
        n = max(len(r) for r in x)
        w.writerow([str(j) for j in range(n)])
        for r in x[:100000]:
            w.writerow(list(r) + [''] * (n - len(r)))
        return
    if isinstance(x, (list, tuple)):
        w.writerow(['value'])
        for v in x[:100000]:
            w.writerow([v])
        return
    raise TypeError('not a table: ' + type(x).__module__.split('.')[0] + '.' + type(x).__name__)
_blit_value(BLIT_EXPR)
del _blit_value
"""


if os.environ.get("BLIT_JUPYTER"):
    jupyter_bridge(os.environ["BLIT_JUPYTER"])
    os._exit(0)


# ------------------------------------------------------------ output

cell = 0  # the cell running (blit's number for it)
io_lock = threading.RLock()
pending = {"stdout": [], "stderr": []}
pipes = {}  # the descriptors' read ends, and a decoder for each


def flush_streams():
    with io_lock:
        for name, (fd, dec) in pipes.items():
            while True:
                try:
                    b = os.read(fd, 65536)
                except BlockingIOError:
                    break
                except OSError:
                    break
                if not b:
                    break
                pending[name].append(dec.decode(b))
        for name in ("stdout", "stderr"):
            if pending[name]:
                text = "".join(pending[name])
                pending[name].clear()
                if text:
                    send({"type": "output", "id": cell, "output": {"output_type": "stream", "name": name, "text": text}})


class Stream:
    def __init__(self, name, fd):
        self.name, self.fd = name, fd
        self.encoding, self.errors = "utf-8", "replace"

    def write(self, s):
        if not isinstance(s, str):
            raise TypeError("write() argument must be str, not " + type(s).__name__)
        with io_lock:
            pending[self.name].append(s)
        return len(s)

    def writelines(self, lines):
        for s in lines:
            self.write(s)

    def flush(self):
        flush_streams()

    def isatty(self):
        return False

    def fileno(self):
        return self.fd

    def readable(self):
        return False

    def writable(self):
        return True

    def seekable(self):
        return False

    @property
    def closed(self):
        return False

    @property
    def buffer(self):  # (bytes written to it go out by the descriptor)
        return os.fdopen(os.dup(self.fd), "wb", buffering=0, closefd=True)


def catch(fd, name):  # the descriptor's output (a C library's, a program's the cell runs) caught too
    import codecs, fcntl
    r, w = os.pipe()
    os.dup2(w, fd)
    os.close(w)
    fcntl.fcntl(r, fcntl.F_SETFL, fcntl.fcntl(r, fcntl.F_GETFL) | os.O_NONBLOCK)
    pipes[name] = (r, codecs.getincrementaldecoder("utf-8")("replace"))


catch(1, "stdout")
catch(2, "stderr")
sys.stdout, sys.stderr = Stream("stdout", 1), Stream("stderr", 2)
sys.__stdout__, sys.__stderr__ = sys.stdout, sys.stderr


busy = threading.Event()  # (a cell is running: only then is there output to send)


def flusher():  # output sent as it comes, a few times a second
    quiet()
    while True:
        busy.wait()
        time.sleep(0.05)
        flush_streams()


# ------------------------------------------------------------ the shell

running = False


def on_interrupt(signum, frame):
    if running:
        raise KeyboardInterrupt


signal.signal(signal.SIGINT, on_interrupt)
os.chdir(sys.argv[1] if len(sys.argv) > 1 and sys.argv[1] else os.getcwd())
sys.path[0] = ""  # (the notebook's folder, not the helper's)
sys.argv = [""]

shell = None
try:
    import importlib.util
    if importlib.util.find_spec("matplotlib_inline"):  # (plots shown in the notebook, as Jupyter shows them)
        if os.environ.get("MPLBACKEND", "module://blit_mpl") == "module://blit_mpl":  # (blit's own, for its other processes: a notebook's are inline)
            os.environ["MPLBACKEND"] = "module://matplotlib_inline.backend_inline"
    from IPython.core.interactiveshell import InteractiveShell
    from IPython.core.displayhook import DisplayHook
    from IPython.core.displaypub import DisplayPublisher
    from traitlets import Type

    class Result(DisplayHook):
        def start_displayhook(self):
            self.bundle = None

        def write_output_prompt(self):
            pass

        def write_format_data(self, format_dict, md_dict=None):
            self.bundle = (format_dict, md_dict or {})

        def finish_displayhook(self):
            flush_streams()
            if self.bundle:
                send({"type": "output", "id": cell, "output": {"output_type": "execute_result", "execution_count": count,
                                                                "data": self.bundle[0], "metadata": self.bundle[1]}})
            self.bundle = None

    class Shown(DisplayPublisher):
        def publish(self, data, metadata=None, source=None, *, transient=None, update=False, **kw):
            flush_streams()
            send({"type": "output", "id": cell, "output": {"output_type": "display_data", "data": data, "metadata": metadata or {}}})

        def clear_output(self, wait=False):
            flush_streams()
            send({"type": "clear", "id": cell, "wait": bool(wait)})

    class Shell(InteractiveShell):
        displayhook_class = Type(Result)
        display_pub_class = Type(Shown)

        def _showtraceback(self, etype, evalue, stb):
            flush_streams()
            send({"type": "output", "id": cell, "output": {"output_type": "error", "ename": getattr(etype, "__name__", str(etype)),
                                                            "evalue": str(evalue), "traceback": list(stb)}})

        def enable_gui(self, gui=None):
            pass

    shell = Shell.instance()
    for scheme in ("Linux", "linux"):  # (a traceback in colour)
        try:
            shell.colors = scheme
            break
        except Exception:
            pass
except Exception:
    shell = None



class TextBars:
    """tqdm.notebook's bars drawn as text, as tqdm.auto draws them here:
    blit has no widgets to move, and a widget's bar would stay as it was
    when shown. (Put in front of Python's finders: only tqdm.notebook.)"""

    def find_spec(self, name, path=None, target=None):
        if name != "tqdm.notebook":
            return None
        import importlib.machinery
        spec = importlib.machinery.PathFinder.find_spec(name, path)
        if spec is None or spec.loader is None or not hasattr(spec.loader, "exec_module"):
            return spec
        run = spec.loader.exec_module

        def exec_module(module):
            run(module)
            from tqdm import std
            for n in ("tqdm", "tqdm_notebook"):
                setattr(module, n, std.tqdm)
            for n in ("trange", "tnrange"):
                setattr(module, n, std.trange)

        spec.loader.exec_module = exec_module
        return spec


sys.meta_path.insert(0, TextBars())

namespace = {"__name__": "__main__", "__builtins__": builtins}
count = 0

try:  # (Plotly's, Bokeh's and Altair's plots into the cell's output: blit's module for them, where blit gave it)
    import blit_web

    def publish(data, meta):
        if shell is not None:
            shell.display_pub.publish(data, meta)
            return
        flush_streams()
        send({"type": "output", "id": cell, "output": {"output_type": "display_data", "data": data, "metadata": meta}})

    blit_web.publish = publish
except ImportError:
    pass


def bundle(value):  # a value's richest forms, as IPython would give them (plain Python: those it says it has)
    data = {"text/plain": repr(value)}
    whole = getattr(type(value), "_repr_mimebundle_", None)  # (its own say of all of them, and their metadata)
    if callable(whole):
        try:
            got = whole(value)
            got, about = got if isinstance(got, tuple) else (got, {})
            if got:
                return dict(data, **got), about or {}
        except Exception:
            pass
    for mime, name in (("text/html", "_repr_html_"), ("text/markdown", "_repr_markdown_"), ("text/latex", "_repr_latex_"),
                       ("image/png", "_repr_png_"), ("image/jpeg", "_repr_jpeg_"), ("image/svg+xml", "_repr_svg_"), ("application/json", "_repr_json_")):
        method = getattr(type(value), name, None)
        if not callable(method):
            continue
        try:
            got = method(value)
        except Exception:
            continue
        if isinstance(got, tuple):
            got = got[0]
        if got is not None:
            data[mime] = got
    return data, {}


def shows_itself(value):  # (a value that displays itself, as IPython lets one: a Plotly figure)
    own = getattr(type(value), "_ipython_display_", None)
    if not callable(own):
        return False
    try:
        own(value)
        return True
    except Exception:
        return False


def display(*values, **kw):
    flush_streams()
    for v in values:
        if shows_itself(v):
            continue
        data, about = bundle(v)
        send({"type": "output", "id": cell, "output": {"output_type": "display_data", "data": data, "metadata": about}})


def run_plain(code):
    global count
    count += 1
    name = "<cell %d>" % count
    linecache.cache[name] = (len(code), None, code.splitlines(True), name)  # (its lines shown in a traceback)
    send({"type": "start", "id": cell, "count": count})
    namespace.setdefault("display", display)
    try:
        tree = ast.parse(code, name, "exec")
        last = tree.body.pop() if tree.body and isinstance(tree.body[-1], ast.Expr) else None
        exec(compile(tree, name, "exec"), namespace)
        if last is not None:
            value = eval(compile(ast.Expression(last.value), name, "eval"), namespace)
            if value is not None:
                namespace["_"] = value
                flush_streams()
                if not shows_itself(value):
                    data, about = bundle(value)
                    send({"type": "output", "id": cell, "output": {"output_type": "execute_result", "execution_count": count, "data": data, "metadata": about}})
        return True
    except BaseException as e:
        # (Only the cell's calls and those it made: not the helper's, nor
        # those that read it, before it ran.)
        frames = [f for f in traceback.extract_tb(e.__traceback__) if f.filename != __file__]
        while frames and not frames[0].filename.startswith("<cell"):
            frames.pop(0)
        lines = ["Traceback (most recent call last):\n"] + traceback.StackSummary.from_list(frames).format() if frames else []
        lines += traceback.format_exception_only(type(e), e)
        flush_streams()
        send({"type": "output", "id": cell, "output": {"output_type": "error", "ename": type(e).__name__, "evalue": str(e),
                                                        "traceback": [l.rstrip("\n") for l in lines]}})
        return False


def run_ipython(code):
    global count
    count = shell.execution_count
    send({"type": "start", "id": cell, "count": count})
    result = shell.run_cell(code, store_history=True)
    return result.error_before_exec is None and result.error_in_exec is None


# ------------------------------------------------------------ what a cell reads and writes

# Each top-level statement's names, as its text says: those it reads that
# it did not bind first, those it binds, and those it changes in place (an
# augmented assignment, an item or attribute set, a method that changes
# its object, inplace=True). For stale cells and for gathering the code
# behind a result: by name, so approximate (what a function call changes
# out of sight is not seen).
MUTATORS = {"append", "extend", "insert", "pop", "remove", "clear", "update", "sort", "reverse", "add", "discard",
            "setdefault", "popitem", "fill", "resize", "put", "itemset", "sort_values", "set_index", "reset_index"}


class Names(ast.NodeVisitor):
    def __init__(self):
        self.reads, self.defs, self.mods, self.bound, self.local = [], [], [], set(), []

    def read(self, n):
        if n not in self.bound and not any(n in s for s in self.local) and n not in self.reads:
            self.reads.append(n)

    def bind(self, n):
        if self.local:
            self.local[-1].add(n)
            return
        self.bound.add(n)
        if n not in self.defs:
            self.defs.append(n)

    def mod(self, n):
        if self.local and any(n in s for s in self.local):
            return
        self.read(n)
        if n not in self.mods:
            self.mods.append(n)

    def visit_Name(self, node):
        if isinstance(node.ctx, ast.Load):
            self.read(node.id)
        else:
            self.bind(node.id)

    def base(self, node):
        while isinstance(node, (ast.Attribute, ast.Subscript)):
            node = node.value
        return node.id if isinstance(node, ast.Name) else None

    def target(self, t):  # (an assignment's target: a name bound, an item or attribute set)
        if isinstance(t, (ast.Attribute, ast.Subscript)):
            b = self.base(t)
            self.visit(t.value)
            if isinstance(t, ast.Subscript):
                self.visit(t.slice)
            if b:
                self.mod(b)
        elif isinstance(t, (ast.Tuple, ast.List)):
            for e in t.elts:
                self.target(e)
        elif isinstance(t, ast.Starred):
            self.target(t.value)
        else:
            self.visit(t)

    def visit_Assign(self, node):
        self.visit(node.value)
        for t in node.targets:
            self.target(t)

    def visit_AnnAssign(self, node):
        if node.value is not None:
            self.visit(node.value)
        self.target(node.target)

    def visit_AugAssign(self, node):
        self.visit(node.value)
        if isinstance(node.target, ast.Name):
            self.mod(node.target.id)
        else:
            self.target(node.target)

    def visit_For(self, node):
        self.visit(node.iter)
        self.target(node.target)
        for n in node.body + node.orelse:
            self.visit(n)

    visit_AsyncFor = visit_For

    def visit_Call(self, node):
        f = node.func
        if isinstance(f, ast.Attribute) and (f.attr in MUTATORS or any(k.arg == "inplace" and isinstance(k.value, ast.Constant) and k.value.value is True for k in node.keywords)):
            b = self.base(f.value)
            if b:
                self.mod(b)
        self.generic_visit(node)

    def visit_Import(self, node):
        for a in node.names:
            self.bind(a.asname or a.name.split(".")[0])

    def visit_ImportFrom(self, node):
        for a in node.names:
            if a.name != "*":
                self.bind(a.asname or a.name)

    def scope(self, node, args, body):  # (a function's or lambda's: its arguments and what it binds its own)
        self.local.append(set(a.arg for a in args.posonlyargs + args.args + args.kwonlyargs) | {a.arg for a in (args.vararg, args.kwarg) if a})
        for n in body:
            self.visit(n)
        self.local.pop()

    def visit_FunctionDef(self, node):
        for d in node.decorator_list + node.args.defaults + [d for d in node.args.kw_defaults if d is not None]:
            self.visit(d)
        self.scope(node, node.args, node.body)
        self.bind(node.name)

    visit_AsyncFunctionDef = visit_FunctionDef

    def visit_Lambda(self, node):
        self.scope(node, node.args, [node.body])

    def visit_ClassDef(self, node):
        for d in node.decorator_list + node.bases + [k.value for k in node.keywords]:
            self.visit(d)
        self.local.append(set())
        for n in node.body:
            self.visit(n)
        self.local.pop()
        self.bind(node.name)

    def comprehension(self, node, parts):
        self.visit(node.generators[0].iter)  # (the first in the scope around it)
        self.local.append(set())
        for i, g in enumerate(node.generators):
            if i:
                self.visit(g.iter)
            self.visit(g.target)
            for c in g.ifs:
                self.visit(c)
        for p in parts:
            self.visit(p)
        self.local.pop()

    def visit_ListComp(self, node):
        self.comprehension(node, [node.elt])

    visit_SetComp = visit_GeneratorExp = visit_ListComp

    def visit_DictComp(self, node):
        self.comprehension(node, [node.key, node.value])

    def visit_Global(self, node):
        pass


def deps_of(code, ns):
    try:
        tree = ast.parse(code)
    except SyntaxError:
        try:
            tree = ast.parse(shell.transform_cell(code)) if shell is not None else None
        except Exception:
            tree = None
    if tree is None:
        return []
    known = set(ns)
    stmts = []
    for node in tree.body:
        v = Names()
        v.visit(node)
        # (Python's own names are no cell's: unless a cell has bound one.)
        reads = [n for n in v.reads if n in known or not hasattr(builtins, n)]
        stmts.append([node.lineno, getattr(node, "end_lineno", node.lineno) or node.lineno, reads, v.defs, v.mods])
    return stmts


def ids_of(ns):
    hidden = {"In", "Out", "get_ipython", "exit", "quit", "display"}
    return {k: id(v) for k, v in list(ns.items()) if not k.startswith("_") and k not in hidden}


# ------------------------------------------------------------ blit

import queue

todo = queue.Queue()
main_thread = threading.main_thread().ident


def reader():  # what blit asks; when blit has gone, so does this
    quiet()
    for line in listen:
        try:
            msg = json.loads(line)
        except ValueError:
            continue
        if msg.get("op") in ("run", "value", "doc", "picture", "complete", "vars") or str(msg.get("op", "")).startswith("table_"):
            todo.put(msg)
        elif msg.get("op") == "interrupt" and running:
            signal.pthread_kill(main_thread, signal.SIGINT)
    os._exit(0)


threading.Thread(target=reader, daemon=True).start()
threading.Thread(target=flusher, daemon=True).start()
send({"type": "ready", "pid": os.getpid(), "ipython": shell is not None, "version": sys.version.split()[0], "python": sys.executable})
def table_of(value):
    """A value as a table's rows: a DataFrame (pandas, polars), a pyarrow
    table, a NumPy array (1 or 2 dimensions), a dict of columns, a list of
    rows (dicts, or lists), or a list of values. (header, rows) or None."""
    kind = type(value).__module__.split(".")[0] + "." + type(value).__name__
    if kind in ("pandas.DataFrame", "pandas.Series"):
        frame = (value.to_frame() if kind == "pandas.Series" else value).reset_index()
        return [str(c) for c in frame.columns], frame.itertuples(index=False, name=None)
    if kind == "polars.DataFrame":
        return [str(c) for c in value.columns], value.iter_rows()
    if kind == "pyarrow.Table":
        return [str(c) for c in value.column_names], zip(*[c.to_pylist() for c in value.columns])
    if kind == "numpy.ndarray":
        if value.ndim == 1:
            return ["index", "value"], ((i, v) for i, v in enumerate(value.tolist()))
        if value.ndim == 2:
            return ["index"] + [str(i) for i in range(value.shape[1])], ([i] + r for i, r in enumerate(value.tolist()))
        return None
    if isinstance(value, dict) and value and all(isinstance(v, (list, tuple)) for v in value.values()):
        cols = list(value)
        return [str(c) for c in cols], zip(*[value[c] for c in cols])
    if isinstance(value, (list, tuple)) and value:
        if all(isinstance(r, dict) for r in value):
            cols = []
            for r in value:
                for k in r:
                    if k not in cols:
                        cols.append(k)
            return [str(c) for c in cols], ([r.get(c, "") for c in cols] for r in value)
        if all(isinstance(r, (list, tuple)) for r in value):
            width = max(len(r) for r in value)
            return [str(i) for i in range(width)], value
        return ["index", "value"], enumerate(value)
    return None


# ------------------------------------------------------------ the grid

grids = {}  # (frames shown in blit's table view, by their ids: their rows, order and figures asked for as they are shown)


class Grid:
    """A DataFrame (or what pandas makes one of) as blit's table view asks
    of it: its rows a block at a time, filtered and sorted here, found in
    and counted here; only what is drawn crosses. `view` is the rows shown,
    as positions in the frame, in their order."""

    def __init__(self, df):
        import numpy, pandas
        self.np, self.pd = numpy, pandas
        self.df = df
        idx = df.index
        self.with_index = not (isinstance(idx, pandas.RangeIndex) and idx.start == 0 and idx.step == 1)
        self.names = (["index" if idx.name is None else str(idx.name)] if self.with_index else []) + [str(c) for c in df.columns]
        self.view = numpy.arange(len(df))

    def column(self, c):
        if self.with_index:
            if c == 0:
                return self.pd.Series(self.df.index, copy=False)
            c -= 1
        return self.df.iloc[:, c].reset_index(drop=True)

    def kind(self, c):
        k = self.column(c).dtype.kind
        return "int" if k in "iu" else "float" if k == "f" else "text"

    def text(self, v):
        try:
            if self.pd.api.types.is_scalar(v) and self.pd.isna(v):
                return ""
        except (TypeError, ValueError):
            pass
        return str(v)

    def texts(self, s):  # (a column as text, nulls empty)
        return s.map(self.text) if s.dtype.kind == "O" else s.astype(str).where(~s.isna(), "")

    def rows(self, start, count):
        pos = self.view[start:start + count]
        cols = [self.column(c).iloc[pos] for c in range(len(self.names))]
        cells = [[self.text(v) for v in col.tolist()] for col in cols]
        return [list(r) for r in zip(*cells)] if cells else [[] for _ in pos], [int(p) for p in pos]

    def order(self, filters, col, asc, keep):
        np, pd = self.np, self.pd
        mask = np.ones(len(self.df), dtype=bool)
        for f in filters:
            s = self.column(f["col"])
            op, null = f["op"], s.isna().to_numpy() | (self.texts(s).str.strip().isin(["", "NULL", "null", "NaN", "nan"])).to_numpy()
            if op == "null":
                m = null
            elif op == "notnull":
                m = ~null
            elif op == "match":
                m = self.texts(s).str.contains(f["value"], regex=True, na=False).to_numpy() & ~null
            else:
                if f["numeric"]:
                    x = pd.to_numeric(s, errors="coerce").to_numpy(dtype=float)
                    num = ~np.isnan(x)
                    y = np.where(num, x, 0.0)
                    cmp = np.sign(y - f["num"])
                    t = self.texts(s).str.strip().to_numpy(dtype=object)
                    tcmp = np.array([(a > f["value"]) - (a < f["value"]) for a in t], dtype=float) if op in ("eq", "ne") else np.zeros(len(t))
                    cmp = np.where(num, cmp, tcmp)
                    valid = num if op not in ("eq", "ne") else np.ones(len(t), dtype=bool)
                else:
                    t = self.texts(s).str.strip().to_numpy(dtype=object)
                    v = f["value"]
                    cmp = np.array([(a > v) - (a < v) for a in t], dtype=float)
                    valid = np.ones(len(t), dtype=bool)
                m = valid & {"gt": cmp > 0, "ge": cmp >= 0, "lt": cmp < 0, "le": cmp <= 0, "eq": cmp == 0, "ne": cmp != 0}[op]
                m = np.where(null, op == "ne", m)
            mask &= m
        pos = np.flatnonzero(mask)
        if col >= 0:
            s = self.column(col).iloc[pos].reset_index(drop=True)
            try:
                by = s.sort_values(kind="stable", ascending=asc, na_position="last").index.to_numpy()
            except TypeError:
                by = self.texts(s).sort_values(kind="stable", ascending=asc).index.to_numpy()
            pos = pos[by]
        self.view = pos
        at = np.flatnonzero(pos == keep) if keep >= 0 else []
        return int(at[0]) if len(at) else -1

    def find(self, start, needle, col, forward):
        np = self.np
        case = needle != needle.lower()
        hit = np.zeros(len(self.view), dtype=bool)
        for c in ([col] if col >= 0 else range(len(self.names))):
            t = self.texts(self.column(c).iloc[self.view])
            hit |= t.str.contains(needle, regex=False, case=case, na=False).to_numpy()
        at = np.flatnonzero(hit)
        if not len(at):
            return -1
        if forward:
            after = at[at > start]
            return int(after[0] if len(after) else at[0])
        before = at[at < start]
        return int(before[-1] if len(before) else at[-1])

    def stats(self, col):
        np, pd = self.np, self.pd
        s = self.column(col).iloc[self.view]
        t = self.texts(s).str.strip()
        null = s.isna() | t.isin(["", "NULL", "null", "NaN", "nan"])
        out = {"col": col, "count": int(len(s)), "nulls": int(null.sum()), "numeric": self.kind(col) != "text"}
        kept = t[~null]
        distinct = kept.nunique()
        out["distinct"], out["distinct_more"] = int(min(distinct, 100000)), bool(distinct > 100000)
        if out["numeric"]:
            x = pd.to_numeric(s[~null], errors="coerce").dropna().to_numpy(dtype=float)
            if len(x):
                lo, hi = float(x.min()), float(x.max())
                out.update(min=lo, max=hi, mean=float(x.mean()), sd=float(x.std(ddof=1)) if len(x) > 1 else 0.0)
                b = np.minimum(15, ((x - lo) / (hi - lo) * 16).astype(int)) if hi > lo else np.zeros(len(x), dtype=int)
                out["bins"] = np.bincount(b, minlength=16).tolist()
        elif len(kept):
            lens = kept.str.len()
            out.update(shortest=str(kept.iloc[int(lens.to_numpy().argmin())]), longest=str(kept.iloc[int(lens.to_numpy().argmax())]))
        return out


def frame_of(value):
    """A value as a DataFrame for the grid, if pandas is there and it is one
    or can be made one cheaply; else None (it goes as a CSV)."""
    kind = type(value).__module__.split(".")[0] + "." + type(value).__name__
    if kind not in ("pandas.DataFrame", "pandas.Series", "polars.DataFrame", "pyarrow.Table", "numpy.ndarray"):
        return None
    try:
        import pandas
    except ImportError:
        return None
    try:
        if kind == "pandas.DataFrame":
            return value
        if kind == "pandas.Series":
            return value.to_frame()
        if kind in ("polars.DataFrame", "pyarrow.Table"):
            return value.to_pandas()
        if value.ndim in (1, 2):
            return pandas.DataFrame(value)
    except Exception:
        return None
    return None


def table_op(msg):
    op, of = msg["op"], msg.get("of", 0)
    out = {"type": "value", "id": msg.get("id", 0), "ok": True}
    if op == "table_close":
        grids.pop(of, None)
        return out
    g = grids.get(of)
    if g is None:
        out.update(ok=False, error="the frame is no longer kept (the kernel restarted?)")
        return out
    if op == "table_rows":
        out["rows"], out["numbers"] = g.rows(int(msg.get("start", 0)), int(msg.get("count", 256)))
    elif op == "table_order":
        out["kept"] = g.order(msg.get("filters", []), int(msg.get("col", -1)), bool(msg.get("asc", True)), int(msg.get("keep", -1)))
        out["rows"] = int(len(g.view))
    elif op == "table_find":
        out["found"] = g.find(int(msg.get("from", 0)), msg.get("needle", ""), int(msg.get("col", -1)), bool(msg.get("forward", True)))
    elif op == "table_stats":
        out["stats"] = g.stats(int(msg.get("col", 0)))
    return out


def value_table(msg):
    """'Show the value at the cursor': the value written as CSV (up to a
    million rows) where blit reads it; what it is, said."""
    import csv
    expr = msg.get("expr", "")
    ns = shell.user_ns if shell is not None else namespace
    out = {"type": "value", "id": msg.get("id", 0), "expr": expr}
    try:
        value = eval(compile(expr, "<value>", "eval"), ns)
    except BaseException as e:
        out.update(ok=False, error="%s: %s" % (type(e).__name__, e))
        return out
    out["kind"] = type(value).__module__.split(".")[0] + "." + type(value).__name__
    df = frame_of(value)
    if df is not None:  # (a frame: kept here, its rows asked for as they are shown)
        g = Grid(df)
        gid = msg.get("id", 0)
        grids[gid] = g
        while len(grids) > 8:
            del grids[next(iter(grids))]
        out.update(ok=True, grid=gid, rows=int(len(df)), columns=[[n, g.kind(c)] for c, n in enumerate(g.names)])
        return out
    shape = table_of(value)
    if shape is None:
        out.update(ok=False, error="not a table: " + out["kind"], text=repr(value)[:2000])
        return out
    header, rows = shape
    path = os.path.join(tempfile.gettempdir(), "blit-value-%d-%d.csv" % (os.getpid(), msg.get("id", 0)))
    n, most, cut = 0, 1000000, False
    with open(path, "w", newline="", encoding="utf-8") as f:
        w = csv.writer(f)
        w.writerow(header)
        for r in rows:
            if n >= most:
                cut = True
                break
            w.writerow(list(r))
            n += 1
    out.update(ok=True, path=path, rows=n, cols=len(header), cut=cut)
    return out


_mtimes = {}


def reload_changed(reload=True):
    """Autoreload (python.autoreload): the modules the cells imported from
    the notebook's folder (not from a venv's or the system's packages),
    changed on disk since they were last seen, imported again in place
    (importlib.reload, as IPython's %autoreload 2 does). Said in the cell's
    errors where one cannot be."""
    import importlib
    base = os.getcwd() + os.sep
    for name, m in list(sys.modules.items()):
        f = getattr(m, "__file__", None)
        if not f or not f.endswith(".py"):
            continue
        f = os.path.abspath(f)
        if not f.startswith(base) or "site-packages" in f or os.sep + ".venv" + os.sep in f:
            continue
        try:
            t = os.stat(f).st_mtime_ns
        except OSError:
            continue
        was = _mtimes.get(f)
        _mtimes[f] = t
        if reload and was is not None and was != t:
            try:
                importlib.reload(m)
            except Exception as e:
                sys.stderr.write("autoreload of %s: %s: %s\n" % (name, type(e).__name__, e))


def vars_of(msg):
    """'Show the notebook's variables': each name the cells made (not a
    module, a function or a class; not one starting with _), what it is,
    its shape (or length) and the start of its value, as a CSV's text."""
    import csv, io, reprlib, types
    ns = shell.user_ns if shell is not None else namespace
    hidden = set(getattr(shell, "user_ns_hidden", {}) or {}) if shell is not None else set()
    short = reprlib.Repr()
    short.maxstring, short.maxother, short.maxlist, short.maxdict, short.maxtuple, short.maxset = 80, 80, 5, 4, 5, 5
    rows = []
    for name, value in list(ns.items()):
        if name.startswith("_") or name in hidden or name in ("In", "Out", "exit", "quit", "get_ipython"):
            continue
        if isinstance(value, (types.ModuleType, types.FunctionType, types.BuiltinFunctionType, type)):
            continue
        kind = type(value).__name__
        shape = ""
        try:
            s = getattr(value, "shape", None)
            if isinstance(s, tuple):
                shape = " x ".join(str(n) for n in s)
            elif hasattr(value, "__len__") and not isinstance(value, (str, bytes)):
                shape = str(len(value))
        except BaseException:
            pass
        try:
            cols = getattr(value, "columns", None)
            if cols is not None and hasattr(value, "shape"):  # (a frame: its columns)
                text = ", ".join(str(c) for c in list(cols)[:8]) + (", ..." if len(cols) > 8 else "")
            elif hasattr(value, "dtype") and hasattr(value, "shape"):
                text = str(value.dtype)
            else:
                text = short.repr(value)
        except BaseException as e:
            text = "(%s)" % type(e).__name__
        rows.append([name, kind, shape, " ".join(text.split())[:120]])
    f = io.StringIO()
    w = csv.writer(f, lineterminator="\n")
    w.writerow(["name", "type", "shape", "value"])
    w.writerows(sorted(rows, key=lambda r: r[0].lower()))
    return {"type": "value", "id": msg.get("id", 0), "ok": True, "vars": True, "count": len(rows), "csv": f.getvalue()}


def doc_of(msg):
    """K in a notebook: the documentation of the value the name has, as
    pydoc writes it (help()'s text)."""
    import pydoc
    expr = msg.get("expr", "")
    ns = shell.user_ns if shell is not None else namespace
    out = {"type": "value", "id": msg.get("id", 0), "expr": expr, "doc": True}
    try:
        value = eval(compile(expr, "<doc>", "eval"), ns)
    except BaseException as e:
        out.update(ok=False, error="%s: %s" % (type(e).__name__, e))
        return out
    # (a string is a name to pydoc: its class's documentation, as help() of an instance would be)
    target = type(value) if isinstance(value, (str, bytes, int, float, bool)) else value
    out.update(ok=True, text=pydoc.render_doc(target, renderer=pydoc.plaintext))
    return out


def complete_of(msg):
    """Completion from the kernel: what its names and their values offer
    where the cursor is in the cell (a DataFrame's columns, a module's
    names, a dict's keys), as IPython's completer has them, else
    rlcompleter's. [start in the code, text, type] each, 500 at most."""
    import re
    code, pos = msg.get("code", ""), int(msg.get("pos", 0))
    out = {"type": "value", "id": msg.get("id", 0), "complete": True}
    items = []
    if shell is not None:
        try:
            from IPython.core.completer import provisionalcompleter
            with provisionalcompleter():
                for c in shell.Completer.completions(code, pos):
                    items.append([c.start, c.text, "" if c.type in (None, "<unknown>") else c.type])
                    if len(items) >= 500:
                        break
        except Exception:
            items = []
    if not items:
        import rlcompleter
        word = re.search(r"[A-Za-z_][A-Za-z0-9_.]*$|$", code[:pos]).group(0)
        c = rlcompleter.Completer(shell.user_ns if shell is not None else namespace)
        for i in range(500):
            try:
                got = c.complete(word, i)
            except Exception:
                break
            if got is None:
                break
            items.append([pos - len(word), got[:-1] if got.endswith("(") else got, "function" if got.endswith("(") else ""])
    out["items"] = items
    return out


held = {}  # (arrays shown as pictures from a remote kernel, by their ids: their parts asked for as they come on show)


def picture_of(msg):
    """An array as a picture: the value written as a .npy where blit reads
    it (2-D, or rows, columns and 1 to 4 channels), with its extent and NaN
    count for the range keys. With "fit" (a remote kernel's), the array kept
    and only its overview written, every step'th pixel; then its parts, with
    "of" (the first one's id) and "region" ([y0, y1, x0, x1, step])."""
    import numpy
    expr = msg.get("expr", "")
    ns = shell.user_ns if shell is not None else namespace
    out = {"type": "value", "id": msg.get("id", 0), "expr": expr, "picture": True}
    of = msg.get("of")
    if of is not None:
        out["part"] = True
        a = held.get(of)
        if a is None:
            out.update(ok=False, error="the array is no longer kept")
            return out
    else:
        try:
            a = numpy.asarray(eval(compile(expr, "<picture>", "eval"), ns))
        except BaseException as e:
            out.update(ok=False, error="%s: %s" % (type(e).__name__, e))
            return out
        if a.ndim == 3 and a.shape[0] in (1, 3, 4) and a.shape[2] > 4:  # (channels first, as torch has them)
            a = numpy.moveaxis(a, 0, -1)
        if a.ndim not in (2, 3) or (a.ndim == 3 and a.shape[2] > 4):
            out.update(ok=False, error="not a picture's shape: %s" % (a.shape,))
            return out
        finite = a[numpy.isfinite(a)] if a.dtype.kind == "f" else a
        out.update(shape=list(a.shape), dtype=str(a.dtype), lo=float(finite.min()) if finite.size else 0.0, hi=float(finite.max()) if finite.size else 0.0,
                   nans=int(numpy.isnan(a).sum()) if a.dtype.kind == "f" else 0)
    r = msg.get("region")
    fit = msg.get("fit")
    if fit and of is None:
        step = 1
        while max(a.shape[0], a.shape[1]) > fit * step:
            step *= 2
        out["step"] = step
        if step > 1:
            held[msg.get("id", 0)] = a
            while len(held) > 4:
                del held[next(iter(held))]
            r = [0, a.shape[0], 0, a.shape[1], step]
    if r:
        y0, y1, x0, x1, step = r
        a = a[y0:y1:step, x0:x1:step]
    if a.dtype.kind == "f" and a.dtype != numpy.float32:
        a = a.astype(numpy.float32)
    path = os.path.join(tempfile.gettempdir(), "blit-picture-%d-%d.npy" % (os.getpid(), of if of is not None else msg.get("id", 0)))
    if of is not None:
        path = path[:-4] + "-part.npy"
    numpy.save(path, numpy.ascontiguousarray(a))
    out.update(ok=True, path=path)
    return out


while True:
    msg = todo.get()
    cell = msg.get("id", 0)
    if msg.get("op") in ("value", "doc", "picture", "complete", "vars") or str(msg.get("op", "")).startswith("table_"):
        try:
            op = msg.get("op")
            if op.startswith("table_"):
                send(table_op(msg))
                continue
            send(doc_of(msg) if op == "doc" else vars_of(msg) if op == "vars" else picture_of(msg) if op == "picture" else complete_of(msg) if op == "complete" else value_table(msg))
        except BaseException as e:
            send({"type": "value", "id": cell, "ok": False, "error": "%s: %s" % (type(e).__name__, e)})
        continue
    if msg.get("columns"):  # (as wide as the view draws its outputs: a traceback's rules, a progress bar, pandas)
        os.environ["COLUMNS"] = str(msg["columns"])
    ok = False
    busy.set()
    ns = shell.user_ns if shell is not None else namespace
    try:
        stmts = deps_of(msg.get("code", ""), ns)
    except Exception:
        stmts = []
    before = ids_of(ns)
    try:
        running = True
        if msg.get("reload"):
            reload_changed()
        ok = run_ipython(msg.get("code", "")) if shell else run_plain(msg.get("code", ""))
        if msg.get("reload"):
            reload_changed(False)  # (what it imported: from now on, as it is now)
    except KeyboardInterrupt:  # (between the cell's end and here)
        pass
    finally:
        running = False
        busy.clear()
    try:
        sys.stdout.flush()
        sys.stderr.flush()
    except Exception:
        pass
    flush_streams()
    # (What it bound or changed that its text did not say: exec, a star import, a magic.)
    after = ids_of(ns)
    changed = sorted(k for k in set(before) | set(after) if before.get(k) != after.get(k))
    send({"type": "done", "id": cell, "ok": ok, "count": count, "stmts": stmts, "changed": changed})
)PY";
// clang-format on

}  // namespace

}  // namespace blit
