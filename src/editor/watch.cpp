#include "watch.hpp"
#include "process.hpp"
#include "strutil.hpp"
#include "threadstart.hpp"
#include "vfs.hpp"

#include <algorithm>
#include <chrono>
#include <condition_variable>
#include <map>
#include <mutex>
#include <set>
#include <thread>
#include <utility>

#if defined(__APPLE__)
#include <climits>
#include <cstdlib>
#include <memory>

#include <sys/stat.h>

extern "C" {
void* blit_watch_start(const char* dir, void (*heard)(void* ctx, const char* path, int what), void* ctx);
void blit_watch_stop(void* w);
}
#elif defined(__linux__)
#include <dirent.h>
#include <poll.h>
#include <sys/inotify.h>
#include <sys/stat.h>
#include <sys/statfs.h>
#include <unistd.h>

#include <cerrno>
#include <cstdio>
#include <cstdlib>
#include <cstring>
#endif

namespace blit {

namespace {

#if defined(__linux__)
std::string read_line(const char* file) {
    char buf[64] = "";
    if (FILE* f = std::fopen(file, "r")) {
        if (!std::fgets(buf, sizeof buf, f)) buf[0] = 0;
        std::fclose(f);
    }
    std::string s = buf;
    while (!s.empty() && (s.back() == '\n' || s.back() == ' ')) s.pop_back();
    return s;
}
#endif

}  // namespace

struct DirWatch::Impl {
    std::mutex mu;
    std::set<std::string> changed, trees;  // (mu)
    std::function<void()> notify;
    std::string root;

    void heard(const std::string& dir, bool tree = false) {
        bool first;
        {
            std::lock_guard lock(mu);
            first = changed.empty() && trees.empty();
            (tree ? trees : changed).insert(dir);
        }
        if (first && notify) notify();
    }

#if defined(__APPLE__) || defined(__linux__)
    // Those polled instead: each one's signature as last seen, and whether
    // it is a file; looked at by the poller's thread every poll_ms.
    struct Polled {
        unsigned long long sig = 0;
        bool file = false;
    };
    std::map<std::string, Polled> polls;  // (mu)
    int poll_mode = DirWatch::kPollNetwork, poll_ms = 2000;
    std::condition_variable_any poll_cv;
    std::jthread poller;

    void set_poll(int mode, int ms) {
        poll_mode = mode;
        poll_ms = std::max(200, ms);
    }
    size_t polled() {
        std::lock_guard lock(mu);
        return polls.size();
    }
    // Every poll_ms, each folder and file polled looked at; those whose
    // signature changed told as inotify's would be (a file as its folder).
    void poll_loop(std::stop_token st) {
        while (!st.stop_requested()) {
            {
                std::unique_lock lock(mu);
                poll_cv.wait_for(lock, st, std::chrono::milliseconds(poll_ms), [] { return false; });
            }
            if (st.stop_requested()) return;
            std::vector<std::pair<std::string, bool>> todo;
            {
                std::lock_guard lock(mu);
                for (const auto& [path, p] : polls) todo.emplace_back(path, p.file);
            }
            std::vector<std::pair<std::string, unsigned long long>> now;
            for (const auto& [path, file] : todo) now.emplace_back(path, fs_signature(path, file));
            std::vector<std::string> moved;
            {
                std::lock_guard lock(mu);
                for (const auto& [path, sig] : now) {
                    const auto it = polls.find(path);
                    if (it == polls.end() || it->second.sig == sig) continue;
                    it->second.sig = sig;
                    moved.push_back(it->second.file ? dir_of(path) : path);
                }
            }
            for (const std::string& dir : moved) heard(dir);
        }
    }
    // (mu let go of: its first look may take a while.)
    void poll(const std::string& path, bool file) {
        const unsigned long long sig = fs_signature(path, file);
        std::lock_guard lock(mu);
        polls.try_emplace(path, Polled{sig, file});
    }
    void poll_start() {
        if (!poller.joinable()) poller = jthread_start([this](std::stop_token st) { poll_loop(st); });
    }
    void poll_stop() {
        if (poller.joinable()) {
            poller.request_stop();
            poll_cv.notify_all();
            poller.join();
        }
        std::lock_guard lock(mu);
        polls.clear();
    }
    // Whether a folder (or a file's) is polled however well it could be watched.
    bool polls_it(const std::string& dir) const { return poll_mode == DirWatch::kPollAlways || (poll_mode == DirWatch::kPollNetwork && network_fs(dir)); }
#endif

#if defined(__APPLE__)
    void* mac = nullptr;

