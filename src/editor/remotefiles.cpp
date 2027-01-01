// Files on other machines, off the main thread (remotefiles.hpp): opening
// one makes its tab at once, read only and empty (the app's); a thread here
// waits for the connection, reads the file, and hands its bytes over.
// Saving one takes the text as it is (the pieces it is made of, which never
// change) and a thread of its own writes it there while typing goes on. A
// folder there for the box that opens files is listed on a thread too.
#include "remotefiles.hpp"

#include <algorithm>
#include <chrono>
#include <condition_variable>
#include <cstring>
#include <map>
#include <mutex>

#include "qos.hpp"
#include "safewrite.hpp"
#include "table.hpp"
#include "threadstart.hpp"
#include "wake.hpp"
#include "wave.hpp"
#include "wavetabs.hpp"

namespace blit {

namespace {


void wake() {
    post_wake(Wake::kRemote);
}

std::string copy_of(const std::vector<Piece>& pieces) {
    size_t n = 0;
    for (const Piece& p : pieces) n += p.len;
    std::string out;
    out.resize_and_overwrite(n, [&](char* at, size_t) {
        for (const Piece& p : pieces) {
            std::memcpy(at, p.p, p.len);
            at += p.len;
        }
        return n;
    });
    return out;
}

// The connection for a path, waited for as a worker may, but not past a
// request to stop (quitting does not wait for a host that is still coming
// up), nor once `enough` says that it is not wanted any more.
std::shared_ptr<Remote> connection(const std::string& path, std::string* there, std::stop_token stop, const std::function<bool()>& enough) {
    std::shared_ptr<Remote> r;
    for (int waited = 0; !r && waited < kRemoteWaitMs && !stop.stop_requested() && !enough(); waited += 200) r = remote_for(path, there, 200);
    return r;
}

// A save written, or why not (d). What it is to find there is said with it
// (Remote::write_over), so that no file is written over, or made again, that
// is not the one the tab had: `known`, its time.
void write_save(Remote& r, const std::string& there, const RemoteFiles::Save& s, i64 known, std::stop_token stop, RemoteFiles::Saved& d) {
    const std::string& bytes = s.bytes ? *s.bytes : *s.text;
    int how = SafeWrite::kFailed;
    if (s.keep && !s.fresh) {
        // (Whatever is there; but what that is, is kept, and it is that it
        // goes over: one written between the two is read, and kept, instead.)
        constexpr int kTries = 5;
        for (int i = 0; i < kTries; ++i) {
            FileWant want;
            if (s.text->size() <= RemoteFiles::kKeepMost) {
                const int got = r.fetch(there, 0, ~0ull, RemoteFiles::kKeepMost, &d.there_was, stop, {}, &want.modified);
                if (got == 0 || got == 1) want.kind = got == 0 ? FileWant::kVersion : FileWant::kNone;
                if (got != 0) d.there_was.clear();
            }
            how = r.write_over(there, bytes, want, s.force, &d.error, &d.modified);
            if (how != SafeWrite::kChanged && how != SafeWrite::kGone && how != SafeWrite::kExists) break;
        }
    } else {
        how = r.write_over(there, bytes, known && !s.fresh ? FileWant{FileWant::kVersion, known} : FileWant{FileWant::kNone, 0}, s.force, &d.error, &d.modified);
        // (Changed, but to this very text: a save whose answer was lost with
        // the connection, say. Nothing to ask about.)
        if (std::string now; (how == SafeWrite::kChanged || how == SafeWrite::kExists) && !s.fresh && bytes.size() <= RemoteFiles::kKeepMost &&
                             r.fetch(there, 0, ~0ull, bytes.size(), &now, stop, {}, &d.modified) == 0 && now == bytes)
            how = SafeWrite::kOpen;
    }
    d.ok = how == SafeWrite::kOpen;
    if (d.ok) return d.error.clear();
    if (how == SafeWrite::kExists && s.fresh) d.error = "a file of that name is there already (:w! NAME writes over it)";
    else if (!d.was) d.moved = how == SafeWrite::kChanged || how == SafeWrite::kGone || how == SafeWrite::kExists;  // (asked about first; a Save as has its old name back)
    d.gone = d.moved && how == SafeWrite::kGone;
    d.read_only = how == SafeWrite::kReadOnly;
    if (r.state() != Remote::kReady) d.offline = true;  // (the connection went as it was written)
}

std::string host_of(const std::string& path) {
    std::string host, there;
    return split_remote(path, &host, &there) ? host : std::string();
}

}  // namespace

struct RemoteFiles::Impl {
    struct Job {
        u64 doc = 0;
        std::string path;
        bool reload = false;  // only if it has changed there since known
        i64 known = 0;
        bool compare = false;  // (read for "Compare with disk")
        bool as_text = false;  // (a CSV or TSV: its text, not its table)
        bool revert = false;   // (or for "Revert to disk")
        u64 since = 0;         // when its machine was first waited for (0: not yet)
        bool unwanted = false;  // (its tab went while it was)
    };
    std::mutex mu;
    std::condition_variable_any cv;
    std::deque<Job> jobs;
    std::vector<Done> done;
    size_t busy = 0;  // jobs taken and not done
    u64 posted = 0;   // reads and saves asked for so far
    // The document being read now, and what stops that (its tab closed).
    u64 reading = 0;
    std::stop_source reading_stop;

