// Another machine's folder watched (remotewatch.hpp).
#include "remotewatch.hpp"

#include <algorithm>
#include <chrono>
#include <condition_variable>
#include <map>
#include <mutex>
#include <set>
#include <thread>
#include <utility>
#include <vector>

#include "protocol.hpp"
#include "remote.hpp"

namespace blit {

namespace {

// Each watch, by its number, for what the agents say of them (kChanged,
// on the connections' reading threads).
std::mutex g_mu;
std::map<u32, RemoteWatch*> g_watches;
u32 g_next = 1;

std::string parent(const std::string& p) {
    const size_t slash = p.rfind('/');
    return slash == std::string::npos || slash == 0 ? "/" : p.substr(0, slash);
}

// What a folder there holds, as one number: its own time does not change
// when a file in it is written. (False: not a folder, or an agent that
// cannot say it at once.)
bool held_stamp(Remote& r, const std::string& dir, i64* stamp) {
    std::vector<std::pair<std::string, std::vector<Remote::Stamped>>> folders;
    if (!r.snapshot(dir, false, ~0u, {}, &folders) || folders.empty()) return false;
    std::ranges::sort(folders[0].second, {}, &Remote::Stamped::name);
    u64 h = 14695981039346656037ull;
    const auto mix = [&](u64 v) { h = (h ^ v) * 1099511628211ull, h ^= h >> 32; };
    for (const Remote::Stamped& e : folders[0].second) {
        for (const char c : e.name) mix(static_cast<u8>(c));
        mix(e.dir ? 256 : 257);
        if (!e.dir) mix(static_cast<u64>(e.modified_ns)), mix(static_cast<u64>(e.size));  // (a folder in it is looked at itself)
    }
    *stamp = static_cast<i64>(h >> 1);  // (never -1: none there)
    return true;
}

}  // namespace

struct RemoteWatch::Impl {
    RemoteWatch* self = nullptr;
    mutable std::mutex mu;
    std::condition_variable_any cv;
    std::function<void()> notify;
    u32 poll_ms = 5000;
    std::string root, host, prefix, base;  // ("ssh://host/a", "host", "ssh://host", "/a")
    u32 id = 0;          // this root's number (another for each root, so that what was said of the last is not taken for it)
    u32 conn = 0;        // the connection the agent was asked on
    enum Mode { kNone, kAgent, kPoll } mode = kNone;
    std::set<std::string> dirs, files, sent;  // (paths there; sent: asked of the agent on this connection)
    std::map<std::string, i64> stamps;        // (looked at: each one's time, -1 for none there)
    std::set<std::string> heard, trees;       // (blit's paths)
    bool poke = false;
    std::jthread th;

    void tell() {
        if (notify) notify();
    }

    // (mu) Heard: a folder there something changed in.
    void heard_there(const std::string& dir, bool tree) {
        (tree ? trees : heard).insert(prefix + dir);
    }

