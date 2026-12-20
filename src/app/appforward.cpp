// Ports on another machine reached as ports here (forward.hpp): "Reach a
// port on the project's machine…" takes a port there (8000; a host and
// port as that machine names them, host:8000; or the port here first,
// 9000:localhost:8000, as ssh -L takes it) and listens for it here, on the
// same port number when no port here is named and that one is free, else
// on one the system gives. "Stop reaching a port on another machine…"
// lists them and stops the one chosen; each lasts until then, or until
// blit quits. What goes wrong with a connection made to one (nothing
// listens at the port there) is said on the bottom line as it happens.
#include <SDL3/SDL.h>

#include <cctype>
#include <cstdlib>
#include <cstring>
#include <algorithm>
#include <chrono>
#include <condition_variable>
#include <memory>
#include <mutex>
#include <thread>

#include "appforward.hpp"
#include "doc.hpp"
#include "forward.hpp"
#include "fsio.hpp"
#include "remote.hpp"
#include "wake.hpp"

namespace blit {

struct ForwardFeature::ForwardUi {
    std::vector<std::shared_ptr<Forward>> open;
    std::vector<std::shared_ptr<Reverse>> back;  // -R: ports there reaching ones here
    // The picker: what each row does (a port typed or listed, or a named
    // one), and the ports listening there, as the worker found them.
    struct Row {
        std::string host, typed;
    };
    std::vector<Row> rows;
    std::string host;  // the project's machine ("" for this one)
    std::mutex mu;
    std::vector<ListeningPort> listening;  // (mu)
    bool listed = false;                   // (mu)
    bool live = false;                     // the picker is open, its rows to be made again when they come
    std::string typed;
    std::jthread lister;
    // The Ports tab (0: not open) and what each of its lines is.
    u64 tab = 0;
    struct Line {
        u8 kind = 0;  // 1 a port reached here, 2 one there reaching one here, 3 one listening there
        size_t index = 0;
        u16 port = 0;
    };
    std::vector<Line> lines;
    // The project's machine's listening ports, looked at every few seconds
    // (remote.ports_detect): those found once the first look has been taken
    // are offered as they come.
    std::string watch_root, watch_host;
    std::jthread watcher;
    std::vector<ListeningPort> there;  // (mu) the latest look
    bool there_new = false;            // (mu) and it has not been taken in yet
    bool looked = false;               // (main thread) the first look taken in: what was listening then is not offered
    std::vector<u16> known;            // (main thread) the ports seen there so far
    std::vector<std::pair<std::string, u16>> printed;  // (main thread) the ports a terminal there printed that were offered: machine, port
    ~ForwardUi() {  // (one of its own threads may hold it last, for a moment: then that one is let go)
        for (std::jthread* t : {&lister, &watcher})
            if (t->joinable() && t->get_id() == std::this_thread::get_id()) t->detach();
    }
};

namespace {

void wake() {
    post_wake(Wake::kForward);
}

constexpr int kPortsEveryS = 5;  // (the project's machine's listening ports looked at that often)

bool all_digits(std::string_view s) { return !s.empty() && s.size() <= 5 && s.find_first_not_of("0123456789") == std::string_view::npos; }

std::string trimmed(std::string t) {
    while (!t.empty() && t.back() == ' ') t.pop_back();
    while (!t.empty() && t.front() == ' ') t.erase(0, 1);
    return t;
}

int port_number(std::string_view s) { return all_digits(s) ? std::atoi(std::string(s).c_str()) : 0; }

// What was typed for -L (a port there reached here): the target there, and
// the port here (0: none named).
bool parse_typed(std::string t, std::string* target, u16* local) {
    t = trimmed(std::move(t));
    *local = 0;
    if (all_digits(t)) {
        *target = "localhost:" + t;
        return std::atoi(t.c_str()) > 0 && std::atoi(t.c_str()) < 65536;
    }
    // A port here first: "9000:host:8000" (but "host:8000" and "[::1]:8000" are a target alone).
    if (const size_t colon = t.find(':'); colon != std::string::npos && all_digits(std::string_view(t).substr(0, colon)) &&
                                         t.find(':', colon + 1) != std::string::npos) {
        const int l = std::atoi(t.substr(0, colon).c_str());
        if (l <= 0 || l > 65535) return false;
        *local = static_cast<u16>(l);
        t.erase(0, colon + 1);
    }
    const size_t last = t.rfind(':');
    if (last == std::string::npos || last == 0 || !all_digits(std::string_view(t).substr(last + 1))) return false;
    const int port = std::atoi(t.c_str() + last + 1);
    if (port <= 0 || port > 65535) return false;
    *target = t;
    return true;
}

// And for -R (a port there reaching one here): "9000" (localhost:9000
// here), "9000:3000" (localhost:3000 here), "9000:host:3000".
bool parse_reverse(std::string t, u16* there, std::string* target) {
    t = trimmed(std::move(t));
    const size_t colon = t.find(':');
    const std::string_view first = std::string_view(t).substr(0, colon);
    const int p = port_number(first);
    if (!all_digits(first) || p > 65535) return false;  // (0: one that machine gives)
    *there = static_cast<u16>(p);
    if (colon == std::string::npos) return p > 0 && (*target = "localhost:" + t, true);
    const std::string rest = t.substr(colon + 1);
    if (const int q = port_number(rest); q > 0 && q < 65536) return *target = "localhost:" + rest, true;
    const size_t last = rest.rfind(':');
    const int q = last == std::string::npos || last == 0 ? 0 : port_number(std::string_view(rest).substr(last + 1));
    if (q <= 0 || q > 65535) return false;
    *target = rest;
    return true;
}

// "-R ..." or "-L ..." (or "R ...", "L ..."): which, and the rest.
bool reverse_of(std::string* t) {
    std::string s = trimmed(*t);
    for (const char* pre : {"-R ", "R ", "-r ", "r "})
        if (s.starts_with(pre)) return *t = s.substr(std::strlen(pre)), true;
    for (const char* pre : {"-L ", "L ", "-l ", "l "})
        if (s.starts_with(pre)) return *t = s.substr(std::strlen(pre)), false;
    *t = s;
    return false;
}

bool parses(std::string t) {
    std::string target;
    u16 n;
    return reverse_of(&t) ? parse_reverse(t, &n, &target) : parse_typed(t, &target, &n);
}

std::string lower(std::string s) {
    for (char& c : s) c = static_cast<char>(std::tolower(static_cast<unsigned char>(c)));
    return s;
}

}  // namespace

// The ports listening on a machine, as `ss -ltnpH` (Linux) or `lsof -nP
// -iTCP -sTCP:LISTEN` (macOS) print them: each port once (v4 and v6 the
// same), lowest first, with the program listening where the tool says.
std::vector<ListeningPort> listening_ports(std::string_view text) {
    std::vector<ListeningPort> out;
    auto add = [&](const std::string& addr, const std::string& program) {
        const size_t colon = addr.rfind(':');
        if (colon == std::string::npos) return;
        const int port = port_number(std::string_view(addr).substr(colon + 1));
        if (port <= 0 || port > 65535) return;
        std::string a = addr.substr(0, colon);
        if (a.size() > 1 && a.front() == '[') a = a.substr(1, a.size() - 2);
        if (a == "*" || a == "0.0.0.0" || a == "::") a = "all";
        else if (a == "127.0.0.1" || a == "::1" || a == "localhost") a = "loopback";
        for (ListeningPort& p : out)
            if (p.port == port) {
                if (p.program.empty()) p.program = program;
                if (p.where != a && a == "all") p.where = a;
                return;
            }
        out.push_back({static_cast<u16>(port), a, program});
    };
    size_t at = 0;
    while (at < text.size()) {
        size_t nl = text.find('\n', at);
        if (nl == std::string_view::npos) nl = text.size();
        const std::string line(text.substr(at, nl - at));
        at = nl + 1;
        std::vector<std::string> w;
        for (size_t i = 0; i < line.size();) {
            while (i < line.size() && (line[i] == ' ' || line[i] == '\t')) ++i;
            const size_t j = line.find_first_of(" \t", i);
            if (i < line.size()) w.push_back(line.substr(i, j == std::string::npos ? std::string::npos : j - i));
            i = j == std::string::npos ? line.size() : j;
        }
        if (w.size() >= 4 && w[0] == "LISTEN") {  // ss: LISTEN 0 4096 127.0.0.1:8888 0.0.0.0:* users:(("jupyter-lab",pid=12,fd=5))
            std::string program;
            if (w.size() >= 6) {
                const size_t q = w[5].find("((\"");
                if (q != std::string::npos) program = w[5].substr(q + 3, w[5].find('"', q + 3) - q - 3);
            }
            add(w[3], program);
        } else if (w.size() >= 10 && w.back() == "(LISTEN)" && w[0] != "COMMAND") {  // lsof: COMMAND PID USER FD TYPE DEVICE SIZE/OFF NODE NAME (LISTEN)
            std::string program = w[0];
            for (size_t k = 0; k + 2 < program.size(); ++k)  // (lsof's \x20 for a space)
                if (program.compare(k, 4, "\\x20") == 0) program.replace(k, 4, " ");
            add(w[w.size() - 2], program);
        }
    }
    std::ranges::sort(out, {}, &ListeningPort::port);
    return out;
}

void ForwardFeature::forward_pick() {
    const std::string root = workspace_.build_root();
    std::string host, there;
    const bool remote = split_remote(root, &host, &there);
    if (!remote && workspace_.config().remote_ports.empty()) return status_.notify("The project is on this machine: its ports are reached here as they are");
    if (!forwardui_) forwardui_ = std::make_shared<ForwardUi>();
    ForwardUi& u = *forwardui_;
    u.host = remote ? host : std::string();
    {
        std::lock_guard lock(u.mu);
        u.listening.clear();
        u.listed = false;
    }
    if (remote) {  // (the ports listening there, looked for meanwhile)
        auto ui = forwardui_;
        u.lister = std::jthread([ui, root](std::stop_token) {
            std::string out;
            fs_run(root, "if command -v ss >/dev/null 2>&1; then ss -ltnpH 2>/dev/null; else lsof -nP -iTCP -sTCP:LISTEN 2>/dev/null; fi", &out, 15000);
            std::vector<ListeningPort> found = listening_ports(out);
            {
                std::lock_guard lock(ui->mu);
                ui->listening = std::move(found);
                ui->listed = true;
            }
            wake();
        });
    }
    u.live = true;
    status_.find_live_rows(
        remote ? "Port on " + host + " to reach" : "Port to reach",
        [this](const std::string& typed) {
            forwardui_->typed = typed;
            forward_rows();
        },
        [this](int i) {
            ForwardUi& f = *forwardui_;
            f.live = false;
            if (i < 0 || static_cast<size_t>(i) >= f.rows.size()) return;
            const ForwardUi::Row row = f.rows[static_cast<size_t>(i)];
            if (row.host.empty()) return status_.notify("The project is on this machine: its ports are reached here as they are");
            forward_open(row.host, row.typed);
        });
}

// The picker's rows for what is typed: it, if it is a port; the named ports
// that have it; the ports listening there that have it.
void ForwardFeature::forward_rows() {
    ForwardUi& u = *forwardui_;
    const std::string typed = trimmed(u.typed), low = lower(typed);
    std::vector<std::string> items;
    u.rows.clear();
    if (!typed.empty() && parses(typed) && !u.host.empty()) {
        items.push_back(typed);
        u.rows.push_back({u.host, typed});
    }
    for (const auto& [name, p] : workspace_.config().remote_ports) {
        const std::string host = p.host.empty() ? u.host : p.host;
        const std::string row = name + "   " + p.forward + (host.empty() ? "" : " on " + host);
        if (!low.empty() && lower(row).find(low) == std::string::npos) continue;
        items.push_back(row);
        u.rows.push_back({host, p.forward});
    }
    std::lock_guard lock(u.mu);
    for (const ListeningPort& p : u.listening) {
        const std::string row = std::to_string(p.port) + (p.program.empty() ? "" : "   " + p.program) + (p.where == "all" ? "   (every address)" : "");
        if (!low.empty() && lower(row).find(low) == std::string::npos) continue;
        items.push_back(row);
        u.rows.push_back({u.host, std::to_string(p.port)});
    }
    status_.find_set_items(std::move(items));
}

void ForwardFeature::forward_open(const std::string& host, const std::string& typed_in) {
    std::string typed = typed_in;
    const bool reverse = reverse_of(&typed);
    if (!forwardui_) forwardui_ = std::make_shared<ForwardUi>();
    if (reverse) {
        u16 there = 0;
        std::string target;
        if (!parse_reverse(typed, &there, &target)) return status_.notify("Not a port: " + typed_in + " (-R PORT, -R PORT:PORT HERE, or -R PORT:HOST:PORT)", 1);
        for (const std::shared_ptr<Reverse>& r : forwardui_->back)
            if (r->host() == host && r->there() == there && there && r->target() == target) return status_.notify("localhost:" + std::to_string(there) + " on " + host + " reaches " + r->target() + " here already");
        std::shared_ptr<Reverse> r = Reverse::open(host, there, target);
        r->told = [] { wake(); };
        forwardui_->back.push_back(r);
        return;  // (said once it listens there: forward_sync)
    }
    std::string target;
    u16 local = 0;
    if (!parse_typed(typed, &target, &local)) return status_.notify("Not a port: " + typed_in + " (a port, HOST:PORT, or LOCAL:HOST:PORT; -R for one there reaching one here)", 1);
    for (const std::shared_ptr<Forward>& f : forwardui_->open)
        if (f->host() == host && f->target() == target && (!local || f->port() == local))
            return status_.notify(f->address() + " here reaches " + target + " on " + host + " already");
    std::string err;
    std::shared_ptr<Forward> f;
    std::string busy;
    if (local) {
        f = Forward::open(host, target, local, &err);
    } else {
        // (The same number here as there, when it is free.)
        const u16 same = static_cast<u16>(std::atoi(target.c_str() + target.rfind(':') + 1));
        f = Forward::open(host, target, same, &err);
        if (!f) {
            busy = " (" + err + ")";
            f = Forward::open(host, target, 0, &err);
        }
    }
    if (!f) return status_.notify("Cannot reach " + target + " on " + host + ": " + err, 1);
    f->told = [] { wake(); };
    forwardui_->open.push_back(f);
    status_.notify(f->address() + " here reaches " + target + " on " + host + busy);
    if (forwardui_->tab && panels_.tab_open(forwardui_->tab)) ports_fill();
}

void ForwardFeature::forward_stop_pick() {
    if (!forwardui_ || (forwardui_->open.empty() && forwardui_->back.empty())) return status_.notify("No port on another machine is being reached");
    std::vector<std::string> items;
    std::vector<std::weak_ptr<Forward>> which;
    std::vector<std::weak_ptr<Reverse>> which_back;
    for (const std::shared_ptr<Forward>& f : forwardui_->open) {
        const int n = f->connections();
        items.push_back(f->address() + "  " + f->target() + " on " + f->host() + (n ? "  " + std::to_string(n) + (n == 1 ? " connection" : " connections") : ""));
        which.push_back(f);
    }
    for (const std::shared_ptr<Reverse>& r : forwardui_->back) {
        const std::string st = r->state();
        items.push_back(r->address() + "  reaches " + r->target() + " here" + (st == "listening" ? "" : "  (" + st + ")"));
        which_back.push_back(r);
    }
    status_.choose("Stop reaching", std::move(items), [this, which, which_back](int i) {
        if (i < 0 || !forwardui_) return;
        if (static_cast<size_t>(i) < which.size()) {
            const std::shared_ptr<Forward> f = which[static_cast<size_t>(i)].lock();
            if (!f) return;
            const std::string said = f->address() + " no longer reaches " + f->target() + " on " + f->host();
            std::erase(forwardui_->open, f);
            return status_.notify(said);
        }
        const size_t k = static_cast<size_t>(i) - which.size();
        if (k >= which_back.size()) return;
        const std::shared_ptr<Reverse> r = which_back[k].lock();
        if (!r) return;
        const std::string said = r->address() + " no longer reaches " + r->target() + " here";
        std::erase(forwardui_->back, r);
        status_.notify(said);
    });
}

void ForwardFeature::forward_sync() {
    if (!forwardui_) return;
    ForwardUi& u = *forwardui_;
    for (const std::shared_ptr<Forward>& f : u.open)
        for (const std::string& e : f->take_errors()) status_.notify(e, 1);
    for (const std::shared_ptr<Reverse>& r : u.back) {
        for (const std::string& e : r->take_errors()) status_.notify(e, 1);
        const bool now = r->state() == "listening";
        if (now && !r->said) status_.notify(r->address() + " reaches " + r->target() + " here");
        r->said = now;
    }
    std::erase_if(u.back, [](const std::shared_ptr<Reverse>& r) { return r->state() == "failed"; });  // (why said above)
    // The ports listening on the project's machine, as the watcher last
    // found them: one that has begun listening since it first looked is
    // offered (a notebook's server, a web app run in a terminal).
    std::vector<ListeningPort> there;
    bool there_new = false;
    {
        std::lock_guard lock(u.mu);
        if ((there_new = u.there_new)) there = u.there, u.there_new = false;
    }
    if (there_new) {
        std::vector<u16> ports;
        std::vector<std::string> programs;
        for (const ListeningPort& p : there) ports.push_back(p.port), programs.push_back(p.program);
        ports_seen(u.watch_host, std::move(ports), std::move(programs));
    }
    if (u.tab && panels_.tab_open(u.tab)) ports_fill();
    bool listed;
    {
        std::lock_guard lock(u.mu);
        listed = u.listed;
        u.listed = false;
    }
    if (listed && u.live && status_.find_open()) forward_rows();
}

// ---------------------------------------------------------------- ports found, the Ports tab

// What the watcher found listening on `host`: ports new since its first
// look are offered on the bottom line, with a button that reaches them.
void ForwardFeature::ports_seen(const std::string& host, std::vector<u16> ports, std::vector<std::string> programs) {
    if (!forwardui_) return;
    ForwardUi& u = *forwardui_;
    for (size_t i = 0; i < ports.size(); ++i) {
        const u16 port = ports[i];
        if (std::ranges::find(u.known, port) != u.known.end()) continue;
        u.known.push_back(port);
        if (!u.looked) continue;  // (listening already when it was first looked at: not news)
        bool reached = false;
        for (const std::shared_ptr<Forward>& f : u.open) reached |= f->host() == host && f->target() == "localhost:" + std::to_string(port);
        if (reached) continue;
        const std::string what = std::to_string(port) + (programs[i].empty() ? "" : " (" + programs[i] + ")");
        status_.notify_act("Port " + what + " is listening on " + host, 0, "Reach it", [this, host, port] { forward_open(host, std::to_string(port)); });
    }
    std::erase_if(u.known, [&](u16 p) { return std::ranges::find(ports, p) == ports.end(); });  // (gone: offered again if it comes back)
    u.looked = true;
    if (u.tab && panels_.tab_open(u.tab)) ports_fill();
}

// Ports a terminal's programs on `host` printed that they listen on (a
// notebook's token URL, "listening on port 8000"): each offered once on
// the bottom line, with a button that reaches it and opens its address
// here, unless it is reached already. The poller does not offer it again.
void ForwardFeature::ports_printed(const std::string& host, std::vector<PrintedPort> ports) {
    if (host.empty() || !workspace_.config().ports_detect) return;
    if (!forwardui_) forwardui_ = std::make_shared<ForwardUi>();
    ForwardUi& u = *forwardui_;
    for (PrintedPort& p : ports) {
        const std::pair<std::string, u16> key{host, p.port};
        if (std::ranges::find(u.printed, key) != u.printed.end()) continue;
        u.printed.push_back(key);
        if (std::ranges::find(u.known, p.port) == u.known.end()) u.known.push_back(p.port);
        bool reached = false;
        for (const std::shared_ptr<Forward>& f : u.open) reached |= f->host() == host && f->target() == "localhost:" + std::to_string(p.port);
        if (reached) continue;
        const std::string what = p.url.empty() ? "Port " + std::to_string(p.port) : p.url;
        status_.notify_act(what + " was printed on " + host, 0, "Reach it", [this, host, port = p.port, url = p.url] { forward_browse(host, port, url); });
    }
}

// A port on `host` reached here (a forward of its own, unless one reaches
// it already), and its address opened in the browser here: `url` (as that
// machine printed it) with the host and port made the forward's.
void ForwardFeature::forward_browse(const std::string& host, u16 port, const std::string& url) {
    auto reaching = [&]() -> std::shared_ptr<Forward> {
        if (!forwardui_) return nullptr;
        for (const std::shared_ptr<Forward>& f : forwardui_->open)
            if (f->host() == host && f->target() == "localhost:" + std::to_string(port)) return f;
        return nullptr;
    };
    std::shared_ptr<Forward> f = reaching();
    if (!f) {
        forward_open(host, std::to_string(port));
        f = reaching();
    }
    if (f) panels_.open_url(url_reached(url, f->port()));
}

// The watcher, for the project's machine (started again when that changes;
// none for this machine, whose ports are reached as they are).
void ForwardFeature::ports_watch() {
    if (!workspace_.config().ports_detect) return;
    const std::string root = workspace_.build_root();
    std::string host, there;
    if (!split_remote(root, &host, &there)) return;
    if (!forwardui_) forwardui_ = std::make_shared<ForwardUi>();
    ForwardUi& u = *forwardui_;
    if (u.watch_root == root && u.watcher.joinable()) return;
    u.watcher = {};  // (the last one stopped)
    u.watch_root = root, u.watch_host = host;
    u.looked = false;
    u.known.clear();
    std::weak_ptr<ForwardUi> weak = forwardui_;
    u.watcher = std::jthread([weak, root, host](std::stop_token stop) {
        std::mutex m;
        std::condition_variable_any cv;
        while (!stop.stop_requested()) {
            // (Only while the connection is up: a look while the machine is
            // away would ask for it to be made again every few seconds, in
            // place of the waits that grow, and of a try at once when the
            // window comes to the front.)
            bool up = false;
            for (const std::shared_ptr<Remote>& r : Remote::all()) up |= r->host() == host && r->state() == Remote::kReady;
            std::string out;
            const bool ran = up && fs_run(root, "if command -v ss >/dev/null 2>&1; then ss -ltnpH 2>/dev/null; else lsof -nP -iTCP -sTCP:LISTEN 2>/dev/null; fi", &out, 15000);
            if (ran) {
                std::vector<ListeningPort> found = listening_ports(out);
                const std::shared_ptr<ForwardUi> ui = weak.lock();
                if (!ui) return;
                {
                    std::lock_guard lock(ui->mu);
                    ui->there = std::move(found);
                    ui->there_new = true;
                }
                wake();
            }
            std::unique_lock lock(m);
            cv.wait_for(lock, stop, std::chrono::seconds(kPortsEveryS), [] { return false; });
        }
    });
}

// "Show the ports": a tab of every port reached (from here to there, and
// from there to here) and of those listening on the project's machine,
// kept as they are. Enter on one reached opens it in the browser, on one
// listening there reaches it; Delete stops reaching one; a reaches another
// (as "Reach a port…").
void ForwardFeature::ports_open() {
    if (!forwardui_) forwardui_ = std::make_shared<ForwardUi>();
    panels_.view_open(&forwardui_->tab, "Ports");
    ports_watch();
    ports_fill();
}

void ForwardFeature::ports_fill() {
    ForwardUi& u = *forwardui_;
    Doc* d = docs_.find_doc(u.tab);
    if (!d) return;
    std::string text;
    std::vector<u32> off;
    std::vector<u8> style;
    u.lines.clear();
    auto line = [&](const std::string& t, u8 st, ForwardUi::Line l) {
        off.push_back(static_cast<u32>(text.size()));
        style.push_back(st);
        text += t + "\n";
        u.lines.push_back(l);
    };
    line("Reached here", 3, {});
    if (u.open.empty() && u.back.empty()) line("  none (a: reach a port)", 4, {});
    for (size_t i = 0; i < u.open.size(); ++i) {
        const Forward& f = *u.open[i];
        const int n = f.connections();
        line("  " + f.address() + "  \xE2\x86\x92 " + f.target() + " on " + f.host() + (n ? "  " + std::to_string(n) + (n == 1 ? " connection" : " connections") : ""), 0, {1, i, 0});
    }
    for (size_t i = 0; i < u.back.size(); ++i) {
        const Reverse& r = *u.back[i];
        line("  " + r.address() + "  \xE2\x86\x92 " + r.target() + " here" + (r.state() == "listening" ? "" : "  (" + r.state() + ")"), 0, {2, i, 0});
    }
    std::vector<ListeningPort> there;
    {
        std::lock_guard lock(u.mu);
        there = u.there;
    }
    if (!u.watch_host.empty()) {
        line("", 0, {});
        line("Listening on " + u.watch_host, 3, {});
        if (there.empty()) line("  none found yet", 4, {});
        for (const ListeningPort& p : there) {
            bool reached = false;
            for (const std::shared_ptr<Forward>& f : u.open) reached |= f->host() == u.watch_host && f->target() == "localhost:" + std::to_string(p.port);
            line("  " + std::to_string(p.port) + (p.program.empty() ? "" : "  " + p.program) + (p.where == "all" ? "  (every address)" : "") + (reached ? "  reached" : ""), reached ? 4 : 0, {3, 0, p.port});
        }
    }
    line("", 0, {});
    line("Enter: open in the browser, or reach it   Delete: stop   a: reach another", 4, {});
    panels_.view_fill(d->id, std::move(text), std::move(off), std::move(style), -1, 0);
}

bool ForwardFeature::ports_key(const SDL_KeyboardEvent& k) {
    if (!forwardui_ || !forwardui_->tab || !panels_.tab_in_front(forwardui_->tab)) return false;
    if (k.mod & (SDL_KMOD_CTRL | SDL_KMOD_GUI | SDL_KMOD_ALT)) return false;
    ForwardUi& u = *forwardui_;
    const u64 row = docs_.front_cursor_line();
    const ForwardUi::Line l = row < u.lines.size() ? u.lines[row] : ForwardUi::Line{};
    switch (k.key) {
        case SDLK_RETURN:
        case SDLK_KP_ENTER:
            if (l.kind == 1 && l.index < u.open.size()) panels_.open_url("http://" + u.open[l.index]->address() + "/");
            else if (l.kind == 3) forward_open(u.watch_host, std::to_string(l.port));
            return true;
        case SDLK_DELETE:
        case SDLK_BACKSPACE:
            if (l.kind == 1 && l.index < u.open.size()) {
                const std::shared_ptr<Forward> f = u.open[l.index];
                status_.notify(f->address() + " no longer reaches " + f->target() + " on " + f->host());
                std::erase(u.open, f);
            } else if (l.kind == 2 && l.index < u.back.size()) {
                const std::shared_ptr<Reverse> r = u.back[l.index];
                status_.notify(r->address() + " no longer reaches " + r->target() + " here");
                std::erase(u.back, r);
            }
            ports_fill();
            return true;
        case SDLK_A:
            if (k.mod & SDL_KMOD_SHIFT) return false;
            forward_pick();
            panels_.key_taken();
            return true;
        default: return false;
    }
}

// (The tests.) Every port being reached: its addresses, and its connections now.
std::string ForwardFeature::forward_dump() {
    if (!forwardui_ || (forwardui_->open.empty() && forwardui_->back.empty())) return "no ports reached";
    std::string out;
    for (const std::shared_ptr<Forward>& f : forwardui_->open)
        out += (out.empty() ? "" : " | ") + f->address() + " " + f->target() + " on " + f->host() + " " + std::to_string(f->connections());
    for (const std::shared_ptr<Reverse>& r : forwardui_->back)
        out += (out.empty() ? "" : " | ") + r->address() + " -> " + r->target() + " " + r->state();
    return out;
}

// (The tests.) Waits until each -R port listens there, or has failed.
bool ForwardFeature::forward_settled() const {
    if (!forwardui_) return true;
    for (const std::shared_ptr<Reverse>& r : forwardui_->back)
        if (r->state() != "listening" && r->state() != "failed") return false;
    return true;
}

}  // namespace blit