    // Saving. A save holds the pieces of the text as it was (their bytes are
    // the document's, and stay as they are while it is open); the saver copies
    // them out before it writes, and a document about to go waits for that
    // copy, or has a save still waiting its turn take its own (forget).
    std::deque<Save> saves;    // waiting their turn
    std::vector<Saved> saved;  // written (or not), for the main thread
    std::optional<Unwritten> writing;  // the one being written
    u64 next_id = 0;           // (main thread)
    u64 copying = 0;           // the document whose text the saver is copying now
    std::condition_variable_any copied;
    // (Main thread.) The documents with saves under way: how many, and the
    // revision of the text the last of them took.
    struct Saving {
        u64 doc = 0;
        int count = 0;
        u64 revision = 0;
        std::string path;
    };
    std::vector<Saving> saving;

    // Listing a folder for the box that opens files: the one to list next,
    // the one being listed, and the answer for the main thread.
    struct Listing {
        std::string dir;
        bool connected = true;  // (false: no connection; it is asked again once one comes up)
        std::vector<RemoteEntry> entries;
    };
    std::string list_wanted, list_doing;
    std::optional<Listing> listed;
    std::string list_failed;  // (main thread) one that had no connection

    // Errands: those waiting, how many are under way, and what the main
    // thread is to do with what they found.
    std::deque<RemoteErrand> errands;
    size_t running = 0;
    std::vector<std::function<void()>> errands_done;

    std::jthread worker, saver, lister, errander;  // (last: stopped first)

    // Quitting: what the agents there keep working is kept running (asked: remote_quit_jobs).
    bool keep_working = false;

    ~Impl() {
        worker.request_stop();
        saver.request_stop();
        lister.request_stop();
        errander.request_stop();
        Remote::close_all(keep_working, true);  // (for good: a call they are waiting on fails at once, and none is made again)
    }

    // (mu, let go of meanwhile) The next of a queue, once there is one: the
    // first whose machine is connected, or cannot be, or has been waited for
    // long enough; so a machine that asks for a password, or does not answer,
    // holds up what is for it alone. A machine's own are taken in the order
    // they were asked for. Nothing: asked to stop, and none is left.
    template <class T>
    std::optional<T> next(std::unique_lock<std::mutex>& lock, std::deque<T>& q, const std::stop_token& stop) {
        struct Machine {
            std::string host, path;
            bool held = false;  // (it is still being connected to)
        };
        for (;;) {
            if (!cv.wait(lock, stop, [&] { return !q.empty(); })) return {};
            std::vector<Machine> machines;
            for (const T& j : q)
                if (std::string host = host_of(j.path); std::ranges::find(machines, host, &Machine::host) == machines.end()) machines.push_back({std::move(host), j.path});
            const u64 seen = posted;
            lock.unlock();
            for (Machine& m : machines) m.held = remote_coming(m.path);
            lock.lock();
            const u64 now = now_ns();
            for (auto it = q.begin(); it != q.end(); ++it) {
                const auto m = std::ranges::find(machines, host_of(it->path), &Machine::host);
                if (m == machines.end()) continue;  // (asked for since: looked at next time round)
                if (m->held && !it->since) it->since = now;
                if (m->held && now - it->since < u64{kRemoteWaitMs} * 1'000'000 && !stop.stop_requested()) continue;
                T job = std::move(*it);
                q.erase(it);
                return job;
            }
            cv.wait_for(lock, stop, std::chrono::milliseconds(100), [&] { return posted != seen; });
        }
    }

