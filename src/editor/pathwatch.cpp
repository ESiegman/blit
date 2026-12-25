// A file or a folder watched for a script (pathwatch.hpp).
#include "pathwatch.hpp"

#include <algorithm>
#include <cerrno>
#include <chrono>
#include <condition_variable>
#include <ctime>
#include <mutex>
#include <optional>
#include <thread>
#include <utility>

#include <sys/stat.h>

#include "remote.hpp"
#include "remotewatch.hpp"
#include "watch.hpp"

namespace blit {

namespace {

constexpr u32 kMostHeld = 500;     // (ms: changes that never pause are told of this often)
constexpr u32 kLookMs = 1000;      // how often a file is looked at with nothing heard (a watcher that misses it)
constexpr u32 kLookThereMs = 2000; // on another machine
constexpr u32 kNoFolderMs = 250;   // while the folder it would be in is not there: nothing to watch
constexpr size_t kMostEntries = 100'000;

struct Stamp {
    int kind = 0;  // 0 nothing there, 1 a file, 2 a folder
    i64 mtime = 0, size = 0;
    u64 ino = 0;  // (another file put in its place)
    bool asked = true;  // (false: it could not be asked, its machine away or its disk failing: not that nothing is there)
    bool operator==(const Stamp&) const = default;
};

Stamp stamp_of_path(const std::string& path) {
    Stamp s;
    if (is_remote(path)) {
        std::string there;
        RemoteStat rs;
        const std::shared_ptr<Remote> r = remote_for(path, &there, kRemoteWaitMs);
        s.asked = r && r->stat(there, &rs);
        if (!s.asked || rs.kind == 0) return s;
        return {rs.kind == 2 ? 2 : 1, rs.kind == 2 ? 0 : rs.modified_ns, rs.kind == 2 ? 0 : static_cast<i64>(rs.size), 0};
    }
    struct stat st{};
    if (::stat(path.c_str(), &st) != 0) {
        s.asked = errno != EIO && errno != ESTALE && errno != ETIMEDOUT;
        return s;
    }
    if (S_ISDIR(st.st_mode)) return {2, 0, 0, static_cast<u64>(st.st_ino)};  // (its own time says nothing here)
#if defined(__APPLE__)
    const i64 mtime = static_cast<i64>(st.st_mtimespec.tv_sec) * 1'000'000'000 + st.st_mtimespec.tv_nsec;
#else
    const i64 mtime = static_cast<i64>(st.st_mtim.tv_sec) * 1'000'000'000 + st.st_mtim.tv_nsec;
#endif
    return {1, mtime, static_cast<i64>(st.st_size), static_cast<u64>(st.st_ino)};
}

i64 wall_ns() {
    timespec ts{};
    ::clock_gettime(CLOCK_REALTIME, &ts);
    return static_cast<i64>(ts.tv_sec) * 1'000'000'000 + ts.tv_nsec;
}

std::string folder_of(const std::string& path) {
    const size_t slash = path.rfind('/');
    if (slash == std::string::npos) return ".";
    return slash == 0 ? "/" : path.substr(0, slash);
}

// The system's watcher, here or there.
struct Ear {
    std::unique_ptr<DirWatch> here;
    std::unique_ptr<RemoteWatch> there;
    Ear(const std::string& path, const std::function<void()>& heard) {
        if (is_remote(path)) {
            there = std::make_unique<RemoteWatch>();
            there->set_notify(heard);
            there->set_poll_ms(kLookThereMs);
        } else {
            here = std::make_unique<DirWatch>();
            here->set_poll(DirWatch::kPollNetwork, static_cast<int>(kLookThereMs));
            here->set_notify(heard);
        }
    }
    void watch(const std::string& dir) { here ? here->watch(dir) : there->watch(dir); }
    void add(const std::string& dir) { here ? here->add(dir) : there->add(dir); }
    void file(const std::string& path) { here ? here->file(path) : there->file(path); }
    DirChanges take() { return here ? here->take() : there->take(); }
    bool looks() const { return there && there->looks(); }
};

}  // namespace

struct PathWatch::Shared {
    PathWatchSpec spec;
    std::mutex mu;
    std::condition_variable cv;
    bool leave = false, fresh = false, heard = false, underway = false;  // (mu)
    std::vector<FileChange> changes;                   // (mu)
    std::stop_source stop;