    // what: 1 a folder; 2 it and everything under it to be looked at again.
    static void heard_mac(void* ctx, const char* path, int what) {
        Impl* self = static_cast<Impl*>(ctx);
        std::string p = path;
        while (p.size() > 1 && p.back() == '/') p.pop_back();
        if (what & 2) return self->heard(p, true);
        self->heard(dir_of(p));  // (what changed in a folder: that folder)
        if (what & 1) self->heard(p);
    }
    std::string root_real;  // (the top folder, every link in it followed: FSEvents' names)
    // A folder with open files in it outside the top folder (or with none):
    // its own stream, whose events are for those files alone.
    struct FileDir {
        Impl* self = nullptr;
        std::string real;                          // (the folder, every link in it followed)
        dev_t dev = 0;                             // (and which it is: FSEvents may name it otherwise,
        ino_t ino = 0;                             // through /System/Volumes/Data)
        std::map<std::string, std::string> names;  // (mu) a file's name there: the folder as it was asked for
        void* mac = nullptr;
    };
    std::map<std::string, std::unique_ptr<FileDir>> file_dirs;  // (by the folder's real name)

    static std::string real_of(const std::string& path) {
        char real[PATH_MAX];
        return ::realpath(path.c_str(), real) ? std::string(real) : std::string();
    }
    static void heard_file(void* ctx, const char* path, int what) {
        FileDir* f = static_cast<FileDir*>(ctx);
        std::string p = path;
        while (p.size() > 1 && p.back() == '/') p.pop_back();
        std::vector<std::string> told;
        {
            std::lock_guard lock(f->self->mu);
            if (what & 2) {  // (events lost: every file's folder looked at again)
                for (const auto& [name, dir] : f->names) told.push_back(dir);
            } else if (const auto it = f->names.find(p.substr(p.find_last_of('/') + 1)); it != f->names.end()) {
                told.push_back(it->second);
            }
        }
        // (One of the files' names, in a folder under this one, or another
        // folder's name for it: only the folder itself, by its real name.)
        if (!(what & 2) && !told.empty() && dir_of(p) != f->real) {
            struct stat st;
            if (::stat(dir_of(p).c_str(), &st) != 0 || st.st_dev != f->dev || st.st_ino != f->ino) told.clear();
        }
        for (const std::string& dir : told) f->self->heard(dir);
    }
    void start(const std::string& dir) {
        stop();
        root_real = dir.empty() ? std::string() : real_of(dir);
        if (dir.empty()) return;
        mac = blit_watch_start(dir.c_str(), &Impl::heard_mac, this);
        add(dir);
    }
    void stop() {
        blit_watch_stop(mac);
        mac = nullptr;
        for (auto& [real, f] : file_dirs) blit_watch_stop(f->mac);  // (each waits for what its stream was doing)
        file_dirs.clear();
        poll_stop();
    }
    // (FSEvents tells of what this machine does on a network's file system,
    // not of what others do there: those folders are polled as well.)
    void add(const std::string& dir) {
        {
            std::lock_guard lock(mu);
            if (polls.contains(dir)) return;
        }
        if (!polls_it(dir)) return;
        poll_start();
        poll(dir, false);
    }
    // (The top folder's stream hears a file in it already.)
    void file(const std::string& path) {
        const size_t slash = path.find_last_of('/');
        const std::string dir = slash == std::string::npos ? std::string(".") : dir_of(path);
        const std::string name = slash == std::string::npos ? path : path.substr(slash + 1);
        const std::string real = real_of(dir);
        if (real.empty() || name.empty()) return;
        bool looked_at;
        {
            std::lock_guard lock(mu);
            looked_at = polls.contains(path);
        }
        if (!looked_at && polls_it(dir)) {
            poll_start();
            poll(path, true);
        }
        if (!root_real.empty() && (real == root_real || path_within(real, root_real))) return;
        std::unique_ptr<FileDir>& f = file_dirs[real];
        if (!f) {
            f = std::make_unique<FileDir>();
            f->self = this;
            f->real = real;
            struct stat st;
            if (::stat(real.c_str(), &st) == 0) f->dev = st.st_dev, f->ino = st.st_ino;
        }
        {
            std::lock_guard lock(mu);
            f->names[name] = slash == std::string::npos ? std::string() : dir;
        }
        if (!f->mac) f->mac = blit_watch_start(real.c_str(), &Impl::heard_file, f.get());
    }
    // The files asked for that are not among these let go of.
    void drop_files(const std::set<std::string>& keep) {
        std::vector<std::unique_ptr<FileDir>> gone;
        {
            std::lock_guard lock(mu);
            for (auto it = file_dirs.begin(); it != file_dirs.end();) {
                std::erase_if(it->second->names, [&](const auto& f) { return !keep.contains(f.second.empty() ? f.first : path_join(f.second, f.first)); });
                if (it->second->names.empty()) gone.push_back(std::move(it->second)), it = file_dirs.erase(it);
                else ++it;
            }
            std::erase_if(polls, [&](const auto& p) { return p.second.file && !keep.contains(p.first); });
        }
        for (const std::unique_ptr<FileDir>& f : gone) blit_watch_stop(f->mac);  // (not under mu: it waits for what its stream was doing, which takes it)
    }
    std::string warning() { return {}; }
    ~Impl() { stop(); }
#elif defined(__linux__)
    // A folder watched: by the names it was added as (more than one when a
    // link leads to it too), and which folder it was on disk.
    struct Dir {
        std::vector<std::string> paths;
        dev_t dev = 0;
        ino_t ino = 0;
        bool file = false;  // (a file watched for its writes: heard as its folder)
    };
    int fd = -1;
    int wake[2] = {-1, -1};
    std::map<int, Dir> dirs;             // (mu) watch descriptor -> folder
    std::map<std::string, int> watched;  // (mu) folder -> watch descriptor
    std::jthread thread;
    bool limit = false;      // (mu) inotify's watches have run out: the folders added since are polled
    bool no_inotify = false;  // inotify could not be had at all
    std::string warn;        // (mu) said once by warning()
    std::vector<std::string> stale_files;  // (mu) (overflowed(), with no top folder)

