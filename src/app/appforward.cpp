// Ports on another machine reached as ports here (forward.hpp): "Reach a
// port on the project's machine…" takes a port there (8000; a host and
// port as that machine names them, host:8000; or the port here first,
// 9000:localhost:8000, as ssh -L takes it) and listens for it here, on the
// same port number when no port here is named and that one is free, else
// on one the system gives. "Stop reaching a port on another machine…"
// lists them and stops the one chosen; each lasts until then, or until
// blit quits, and is reached again when the folder's session comes back.
// s in the Ports tab gives one a name (remote.ports.NAME, written into
// overrides.conf), which the box then offers. What goes wrong with a connection made to one (nothing
// listens at the port there) is said on the bottom line as it happens.
#include <SDL3/SDL.h>

#include <cctype>
#include <cstdlib>
#include <cstring>
#include <algorithm>
#include <chrono>
#include <condition_variable>
#include <map>
#include <memory>
#include <mutex>
#include <thread>

#include "appforward.hpp"
#include "config.hpp"
#include "doc.hpp"
#include "forward.hpp"
#include "fsio.hpp"
#include "hops.hpp"
#include "remote.hpp"
#include "strutil.hpp"
#include "threadstart.hpp"
#include "wake.hpp"

namespace blit {

struct ForwardFeature::ForwardUi {
    std::vector<std::shared_ptr<Forward>> open;
    std::vector<std::shared_ptr<Reverse>> back;  // -R: ports there reaching ones here
    std::map<const void*, std::string> folder;   // the session folder each was reached in, by its address
    // The picker: what each row does (a port typed or listed, or a named
    // one), and the ports listening there, as the worker found them.
    struct Row {
        std::string host, typed;
    };
    std::vector<Row> rows;
    std::string host;  // the project's machine ("" for this one)
    std::vector<ListeningPort> listening;
    bool live = false;                     // the picker is open, its rows to be made again when they come
    std::string typed;
    std::stop_source lister;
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
    std::mutex mu;
    std::vector<ListeningPort> there;  // (mu) the latest look
    bool there_new = false;            // (mu) and it has not been taken in yet
    bool looked = false;               // (main thread) the first look taken in: what was listening then is not offered
    std::vector<u16> known;            // (main thread) the ports seen there so far
    std::vector<std::pair<std::string, u16>> printed;  // (main thread) the ports a terminal there printed that were offered: machine, port
    ~ForwardUi() {  // (its own thread may hold it last, for a moment: then that one is let go)
        if (watcher.joinable() && watcher.get_id() == std::this_thread::get_id()) watcher.detach();
    }
};

namespace {

void wake() {
    post_wake(Wake::kForward);
}

// A look that is no longer wanted: told to stop, and not waited for (its
// machine may be slow to answer, or away). It holds what it uses.
void let_go(std::jthread& t) {
    if (!t.joinable()) return;
    t.request_stop();
    t.detach();
}

constexpr int kPortsEveryS = 5;  // (the project's machine's listening ports looked at that often)

ConfigValue setting_text(const std::string& s) {
    ConfigValue v;
    v.kind = ConfigValue::kText;
    v.text = s;
    return v;
}

std::string trimmed(std::string t) { return std::string(str_trim(t, " ")); }

}  // namespace

void ForwardFeature::forward_pick() {
    const std::string root = workspace_.build_root();
    std::string host, there;
    const bool remote = split_remote(root, &host, &there);
    if (!remote && workspace_.config().remote_ports.empty()) return status_.notify("The project is on this machine: its ports are reached here as they are");
    if (!forwardui_) forwardui_ = std::make_shared<ForwardUi>();
    ForwardUi& u = *forwardui_;
    u.host = remote ? host : std::string();
    u.lister.request_stop();
    u.listening.clear();
    if (remote) {  // (the ports listening there, looked for meanwhile)
        u.lister = tasks_.job([this, root](const std::stop_token& stop) -> std::function<void()> {
            std::string out;
            fs_run(root, std::string(kListeningCommand), &out, 15000, stop);
            return [this, stop, found = listening_ports(out)] {
                if (stop.stop_requested()) return;  // (another has been asked since)
                forwardui_->listening = found;
                if (forwardui_->live && status_.find_open()) forward_rows();
            };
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
    const std::string typed = trimmed(u.typed), low = str_lower(typed);
    std::vector<std::string> items;
    u.rows.clear();
    if (!typed.empty() && forward_spec_parses(typed) && !u.host.empty()) {
        items.push_back(typed);
        u.rows.push_back({u.host, typed});
    }
    for (const auto& [name, p] : workspace_.config().remote_ports) {
        const std::string host = p.host.empty() ? u.host : p.host;
        const std::string row = name + "   " + p.forward + (host.empty() ? "" : " on " + hop_label(host));
        if (!low.empty() && str_lower(row).find(low) == std::string::npos) continue;
        items.push_back(row);
        u.rows.push_back({host, p.forward});
    }
    for (const ListeningPort& p : u.listening) {
        const std::string row = std::to_string(p.port) + (p.program.empty() ? "" : "   " + p.program) + (p.where == "all" ? "   (every address)" : "");
        if (!low.empty() && str_lower(row).find(low) == std::string::npos) continue;
        items.push_back(row);
        u.rows.push_back({u.host, std::to_string(p.port)});
    }
    status_.find_set_items(std::move(items));
}

void ForwardFeature::forward_open(const std::string& host, const std::string& typed) {
    const Reached r = reach(host, typed, session_.session_folder(), false);
    if (!r.said.empty()) status_.notify(r.said, r.ok ? 0 : 1);
    if (r.ok && forwardui_->tab && panels_.tab_open(forwardui_->tab)) ports_fill();
}

// `any_port`: where the port named here is taken, one the system gives.
ForwardFeature::Reached ForwardFeature::reach(const std::string& host, const std::string& typed_in, const std::string& folder, bool any_port) {
    std::string typed = typed_in;
    const bool reverse = forward_spec_reverse(&typed);
    if (!forwardui_) forwardui_ = std::make_shared<ForwardUi>();
    if (reverse) {
        u16 there = 0;
        std::string target;
        if (!forward_spec_remote(typed, &there, &target)) return {"Not a port: " + typed_in + " (-R PORT, -R PORT:PORT HERE, or -R PORT:HOST:PORT)"};
        for (const std::shared_ptr<Reverse>& r : forwardui_->back)
            if (r->host() == host && r->there() == there && there && r->target() == target) return {"localhost:" + std::to_string(there) + " on " + hop_label(host) + " reaches " + r->target() + " here already", true};
        std::shared_ptr<Reverse> r = Reverse::open(host, there, target, [] { wake(); });
        forwardui_->folder[r.get()] = folder;
        forwardui_->back.push_back(r);
        listed("Port " + std::to_string(there) + " there reaches " + target + " here", host, r.get());
        return {{}, true};  // (said once it listens there: forward_sync)
    }
    std::string target;
    u16 local = 0;
    if (!forward_spec_local(typed, &target, &local)) return {"Not a port: " + typed_in + " (a port, HOST:PORT, or LOCAL:HOST:PORT; -R for one there reaching one here)"};
    for (const std::shared_ptr<Forward>& f : forwardui_->open)
        if (f->host() == host && f->target() == target && (!local || f->port() == local))
            return {f->address() + " here reaches " + target + " on " + hop_label(host) + " already", true};
    std::string err;
    std::shared_ptr<Forward> f;
    std::string busy;
    // (The same number here as there, when none is named and it is free.)
    f = Forward::open(host, target, local ? local : static_cast<u16>(std::atoi(target.c_str() + target.rfind(':') + 1)), &err);
    if (!f && (!local || any_port)) {
        busy = " (" + err + ")";
        f = Forward::open(host, target, 0, &err);
    }
    if (!f) return {"Cannot reach " + target + " on " + hop_label(host) + ": " + err};
    f->told = [] { wake(); };
    forwardui_->folder[f.get()] = folder;
    forwardui_->open.push_back(f);
    listed(f->address() + " reaches " + target, host, f.get());
    return {f->address() + " here reaches " + target + " on " + hop_label(host) + busy, true};
}

std::vector<std::pair<std::string, std::string>> ForwardFeature::reached(const std::string& folder) const {
    std::vector<std::pair<std::string, std::string>> out;
    if (!forwardui_) return out;
    const ForwardUi& u = *forwardui_;
    const auto here = [&](const void* of) {
        const auto it = u.folder.find(of);
        return it != u.folder.end() && it->second == folder;
    };
    for (const std::shared_ptr<Forward>& f : u.open)
        if (here(f.get())) out.emplace_back(f->host(), std::to_string(f->port()) + ":" + f->target());
    for (const std::shared_ptr<Reverse>& r : u.back)
        if (here(r.get())) out.emplace_back(r->host(), "-R " + std::to_string(r->there()) + ":" + r->target());
    return out;
}

void ForwardFeature::reach_again(const std::string& folder, const std::vector<std::pair<std::string, std::string>>& ports) {
    const size_t had = forwardui_ ? forwardui_->open.size() : 0;
    std::string last;
    for (const auto& [host, spec] : ports) {
        const Reached r = reach(host, spec, folder, true);
        if (!r.ok) status_.notify(r.said, 1);
        else if (!r.said.empty()) last = r.said;
    }
    const size_t now = forwardui_ ? forwardui_->open.size() - had : 0;
    if (now == 0) return;  // (none, those reached already, or ones there: each of these said as it listens)
    status_.notify(now == 1 ? last : std::to_string(now) + " ports on other machines are reached again (\"Show the ports\")");
    if (forwardui_->tab && panels_.tab_open(forwardui_->tab)) ports_fill();
}

// A port reached given a name, which "Reach a port…" then offers.
void ForwardFeature::preset_save(const std::string& host, const std::string& spec) {
    status_.ask("Name to keep " + spec + " on " + hop_label(host) + " under", {}, [this, host, spec](const std::string& typed) -> std::string {
        const std::string name = trimmed(typed);
        if (name.empty()) return {};
        // (A key of overrides.conf's, and of init.lua's blit.opt.remote.ports.)
        if (!std::ranges::all_of(name, [](unsigned char c) { return std::isalnum(c) || c == '_' || c == '-'; })) return "A port's name is of letters, digits, - and _";
        const std::map<std::string, PortPreset>& named = workspace_.config().remote_ports;
        if (const auto it = named.find(name); it != named.end() && !(it->second == PortPreset{host, spec}) &&
                                              !status_.confirm(name + " is " + it->second.forward + (it->second.host.empty() ? "" : " on " + hop_label(it->second.host)) + " now. Put " + spec + " on " + hop_label(host) + " in its place?", "Replace"))
            return {};
        session_.setting_write("remote.ports." + name + ".host", setting_text(host));
        session_.setting_write("remote.ports." + name + ".forward", setting_text(spec));
        const auto now = workspace_.config().remote_ports.find(name);
        if (now != workspace_.config().remote_ports.end() && now->second == PortPreset{host, spec}) status_.notify("Saved as " + name + " in overrides.conf: \"Reach a port on the project's machine\xE2\x80\xA6\" offers it");
        return {};
    });
}

// A port reached, on the list of running jobs until it no longer is.
void ForwardFeature::listed(const std::string& name, const std::string& host, const void* port) {
    const auto is = [port](const auto& p) { return p.get() == port; };
    running_jobs().begin({.name = name, .kind = "port", .machine = hop_label(host), .live = [this, is] { return std::ranges::any_of(forwardui_->open, is) || std::ranges::any_of(forwardui_->back, is); }, .stop = [this, is] {
        std::erase_if(forwardui_->open, is), std::erase_if(forwardui_->back, is);
        if (forwardui_->tab && panels_.tab_open(forwardui_->tab)) ports_fill();
    }, .quiet = true});
}

void ForwardFeature::forward_stop_pick() {
    if (!forwardui_ || (forwardui_->open.empty() && forwardui_->back.empty())) return status_.notify("No port on another machine is being reached");
    std::vector<std::string> items;
    std::vector<std::weak_ptr<Forward>> which;
    std::vector<std::weak_ptr<Reverse>> which_back;
    for (const std::shared_ptr<Forward>& f : forwardui_->open) {
        const int n = f->connections();
        items.push_back(f->address() + "  " + f->target() + " on " + hop_label(f->host()) + (n ? "  " + std::to_string(n) + (n == 1 ? " connection" : " connections") : ""));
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
            const std::string said = f->address() + " no longer reaches " + f->target() + " on " + hop_label(f->host());
            std::erase(forwardui_->open, f);
            if (forwardui_->tab && panels_.tab_open(forwardui_->tab)) ports_fill();  // (its rows are by number)
            return status_.notify(said);
        }
        const size_t k = static_cast<size_t>(i) - which.size();
        if (k >= which_back.size()) return;
        const std::shared_ptr<Reverse> r = which_back[k].lock();
        if (!r) return;
        const std::string said = r->address() + " no longer reaches " + r->target() + " here";
        std::erase(forwardui_->back, r);
        if (forwardui_->tab && panels_.tab_open(forwardui_->tab)) ports_fill();
        status_.notify(said);
    });
}

void ForwardFeature::forward_sync() {
    if (!forwardui_) return;
    ForwardUi& u = *forwardui_;
    if (u.watcher.joinable()) ports_watch();  // (the project is on another machine now, or on this one)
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

// The watcher let go of, and what it found: the project is on this machine
// or another one now, or ports are not looked for any more.
void ForwardFeature::ports_unwatch() {
    if (!forwardui_ || !forwardui_->watcher.joinable()) return;
    ForwardUi& u = *forwardui_;
    let_go(u.watcher);
    {
        std::lock_guard lock(u.mu);
        u.there.clear();
        u.there_new = false;
    }
    u.watch_root.clear(), u.watch_host.clear();
    u.looked = false;
    u.known.clear();
    if (u.tab && panels_.tab_open(u.tab)) ports_fill();
}

// The watcher, for the project's machine (started again when that changes;
// none for this machine, whose ports are reached as they are).
void ForwardFeature::ports_watch() {
    const std::string root = workspace_.build_root();
    std::string host, there;
    if (!workspace_.config().ports_detect || !split_remote(root, &host, &there)) return ports_unwatch();
    if (!forwardui_) forwardui_ = std::make_shared<ForwardUi>();
    ForwardUi& u = *forwardui_;
    if (u.watch_root == root && u.watcher.joinable()) return;
    ports_unwatch();
    u.watch_root = root, u.watch_host = host;
    if (u.tab && panels_.tab_open(u.tab)) ports_fill();  // (its rows were the last machine's)
    std::weak_ptr<ForwardUi> weak = forwardui_;
    u.watcher = jthread_start([weak, root, host](std::stop_token stop) {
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
            const bool ran = up && fs_run(root, std::string(kListeningCommand), &out, 15000, stop);
            if (ran) {
                std::vector<ListeningPort> found = listening_ports(out);
                const std::shared_ptr<ForwardUi> ui = weak.lock();
                if (!ui) return;
                {
                    std::lock_guard lock(ui->mu);
                    if (stop.stop_requested()) return;  // (it watches another machine now)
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
// (as "Reach a port…"); s keeps one under a name.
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
        line("  " + f.address() + "  \xE2\x86\x92 " + f.target() + " on " + hop_label(f.host()) + (n ? "  " + std::to_string(n) + (n == 1 ? " connection" : " connections") : ""), 0, {1, i, 0});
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
    line("Enter: open in the browser, or reach it   Delete: stop", 4, {});
    line("a: reach another   s: save under a name", 4, {});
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
                status_.notify(f->address() + " no longer reaches " + f->target() + " on " + hop_label(f->host()));
                std::erase(u.open, f);
            } else if (l.kind == 2 && l.index < u.back.size()) {
                const std::shared_ptr<Reverse> r = u.back[l.index];
                status_.notify(r->address() + " no longer reaches " + r->target() + " here");
                std::erase(u.back, r);
            }
            ports_fill();
            return true;
        case SDLK_S:
            if (k.mod & SDL_KMOD_SHIFT) return false;
            if (l.kind == 1 && l.index < u.open.size()) preset_save(u.open[l.index]->host(), forward_spec_text(false, u.open[l.index]->port(), u.open[l.index]->target()));
            else if (l.kind == 2 && l.index < u.back.size()) preset_save(u.back[l.index]->host(), forward_spec_text(true, u.back[l.index]->there(), u.back[l.index]->target()));
            else if (l.kind == 3) preset_save(u.watch_host, std::to_string(l.port));
            else status_.notify("Put the cursor on a port to save it under a name");
            panels_.key_taken();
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
        out += (out.empty() ? "" : " | ") + f->address() + " " + f->target() + " on " + hop_label(f->host()) + " " + std::to_string(f->connections());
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