    Saving* saving_of(u64 doc) {
        for (Saving& x : saving)
            if (x.doc == doc) return &x;
        return nullptr;
    }
};

RemoteFiles::RemoteFiles() : impl_(std::make_unique<Impl>()) {
    Impl* u = impl_.get();
    u->worker = jthread_start([u](std::stop_token stop) {
        thread_soon(Soon::kWaitedFor);
        for (;;) {
            Impl::Job j;
            {
                std::unique_lock lock(u->mu);
                std::optional<Impl::Job> next = u->next(lock, u->jobs, stop);
                if (!next) return;
                j = std::move(*next);
                ++u->busy;
                u->reading = j.doc;
                u->reading_stop = {};
                if (j.unwanted) u->reading_stop.request_stop();
            }
            Done d{j.doc, j.path, 0, {}, {}, 0, j.reload, 0, j.compare, j.revert};
            std::string there;
            bool keep = true;
            if (const std::shared_ptr<Remote> r = remote_for(j.path, &there); !r) {
                d.status = 5;
                d.error = remote_error(j.path);
                keep = !j.reload;  // (a file looked at again says nothing when there is no connection)
            } else if (RemoteStat st; j.reload && (!r->stat(there, &st) || st.kind != 1 || st.modified_ns == j.known)) {
                keep = false;  // the same as when it was read
            } else {
                // (A large one in parts, shown on the bottom row as it comes: it stops there, or when its tab closes, or blit quits.)
                constexpr u64 kMost = (1ull << 30) - 4096;  // (an older agent's: a frame over 1 GiB drops the connection, and the reply, with its header, must fit)
                std::stop_source halt;
                {
                    std::lock_guard lock(u->mu);
                    halt = u->reading_stop;
                }
                const std::stop_callback quitting(stop, [halt]() mutable { halt.request_stop(); });
                // (A .csv whose first line is an ILA capture's opens as its waves: its first
                // bytes asked for alone, and the wave tab fetches the rest.)
                if (std::string head; !j.reload && !j.compare && WaveTabs::is_csv_path(j.path) &&
                                      r->fetch(there, 0, kDumpHead, kDumpHead, &head, halt.get_token()) == 0 && dump_kind(head) == DumpKind::kIlaCsv)
                    d.status = kCapture;
                // (A large CSV or TSV is not fetched to be shown as a table: the table
                // tab has blit's agent read it there. An older agent can't: fetched.)
                else if (!j.reload && !j.compare && !j.as_text && is_table_path(j.path) && r->reads_tables() && r->table_is_large(there))
                    d.status = kTable;
                else
                    d.status = r->fetch(there, 0, ~0ull, kMost, &d.bytes, halt.get_token(), {}, &d.modified);
                if (d.status == 2 && r->stat(there, &st) && st.kind == 2) d.status = 6;
            }
            d.known = j.known;
            {
                std::lock_guard lock(u->mu);
                --u->busy;
                u->reading = 0;
                if (keep) u->done.push_back(std::move(d));
            }
            wake();
        }
    });
    // Saves, in the order they were asked for.
    u->saver = jthread_start([u](std::stop_token stop) {
        thread_soon(Soon::kWaitedFor);
        // The time of this thread's last write of each file: a second save
        // asked for before the first was written (Save::after) knows the
        // time from before it, and goes over what the first wrote.
        std::map<std::string, i64> written;
        for (;;) {
            Save s;
            {
                std::unique_lock lock(u->mu);
                std::optional<Save> next = u->next(lock, u->saves, stop);
                if (!next) return;
                s = std::move(*next);
                if (!s.pieces.empty()) u->copying = s.doc;
                u->writing = Unwritten{s.id, s.doc, s.path, s.stamp, s.text};
            }
            if (!s.pieces.empty()) {  // (memory speed: the document may go once this is done)
                s.text = std::make_shared<const std::string>(copy_of(s.pieces));
                s.pieces = {};
                {
                    std::lock_guard lock(u->mu);
                    u->writing->text = s.text;
                    u->copying = 0;
                }
                u->copied.notify_all();
            }
            Saved d;
            if (!s.text) s.text = std::make_shared<const std::string>();  // (an empty file)
            d.id = s.id, d.doc = s.doc, d.path = s.path, d.point = s.point, d.was = std::move(s.was);
            d.text = s.text, d.bytes = s.bytes, d.known = s.known, d.stamp = s.stamp;
            d.kept = s.keep, d.fresh = s.fresh, d.force = s.force;
            if (!s.after) written.erase(s.path);
            std::string there;
            if (const std::shared_ptr<Remote> r = remote_for(s.path, &there); !r) d.error = remote_error(s.path), d.offline = true;
            else {
                const auto before = written.find(s.path);
                write_save(*r, there, s, before == written.end() ? s.known : before->second, stop, d);
                if (d.ok) written[s.path] = d.modified;
            }
            {
                std::lock_guard lock(u->mu);
                u->writing.reset();
                u->saved.push_back(std::move(d));
            }
            wake();
        }
    });
    // Folders listed for the box that opens files: only the last one asked
    // for matters (what is typed moves on).
    u->lister = jthread_start([u](std::stop_token stop) {
        thread_soon(Soon::kWaitedFor);
        for (;;) {
            Impl::Listing l;
            {
                std::unique_lock lock(u->mu);
                if (!u->cv.wait(lock, stop, [&] { return !u->list_wanted.empty(); })) return;
                l.dir = u->list_doing = std::exchange(u->list_wanted, {});
            }
            std::string there;
            const auto moved_on = [&] {
                std::lock_guard lock(u->mu);
                return !u->list_wanted.empty();
            };
            if (const std::shared_ptr<Remote> r = connection(l.dir, &there, stop, moved_on); !r) l.connected = false;
            else if (!r->list(there, &l.entries)) l.entries.clear(), l.connected = r->state() == Remote::kReady;
            {
                std::lock_guard lock(u->mu);
                u->list_doing.clear();
                u->listed = std::move(l);
            }
            wake();
        }
    });
    // Errands, in the order they were asked for.
    u->errander = jthread_start([u](std::stop_token stop) {
        thread_soon(Soon::kWaitedFor);
        for (;;) {
            RemoteErrand e;
            {
                std::unique_lock lock(u->mu);
                if (!u->cv.wait(lock, stop, [&] { return !u->errands.empty(); })) return;
                e = std::move(u->errands.front());
                u->errands.pop_front();
                ++u->running;
            }
            std::function<void()> then = e(stop);
            {
                std::lock_guard lock(u->mu);
                --u->running;
                if (then) u->errands_done.push_back(std::move(then));
            }
            wake();
        }
    });
}

RemoteFiles::~RemoteFiles() = default;

void RemoteFiles::keep_working(bool keep) { impl_->keep_working = keep; }

void RemoteFiles::errand(RemoteErrand work) {
    {
        std::lock_guard lock(impl_->mu);
        impl_->errands.push_back(std::move(work));
    }
    impl_->cv.notify_all();  // (the others wait on it too)
}

void RemoteFiles::load(u64 doc, const std::string& path, bool reload, i64 known, bool as_text) {
    {
        std::lock_guard lock(impl_->mu);
        for (Impl::Job& j : impl_->jobs)
            if (j.doc == doc && !j.compare && !j.unwanted) {  // (asked for already: what was asked for last is what is read)
                if (reload) return;
                j.path = path, j.reload = false, j.known = known, j.as_text = as_text;
                return;
            }
        impl_->jobs.push_back({doc, path, reload, known, false, as_text});
        ++impl_->posted;
    }
    impl_->cv.notify_all();  // (the saver and the lister wait on it too)
}

void RemoteFiles::compare(u64 doc, const std::string& path, bool revert) {
    {
        std::lock_guard lock(impl_->mu);
        impl_->jobs.push_back({doc, path, false, 0, true, false, revert});
        ++impl_->posted;
    }
    impl_->cv.notify_all();
}

bool RemoteFiles::busy() const {
    const Impl& u = *impl_;
    std::lock_guard lock(impl_->mu);
    return !u.jobs.empty() || u.busy || !u.done.empty() || !u.saving.empty() || !u.saved.empty() || !u.list_wanted.empty() || !u.list_doing.empty() || !u.errands.empty() ||
           u.running || !u.errands_done.empty();
}

void RemoteFiles::save(Save s) {
    Impl& u = *impl_;
    const u64 doc = s.doc, revision = s.revision;
    const std::string path = s.path;
    s.id = ++u.next_id;
    bool instead = false;
    {
        std::lock_guard lock(u.mu);
        for (Save& q : u.saves)
            if (q.doc == doc && q.path == path) {
                // (What the one it takes the place of was to look for there
                // and to say, it is: the name to go back to, a Save as; that
                // the file there may be written over, or must not be there.)
                if (q.was) s.was = std::move(q.was), s.stamp = q.stamp;
                if (!q.known) s.known = 0;
                s.keep |= q.keep;
                s.force |= q.force;
                s.after = q.after;
                s.fresh = !s.over && (s.fresh || q.fresh);
                s.since = q.since;
                q = std::move(s);
                instead = true;
                break;
            }
        Impl::Saving* x = u.saving_of(doc);
        if (!instead) {
            s.after = x && x->path == path;
            u.saves.push_back(std::move(s));
        }
        ++u.posted;
        if (!x) x = &u.saving.emplace_back(Impl::Saving{doc, 0, 0, {}});
        if (!instead) ++x->count;
        x->revision = revision;
        x->path = path;
    }
    u.cv.notify_all();
}

bool RemoteFiles::saving(u64 doc) const {
    for (const Impl::Saving& x : impl_->saving)
        if (x.doc == doc) return true;
    return false;
}

bool RemoteFiles::saving_any() const { return !impl_->saving.empty(); }

bool RemoteFiles::saving_all(u64 doc, u64 revision) const {
    for (const Impl::Saving& x : impl_->saving)
        if (x.doc == doc) return x.revision == revision;
    return false;
}

std::vector<std::string> RemoteFiles::saving_paths(u64 doc) const {
    std::vector<std::string> out;
    for (const Impl::Saving& x : impl_->saving)
        if (!doc || x.doc == doc) out.push_back(x.path);
    return out;
}

void RemoteFiles::forget(u64 doc) {
    Impl& u = *impl_;
    std::unique_lock lock(u.mu);
    if (u.reading == doc) u.reading_stop.request_stop();  // (its text on its way: not wanted now)
    for (Impl::Job& j : u.jobs)
        if (j.doc == doc && j.since) j.unwanted = true;  // (nor once its machine is there)
    u.copied.wait(lock, [&] { return u.copying != doc; });
    for (Save& s : u.saves)
        if (s.doc == doc && !s.pieces.empty()) {
            s.text = std::make_shared<const std::string>(copy_of(s.pieces));
            s.pieces = {};
        }
}

std::vector<RemoteFiles::Unwritten> RemoteFiles::unwritten(bool copies) {
    Impl& u = *impl_;
    std::vector<Unwritten> out;
    std::unique_lock lock(u.mu);
    if (copies) u.copied.wait(lock, [&] { return !u.copying; });  // (memory speed)
    for (const Saved& x : u.saved)
        if (!x.ok) out.push_back({x.id, x.doc, x.path, x.stamp, x.text});
    if (u.writing) out.push_back(*u.writing);
    for (Save& s : u.saves) {
        if (copies && !s.pieces.empty()) {
            s.text = std::make_shared<const std::string>(copy_of(s.pieces));
            s.pieces = {};
        }
        out.push_back({s.id, s.doc, s.path, s.stamp, s.text});
    }
    return out;
}

bool RemoteFiles::listing(const std::string& dir, std::vector<RemoteEntry>* out) {
    Impl& u = *impl_;
    {
        std::lock_guard lock(u.mu);
        if (u.listed && u.listed->dir == dir) {
            Impl::Listing l = std::move(*u.listed);
            u.listed.reset();
            if (!l.connected) {
                u.list_failed = dir;  // (not asked again until a connection comes up)
                return false;
            }
            *out = std::move(l.entries);
            return true;
        }
        if (u.list_failed == dir || u.list_wanted == dir || u.list_doing == dir) return false;
        u.list_wanted = dir;
    }
    u.cv.notify_all();
    return false;
}

bool RemoteFiles::listing_busy() const {
    std::lock_guard lock(impl_->mu);
    return !impl_->list_wanted.empty() || !impl_->list_doing.empty();
}

void RemoteFiles::listing_again() {
    std::lock_guard lock(impl_->mu);
    impl_->list_failed.clear();
}

std::vector<RemoteFiles::Done> RemoteFiles::take_done() {
    std::vector<Done> done;
    std::lock_guard lock(impl_->mu);
    done.swap(impl_->done);
    return done;
}

std::vector<RemoteFiles::Saved> RemoteFiles::take_saved() {
    Impl& u = *impl_;
    std::vector<Saved> saved;
    std::lock_guard lock(u.mu);
    saved.swap(u.saved);
    for (const Saved& x : saved)
        if (Impl::Saving* s = u.saving_of(x.doc); s && --s->count <= 0) std::erase_if(u.saving, [&](const Impl::Saving& y) { return y.doc == x.doc; });
    return saved;
}

std::vector<std::function<void()>> RemoteFiles::take_errands() {
    std::vector<std::function<void()>> errands;
    std::lock_guard lock(impl_->mu);
    errands.swap(impl_->errands_done);
    return errands;
}

}  // namespace blit