    std::string warning() {
        std::lock_guard lock(mu);
        return std::exchange(warn, std::string());
    }
    // (mu) Inotify's watches ran out at this one: it and those after it polled, and said once.
    void ran_out() {
        if (limit) return;
        limit = true;
        const std::string most = read_line("/proc/sys/fs/inotify/max_user_watches");
        warn = "inotify has no more watches for blit (fs.inotify.max_user_watches is " + (most.empty() ? std::string("reached") : most) +
               "): the folders not watched are looked at every " + std::to_string((poll_ms + 999) / 1000) +
               " s instead. To raise the limit: sudo sysctl fs.inotify.max_user_watches=524288 (and the same line in /etc/sysctl.d/90-inotify.conf to keep it)";
    }

    void start(const std::string& dir) {
        stop();
        if (dir.empty()) return;
        begin(dir);
        add(dir);
    }
    // The threads (and inotify) started: for a top folder, or for files
    // asked for with none (an open file outside any project).
    void begin(const std::string& dir) {
        poll_start();
        fd = inotify_init1(IN_NONBLOCK | IN_CLOEXEC);
        no_inotify = fd < 0;
        if (no_inotify) {
            std::lock_guard lock(mu);
            warn = std::string("inotify could not be used (") + std::strerror(errno) + "): the folders are looked at every " + std::to_string((poll_ms + 999) / 1000) +
                   " s instead";
        } else if (!pipe_cloexec(wake)) {
            ::close(fd);
            fd = -1;
            no_inotify = true;
        }
        if (fd < 0) return;
        thread = jthread_start([this, dir](std::stop_token st) {
            alignas(inotify_event) char buf[16384];
            while (!st.stop_requested()) {
                pollfd p[2] = {{fd, POLLIN, 0}, {wake[0], POLLIN, 0}};
                if (::poll(p, 2, -1) <= 0) continue;
                if (p[1].revents) break;
                const ssize_t n = ::read(fd, buf, sizeof buf);
                for (ssize_t at = 0; at < n;) {
                    const inotify_event* e = reinterpret_cast<const inotify_event*>(buf + at);
                    at += static_cast<ssize_t>(sizeof(inotify_event) + e->len);
                    if (e->mask & IN_Q_OVERFLOW) {
                        overflowed(dir);
                        continue;
                    }
                    std::vector<std::string> in;
                    {
                        std::lock_guard lock(mu);
                        const auto it = dirs.find(e->wd);
                        if (it == dirs.end()) continue;
                        in = it->second.paths;
                        if (it->second.file)
                            for (std::string& path : in) path = dir_of(path);
                        // Gone (its watch with it), or moved: its names, and
                        // those of the folders watched under it, are let go
                        // of, to be watched again if they are read again. (A
                        // file moved: its own watch alone.)
                        if (e->mask & IN_IGNORED) forget(e->wd);
                        else if ((e->mask & IN_MOVE_SELF) && it->second.file) forget(e->wd, true);
                        else if (e->mask & IN_MOVE_SELF)
                            for (const std::string& path : in) forget_under(path);
                    }
                    for (const std::string& path : in) {
                        heard(path);
                        if ((e->mask & IN_ISDIR) && e->len) heard(path_join(path, e->name));
                    }
                }
            }
        });
    }
    // (mu) A watch let go of: the system has (IN_IGNORED), or it is asked to.
    void forget(int wd, bool remove = false) {
        const auto it = dirs.find(wd);
        if (it == dirs.end()) return;
        for (const std::string& path : it->second.paths)
            if (const auto w = watched.find(path); w != watched.end() && w->second == wd) watched.erase(w);
        dirs.erase(it);
        if (remove) inotify_rm_watch(fd, wd);
    }
    // (mu) The folder at a path, and every one watched under it.
    void forget_under(const std::string& path) {
        std::vector<int> wds;
        for (auto it = watched.lower_bound(path); it != watched.end() && it->first.starts_with(path); ++it)
            if (it->first.size() == path.size() || it->first[path.size()] == '/') wds.push_back(it->second);
        for (const int wd : wds) forget(wd, true);
    }
    // What happened since the queue filled up is lost: each folder watched
    // is asked whether it is still the one at its name (one that went, or
    // moved, may have said so in what was lost), and everything is looked
    // at again.
    void overflowed(std::string top) {
        {
            std::lock_guard lock(mu);
            std::vector<int> stale;
            for (auto& [wd, d] : dirs) {
                std::erase_if(d.paths, [&](const std::string& path) {
                    struct stat st;
                    if (::stat(path.c_str(), &st) == 0 && st.st_dev == d.dev && st.st_ino == d.ino) return false;
                    watched.erase(path);
                    return true;
                });
                if (d.paths.empty()) stale.push_back(wd);
            }
            for (const int wd : stale) forget(wd, true);
            if (top.empty()) {  // (no top folder: the folders of the files watched)
                std::set<std::string> in;
                for (const auto& [wd, d] : dirs)
                    if (d.file)
                        for (const std::string& path : d.paths) in.insert(dir_of(path));
                for (const auto& [path, p] : polls)
                    if (p.file) in.insert(dir_of(path));
                stale_files.assign(in.begin(), in.end());
            }
        }
        if (top.empty()) {
            std::vector<std::string> in;
            {
                std::lock_guard lock(mu);
                in.swap(stale_files);
            }
            for (const std::string& dir : in) heard(dir);
            return;
        }
        heard(top, true);
    }
    // (tests: BLIT_INOTIFY_MAX, the limit on watches as if it were the system's)
    static size_t test_limit() {
        static const size_t n = [] {
            const char* e = std::getenv("BLIT_INOTIFY_MAX");
            return e && *e ? static_cast<size_t>(std::strtoull(e, nullptr, 10)) : ~size_t{0};
        }();
        return n;
    }
    void add(const std::string& dir) {
        if (!poller.joinable()) return;
        {
            std::lock_guard lock(mu);
            if (watched.contains(dir) || polls.contains(dir)) return;
        }
        struct stat st;
        if (::stat(dir.c_str(), &st) != 0) return;
        if (no_inotify || polls_it(dir)) return poll(dir, false);
        std::unique_lock lock(mu);
        if (limit) return lock.unlock(), poll(dir, false);
        int wd = -1;
        if (watched.size() >= test_limit()) errno = ENOSPC;
        else wd = inotify_add_watch(fd, dir.c_str(), IN_CREATE | IN_DELETE | IN_MOVED_FROM | IN_MOVED_TO | IN_CLOSE_WRITE | IN_ATTRIB | IN_DELETE_SELF | IN_MOVE_SELF);
        if (wd < 0) {
            if (errno == ENOSPC) {  // (the system's limit on watches: this one and those after it polled)
                ran_out();
                lock.unlock();
                poll(dir, false);
            }
            return;  // (else not kept: tried again when it is read again)
        }
        Dir& d = dirs[wd];
        d.paths.push_back(dir);
        d.dev = st.st_dev, d.ino = st.st_ino;
        watched[dir] = wd;
    }
    void file(const std::string& path) {
        if (!poller.joinable()) begin({});
        struct stat st;
        if (::stat(path.c_str(), &st) != 0 || !S_ISREG(st.st_mode)) return;
        const bool by_looking = no_inotify || polls_it(dir_of(path));
        std::unique_lock lock(mu);
        if (by_looking || limit) {
            if (polls.contains(path)) return;
            lock.unlock();
            return poll(path, true);
        }
        if (const auto w = watched.find(path); w != watched.end()) {
            const auto d = dirs.find(w->second);
            if (d != dirs.end() && d->second.dev == st.st_dev && d->second.ino == st.st_ino) return;
            forget(w->second, true);  // (another file in its place)
        }
        const int wd = watched.size() >= test_limit() ? -1 : inotify_add_watch(fd, path.c_str(), IN_MODIFY | IN_CLOSE_WRITE | IN_ATTRIB | IN_DELETE_SELF | IN_MOVE_SELF);
        if (wd < 0) {
            if (errno == ENOSPC || watched.size() >= test_limit()) {
                ran_out();
                lock.unlock();
                poll(path, true);
            }
            return;
        }
        Dir& d = dirs[wd];
        d.paths.push_back(path);
        d.dev = st.st_dev, d.ino = st.st_ino;
        d.file = true;
        watched[path] = wd;
    }
    // The files asked for that are not among these let go of.
    void drop_files(const std::set<std::string>& keep) {
        std::lock_guard lock(mu);
        std::vector<int> gone;
        for (auto& [wd, d] : dirs) {
            if (!d.file) continue;
            std::erase_if(d.paths, [&](const std::string& path) {
                if (keep.contains(path)) return false;
                watched.erase(path);
                return true;
            });
            if (d.paths.empty()) gone.push_back(wd);
        }
        for (const int wd : gone) forget(wd, true);
        std::erase_if(polls, [&](const auto& p) { return p.second.file && !keep.contains(p.first); });
    }
    void stop() {
        if (thread.joinable()) {
            thread.request_stop();
            if (wake[1] >= 0) (void)!::write(wake[1], "x", 1);
            thread.join();
        }
        poll_stop();
        for (int* f : {&fd, &wake[0], &wake[1]})
            if (*f >= 0) ::close(*f), *f = -1;
        std::lock_guard lock(mu);
        dirs.clear();
        watched.clear();
        limit = false;
    }
    ~Impl() { stop(); }
#else
    void start(const std::string&) {}
    void stop() {}
    void add(const std::string&) {}
    void file(const std::string&) {}
    void drop_files(const std::set<std::string>&) {}
    void set_poll(int, int) {}
    std::string warning() { return {}; }
    size_t polled() const { return 0; }
#endif
};

DirWatch::DirWatch() : impl_(std::make_unique<Impl>()) {}
DirWatch::~DirWatch() = default;

void DirWatch::set_notify(std::function<void()> fn) { impl_->notify = std::move(fn); }

void DirWatch::watch(const std::string& root) {
    if (root == impl_->root) return;
    impl_->root = root;
    impl_->start(root);
}

const std::string& DirWatch::root() const { return impl_->root; }

void DirWatch::add(const std::string& dir) { impl_->add(dir); }

void DirWatch::file(const std::string& path) { impl_->file(path); }

void DirWatch::only_files(const std::set<std::string>& paths) {
    impl_->drop_files(paths);
    for (const std::string& path : paths) impl_->file(path);
}

DirWatch::Changed DirWatch::take() {
    std::lock_guard lock(impl_->mu);
    Changed out;
    out.dirs.assign(impl_->changed.begin(), impl_->changed.end());
    out.trees.assign(impl_->trees.begin(), impl_->trees.end());
    impl_->changed.clear();
    impl_->trees.clear();
    return out;
}

void DirWatch::set_poll(int mode, int ms) { impl_->set_poll(mode, ms); }

std::string DirWatch::warning() { return impl_->warning(); }

size_t DirWatch::polled() const { return impl_->polled(); }

void DirWatch::held(const std::function<void()>& fn) {
    std::lock_guard lock(impl_->mu);
    fn();
}

}  // namespace blit