    // Asleep until something is heard, the time is up (true) or the watch was let go of (false).
    bool wait(u32 ms) {
        std::unique_lock lock(mu);
        cv.wait_for(lock, std::chrono::milliseconds(ms), [&] { return leave || heard; });
        heard = false;
        return !leave;
    }
    // A pause between two looks: what is heard meanwhile does not end it.
    bool pause(u32 ms) {
        std::unique_lock lock(mu);
        cv.wait_for(lock, std::chrono::milliseconds(ms), [&] { return leave; });
        return !leave;
    }
    void tell(std::vector<FileChange> list) {
        if (list.empty()) return;
        std::lock_guard lock(mu);
        if (leave) return;
        for (FileChange& c : list) changes.push_back(std::move(c));
        if (!std::exchange(fresh, true) && spec.notify) spec.notify();
    }
    std::function<void()> ear() {
        return [this] {
            {
                std::lock_guard lock(mu);
                heard = true;
            }
            cv.notify_all();
        };
    }

    // The two ways to watch, each until the watch is let go of (false) or
    // what is there is the other kind now (true).
    bool watch_file(Stamp told);
    bool watch_folder(bool made);  // made: only now, so what is in it is new too
    void run();
};

bool PathWatch::Shared::watch_file(Stamp told) {
    const bool there = is_remote(spec.path);
    const std::string dir = folder_of(spec.path);
    Ear w(spec.path, ear());
    std::string watching;
    Stamp seen = told;
    u64 since = 0, first = 0;  // when it last changed, and when it first did since it was told of (0: it has not)
    bool begun = false;
    while (true) {
        const Stamp in = stamp_of_path(dir);
        const bool folder = in.asked ? in.kind == 2 : !watching.empty();
        if (const std::string want = folder ? dir : std::string(); want != watching) {
            w.watch(want);
            watching = want;
            if (folder) w.file(spec.path);
        }
        (void)w.take();
        Stamp now = stamp_of_path(spec.path);
        if (!now.asked) now = seen;
        const u64 t = now_ns();
        if (now != seen) {
            seen = now;
            since = t;
            if (!first) first = t;
            // (There before the watch began: quiet since it was last written.)
            if (spec.ready && !begun && now.kind) {
                const i64 age = now.kind == 2 ? i64{1} << 60 : wall_ns() - now.mtime;
                if (age >= static_cast<i64>(spec.quiet_ms) * 1'000'000) since = 0;
            }
            if (now.kind == 1 && folder) w.file(spec.path);  // (a new file under the name: it is watched itself)
        }
        if (!std::exchange(begun, true)) {
            std::lock_guard lock(mu);
            underway = true;
        }
        if (first) {
            const u64 quiet = static_cast<u64>(spec.quiet_ms) * 1'000'000;
            if (t - since >= quiet || (!spec.ready && t - first >= static_cast<u64>(kMostHeld) * 1'000'000)) {
                first = 0;
                if (now != told) {
                    if (spec.ready) {
                        if (now.kind) {
                            tell({{spec.path, FileChange::kCreated, now.kind == 2}});
                            return false;
                        }
                    } else if (!now.kind) {
                        tell({{spec.path, FileChange::kDeleted, told.kind == 2}});
                    } else {
                        tell({{spec.path, told.kind ? FileChange::kChanged : FileChange::kCreated, now.kind == 2}});
                    }
                    told = now;
                }
                if (now.kind == 2) return true;
            } else if (!pause(static_cast<u32>((quiet - (t - since)) / 1'000'000 + 1))) {
                return false;
            } else {
                continue;
            }
        }
        if (!wait(!folder ? kNoFolderMs : there ? kLookThereMs : kLookMs)) return false;
    }
}

bool PathWatch::Shared::watch_folder(bool made) {
    const std::string& root = spec.path;
    FileSnapshots snaps(true);
    Ear w(root, ear());
    w.watch(root);
    if (made) {
        snaps.seen_empty(root);
        std::lock_guard lock(mu);
        heard = true;
    } else if (spec.recursive) {
        snaps.seed(root, spec.skip, kMostEntries, stop.get_token());
        for (const std::string& d : snaps.under(root))
            if (d != root) w.add(d);
        // (What changed in one between its look and its watch: looked at again below.)
        std::lock_guard lock(mu);
        heard = true;
    } else {
        (void)snaps.look({root});  // (as it is now: nothing of it told)
    }
    // Not .git's own, and with no folders of its own asked for, only it.
    const auto ours = [&](const std::string& dir) {
        if (dir == root) return true;
        if (!spec.recursive || dir.size() <= root.size() || !dir.starts_with(root)) return false;
        const std::string in = dir.substr(root.size()) + "/";
        return !in.contains("/.git/") && !in.contains("/.jj/") && std::ranges::none_of(spec.skip, [&](const std::string& s) { return in.contains("/" + s + "/"); });
    };
    bool again = spec.recursive || made;  // the first time round: every folder
    {
        std::lock_guard lock(mu);
        underway = true;
    }
    // (Looked at rather than watched there: every folder once more, for what
    // changed before each was looked at first.)
    bool sure = !spec.recursive;
    const u64 sure_ns = now_ns() + kLookThereMs * 1'000'000ull;
    while (wait(kLookThereMs)) {
        if (!sure && now_ns() >= sure_ns) sure = true, again |= w.looks();
        std::vector<std::string> dirs;
        const auto gather = [&] {
            DirChanges c = w.take();
            for (const std::string& t : c.trees)
                for (std::string& d : snaps.under(t.size() < root.size() ? root : t)) c.dirs.push_back(std::move(d));
            for (std::string& d : c.dirs)
                if (ours(d) && std::ranges::find(dirs, d) == dirs.end()) dirs.push_back(std::move(d));
        };
        if (std::exchange(again, false)) dirs = snaps.under(root);
        gather();
        if (!dirs.empty()) {  // (more to come, most likely: until it has been quiet)
            for (u32 held = 0; held < kMostHeld; held += spec.quiet_ms) {
                const size_t had = dirs.size();
                if (!pause(std::max(1u, spec.quiet_ms))) return false;
                {
                    std::lock_guard lock(mu);
                    if (!std::exchange(heard, false)) break;
                }
                gather();
                if (dirs.size() == had && spec.quiet_ms == 0) break;
            }
            gather();
        }
        const Stamp top = stamp_of_path(root);
        const bool gone = top.asked && top.kind != 2;
        if (gone) dirs = {root};
        std::vector<FileChange> list = snaps.look(dirs);
        for (const FileChange& c : list)
            if (spec.recursive && c.dir && c.type == FileChange::kCreated && ours(c.path)) {
                w.add(c.path);
                again = true;  // (what was made in it before it was watched)
            }
        // (A folder of its own, made with files in it: only the folder is this one's.)
        if (!spec.recursive) std::erase_if(list, [&](const FileChange& c) { return folder_of(c.path) != root; });
        else std::erase_if(list, [&](const FileChange& c) { return !ours(folder_of(c.path)); });
        if (gone) list.push_back({root, FileChange::kDeleted, true});
        tell(std::move(list));
        if (gone) return true;
        if (again) ear()();
    }
    return false;
}

void PathWatch::Shared::run() {
    Stamp now = stamp_of_path(spec.path);
    now.asked = true;  // (not known: nothing there, until it can be asked)
    if (spec.ready) {
        (void)watch_file({});
        return;
    }
    for (bool made = false;; made = true) {
        if (now.kind == 2 ? !watch_folder(made) : !watch_file(now)) return;
        now = now.kind == 2 ? Stamp{} : Stamp{2, 0, 0, 0};
    }
}

PathWatch::PathWatch(PathWatchSpec spec) : s_(std::make_shared<Shared>()) {
    while (spec.path.size() > 1 && spec.path.ends_with('/')) spec.path.pop_back();
    s_->spec = std::move(spec);
    // (On its own: another machine may take its time to answer, and nobody waits for it.)
    std::thread([s = s_] { s->run(); }).detach();
}

PathWatch::~PathWatch() {
    {
        std::lock_guard lock(s_->mu);
        s_->leave = true;
        s_->spec.notify = nullptr;
    }
    s_->stop.request_stop();
    s_->cv.notify_all();
}

std::vector<FileChange> PathWatch::take() {
    std::lock_guard lock(s_->mu);
    return std::exchange(s_->changes, {});
}

bool PathWatch::watching() const {
    std::lock_guard lock(s_->mu);
    return s_->underway;
}

bool PathWatch::news() {
    std::lock_guard lock(s_->mu);
    return std::exchange(s_->fresh, false);
}

}  // namespace blit