    void run(std::stop_token st) {
        auto next_poll = std::chrono::steady_clock::now();
        while (!st.stop_requested()) {
            std::unique_lock lock(mu);
            cv.wait_for(lock, st, std::chrono::milliseconds(250), [&] { return poke; });
            poke = false;
            if (st.stop_requested()) return;
            if (root.empty()) continue;
            const std::string h = host;
            lock.unlock();
            const std::shared_ptr<Remote> r = Remote::get(h);
            const u32 c = r ? r->connection() : 0;
            const u32 level = c ? r->agent_level() : 0;
            lock.lock();
            if (h != host || !c) continue;
            if (c != conn) {  // (connected again: asked again, or looked at afresh)
                conn = c;
                sent.clear();
                stamps.clear();
                mode = level >= 8 ? kAgent : kPoll;
                if (mode == kAgent) r->watch(id, blit_wire::kWatchRoot, base);
                next_poll = std::chrono::steady_clock::now();
            }
            if (mode == kAgent) {
                for (const std::set<std::string>* set : {&dirs, &files})
                    for (const std::string& p : *set)
                        if (sent.insert(p).second) r->watch(id, set == &files ? blit_wire::kWatchFile : blit_wire::kWatchDir, p);
                continue;
            }
            if (std::chrono::steady_clock::now() < next_poll) continue;
            next_poll = std::chrono::steady_clock::now() + std::chrono::milliseconds(poll_ms);
            // Each folder's and file's time, asked with mu let go of (it waits).
            std::vector<std::pair<std::string, bool>> look;
            for (const std::string& d : dirs) look.emplace_back(d, false);
            for (const std::string& f : files) look.emplace_back(f, true);
            const u32 id_then = id;
            lock.unlock();
            std::vector<std::pair<size_t, i64>> got;
            for (size_t i = 0; i < look.size() && !st.stop_requested(); ++i) {
                if (i64 stamp = 0; !look[i].second && held_stamp(*r, look[i].first, &stamp)) {
                    got.emplace_back(i, stamp);
                    continue;
                }
                RemoteStat s;
                if (!r->stat(look[i].first, &s)) break;  // (the connection went: looked at once it is back)
                got.emplace_back(i, s.kind == 0 ? -1 : s.modified_ns ^ static_cast<i64>(s.size) << 1);
            }
            lock.lock();
            if (id != id_then) continue;
            bool any = false;
            for (const auto& [i, stamp] : got) {
                const auto& [path, file] = look[i];
                const auto it = stamps.find(path);
                if (it != stamps.end() && it->second != stamp) {
                    heard_there(file || stamp < 0 ? parent(path) : path, false);
                    if (!file && stamp >= 0 && it->second < 0) heard_there(parent(path), false);
                    any = true;
                }
                stamps[path] = stamp;
            }
            lock.unlock();
            if (any) tell();
        }
    }
};

RemoteWatch::RemoteWatch() : impl_(std::make_unique<Impl>()) {
    impl_->self = this;
    static std::once_flag once;
    std::call_once(once, [] {
        Remote::set_watch_notify([](const std::string& host, u32 watch, u8 flags, std::vector<std::string> dirs) {
            std::lock_guard g(g_mu);
            const auto it = g_watches.find(watch);
            if (it == g_watches.end()) return;
            Impl& m = *it->second->impl_;
            {
                std::lock_guard lock(m.mu);
                if (m.host != host || m.id != watch) return;
                if (flags & blit_wire::kChangedLost) {  // (it cannot: looked at from here on)
                    m.mode = Impl::kPoll;
                    m.stamps.clear();
                    m.poke = true;
                }
                for (const std::string& d : dirs) m.heard_there(d, false);
                if (flags & blit_wire::kChangedAll) m.heard_there(m.base, true);
            }
            m.cv.notify_all();
            if (!dirs.empty() || (flags & blit_wire::kChangedAll)) m.tell();
        });
    });
    impl_->th = std::jthread([m = impl_.get()](std::stop_token st) { m->run(st); });
}

RemoteWatch::~RemoteWatch() {
    watch({});
    impl_->th.request_stop();
    impl_->th.join();
}

void RemoteWatch::set_notify(std::function<void()> fn) {
    std::lock_guard lock(impl_->mu);
    impl_->notify = std::move(fn);
}

void RemoteWatch::set_poll_ms(u32 ms) {
    std::lock_guard lock(impl_->mu);
    impl_->poll_ms = std::max<u32>(ms, 100);
}

void RemoteWatch::watch(const std::string& root) {
    Impl& m = *impl_;
    std::string host, there;
    const bool ok = !root.empty() && split_remote(root, &host, &there);
    std::shared_ptr<Remote> r;
    {
        std::lock_guard g(g_mu);
        std::lock_guard lock(m.mu);
        if ((ok ? root : std::string()) == m.root) return;
        if (m.id) g_watches.erase(m.id);
        if (m.id && m.mode == Impl::kAgent && m.conn) r = Remote::get(m.host);
        const u32 last = m.id;
        m.root = ok ? root : std::string();
        m.host = ok ? host : std::string();
        m.prefix = ok ? remote_prefix(host) : std::string();
        m.base = ok ? there : std::string();
        m.id = ok ? g_next++ : 0;
        m.conn = 0;
        m.mode = Impl::kNone;
        m.dirs.clear(), m.files.clear(), m.sent.clear(), m.stamps.clear(), m.heard.clear(), m.trees.clear();
        if (ok) m.dirs.insert(there), g_watches[m.id] = this;
        m.poke = true;
        if (r && last) r->watch(last, blit_wire::kWatchStop, {});
    }
    m.cv.notify_all();
}

const std::string& RemoteWatch::root() const { return impl_->root; }

void RemoteWatch::add(const std::string& dir) {
    std::string host, there;
    if (!split_remote(dir, &host, &there)) return;
    std::lock_guard lock(impl_->mu);
    if (host != impl_->host || !impl_->dirs.insert(there).second) return;
    impl_->poke = true;
    impl_->cv.notify_all();
}

void RemoteWatch::file(const std::string& path) {
    std::string host, there;
    if (!split_remote(path, &host, &there)) return;
    std::lock_guard lock(impl_->mu);
    if (host != impl_->host || !impl_->files.insert(there).second) return;
    impl_->poke = true;
    impl_->cv.notify_all();
}

void RemoteWatch::only_files(const std::set<std::string>& paths) {
    {
        std::lock_guard lock(impl_->mu);
        std::erase_if(impl_->files, [&](const std::string& there) {
            if (paths.contains(impl_->prefix + there)) return false;
            impl_->stamps.erase(there);
            return true;
        });
    }
    for (const std::string& path : paths) file(path);
}

DirChanges RemoteWatch::take() {
    std::lock_guard lock(impl_->mu);
    DirChanges c;
    c.dirs.assign(impl_->heard.begin(), impl_->heard.end());
    c.trees.assign(impl_->trees.begin(), impl_->trees.end());
    impl_->heard.clear();
    impl_->trees.clear();
    return c;
}

bool RemoteWatch::looks() const {
    std::lock_guard lock(impl_->mu);
    return impl_->mode == Impl::kPoll;
}

std::string RemoteWatch::how() const {
    std::lock_guard lock(impl_->mu);
    switch (impl_->mode) {
        case Impl::kAgent: return "by the agent";
        case Impl::kPoll: return "looked at every " + std::to_string(impl_->poll_ms) + " ms";
        default: return "";
    }
}

}  // namespace blit
