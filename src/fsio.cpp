#include "fsio.hpp"


#include <dirent.h>
#include <fcntl.h>
#include <poll.h>
#include <signal.h>
#include <spawn.h>
#include <sys/stat.h>
#include <sys/wait.h>
#include <unistd.h>

#include <algorithm>
#include <atomic>
#include <cerrno>
#include <cstdio>
#include <cstdlib>
#include <cstring>
#include <filesystem>
#include <memory>

#include "remote.hpp"
#include "safewrite.hpp"
#include "spawn.hpp"

extern char** environ;

namespace blit {

std::string parent_of(const std::string& path) {
    std::string host, there;
    if (split_remote(path, &host, &there)) return remote_path(host, parent_of(there));  // (another machine's: its parent there)
    const size_t slash = path.find_last_of("/\\");
    if (slash == std::string::npos) return ".";
    return slash == 0 ? "/" : path.substr(0, slash);
}

std::string full_path(const std::string& path) {
    if (path.empty()) return {};
    if (path[0] == '/' || is_remote(path)) return path;
    // The working directory, asked for once: blit never changes its own
    // (only the programs it starts get others), and asking is a few system
    // calls, which the status bar and the breadcrumbs would make every key.
    static const std::string cwd = [] {
        // (getcwd with no buffer mallocs one, on Linux and macOS alike.)
        char* c = ::getcwd(nullptr, 0);
        std::string out = c ? c : "";
        std::free(c);
        if (!out.empty() && out.back() != '/') out += '/';
        return out;
    }();
    return cwd + path;
}

std::vector<FsEntry> fs_list(const std::string& dir) {
    std::vector<FsEntry> out;
    if (is_remote(dir)) {
        std::string there;
        std::vector<RemoteEntry> list;
        if (const std::shared_ptr<Remote> r = remote_for(dir, &there); r && r->list(there, &list))
            for (RemoteEntry& e : list) out.push_back({std::move(e.name), e.dir});
    } else if (DIR* d = ::opendir(dir.c_str())) {
        while (const dirent* e = ::readdir(d)) {
            const char* name = e->d_name;
            if (name[0] == '.' && (name[1] == 0 || (name[1] == '.' && name[2] == 0))) continue;
            bool is_dir = e->d_type == DT_DIR;
            if (e->d_type == DT_UNKNOWN || e->d_type == DT_LNK) is_dir = fs_kind(dir + "/" + name) == 2;
            out.push_back({name, is_dir});
        }
        ::closedir(d);
    }
    std::sort(out.begin(), out.end(), [](const FsEntry& a, const FsEntry& b) { return a.name < b.name; });
    return out;
}

int fs_kind(const std::string& path) {
    if (is_remote(path)) {
        std::string there;
        RemoteStat rs;
        const std::shared_ptr<Remote> r = remote_for(path, &there);
        if (!r || !r->stat(there, &rs)) return 0;
        return rs.kind == 2 ? 2 : rs.kind == 0 ? 0 : 1;
    }
    struct stat st;
    if (::stat(path.c_str(), &st) != 0) return 0;
    return S_ISDIR(st.st_mode) ? 2 : 1;
}

std::vector<std::string> files_under(const std::string& dir, std::initializer_list<std::string_view> ends, int depth, size_t most) {
    std::vector<std::string> out;
    auto walk = [&](auto& self, const std::string& at, int left) -> void {
        for (const FsEntry& e : fs_list(at)) {
            if (out.size() >= most) return;
            if (e.name.starts_with('.') || e.name == "node_modules") continue;
            const std::string p = at + "/" + e.name;
            if (e.dir) {
                if (left > 0) self(self, p, left - 1);
                continue;
            }
            for (const std::string_view end : ends)
                if (e.name.ends_with(end)) {
                    out.push_back(p);
                    break;
                }
        }
    };
    walk(walk, dir, depth);
    return out;
}

bool fs_read(const std::string& path, std::string* text, u64 most) {
    text->clear();
    if (is_remote(path)) {
        std::string there;
        const std::shared_ptr<Remote> r = remote_for(path, &there);
        return r && r->read(there, most, text) == 0;
    }
    FILE* f = std::fopen(path.c_str(), "rb");
    if (!f) return false;
    char buf[65536];
    for (size_t k; text->size() < most && (k = std::fread(buf, 1, sizeof buf, f)) > 0;) text->append(buf, k);
    std::fclose(f);
    if (text->size() > most) text->resize(most);
    return true;
}

bool fs_read_whole(const std::string& path, std::string* bytes, std::string* why, u64 most, std::stop_token stop, i64* modified) {
    if (is_remote(path)) return fs_read_range(path, 0, ~0ull, most, bytes, why, stop, {}, modified);
    // (A byte more than may be, to tell a file of just that size from a larger one.)
    if (!fs_read(path, bytes, most + 1)) return *why = fs_kind(path) == 0 ? "there is no such file" : "the file could not be read", false;
    if (bytes->size() > most) return *why = "the file is too big (over " + std::to_string(most >> 20) + " MB)", false;
    return true;
}

bool fs_read_range(const std::string& path, u64 offset, u64 length, u64 most, std::string* bytes, std::string* why, std::stop_token stop,
                   const std::function<void(u64 done, u64 total)>& progress, i64* modified) {
    const std::string too_big = "the file is too big (over " + std::to_string(most >> 20) + " MB)";
    bytes->clear();
    if (is_remote(path)) {
        std::string there;
        std::shared_ptr<Remote> r;
        for (int waited = 0; !r && waited < 30000 && !stop.stop_requested(); waited += 200) r = remote_for(path, &there, 200);
        if (!r) return *why = remote_error(path), false;
        switch (r->fetch(there, offset, length, most, bytes, stop, progress, modified)) {
            case 0: return true;
            case 1: *why = "there is no such file"; break;
            case 2: *why = "it is not a file"; break;
            case 3: *why = too_big; break;
            case kFetchStopped: *why = "stopped"; break;
            default: *why = remote_error(path); break;
        }
        return false;
    }
    FILE* f = std::fopen(path.c_str(), "rb");
    if (!f) return *why = fs_kind(path) == 0 ? "there is no such file" : "the file could not be read", false;
    std::fseek(f, 0, SEEK_END);
    const long end = std::ftell(f);
    const u64 size = end > 0 ? static_cast<u64>(end) : 0, n = offset < size ? std::min(length, size - offset) : 0;
    if (n > most) {
        std::fclose(f);
        return *why = too_big, false;
    }
    std::fseek(f, static_cast<long>(std::min(offset, size)), SEEK_SET);
    bytes->resize(static_cast<size_t>(n));
    const size_t got = n ? std::fread(bytes->data(), 1, static_cast<size_t>(n), f) : 0;
    std::fclose(f);
    bytes->resize(got);
    if (progress) progress(got, n);
    return true;
}

int fs_remote_wave(const std::string& path, u64 most, u64 fetch_most, std::string* bytes, std::string* why, std::stop_token stop) {
    bytes->clear();
    std::string there;
    std::shared_ptr<Remote> r;
    for (int waited = 0; !r && waited < 30000 && !stop.stop_requested(); waited += 200) r = remote_for(path, &there, 200);
    if (!r) return *why = remote_error(path), 2;
    std::string lanes;
    u64 size = 0;
    const int read = r->wave_read(there, most, &lanes, &size, why);
    if (read != 0) return read;
    if (size > fetch_most) {
        r->wave_done(lanes);
        return 3;
    }
    const int got = r->fetch(lanes, 0, ~0ull, fetch_most, bytes, stop, {}, nullptr);
    r->wave_done(lanes);
    if (got == 0) return 0;
    if (got == 3) return 3;
    *why = got == kFetchStopped ? "stopped" : remote_error(path);
    return 2;
}

i64 fs_remote_stamp(const std::string& path) {
    std::string there;
    const std::shared_ptr<Remote> r = remote_for(path, &there);
    RemoteStat st;
    return r && r->stat(there, &st) && st.kind == 1 ? st.modified_ns : 0;
}

bool fs_write(const std::string& path, std::string_view text, std::string* err, unsigned flags) {
    if (is_remote(path)) {
        std::string there;
        const std::shared_ptr<Remote> r = remote_for(path, &there);
        if (!r) return *err = remote_error(path), false;
        return r->write(there, std::string(text), err);
    }
    return safe_write(path, text, err, flags) == SafeWrite::kOpen;  // (beside it, then in its place: safewrite.hpp)
}

bool fs_copy(const std::string& from, const std::string& to, std::string* why, std::stop_token stop) {
    constexpr u64 kPart = 4u << 20;  // (no larger than a fetch the bottom row lists: the copy is listed itself)
    // Where it comes from: its size, and a part of it at a time.
    u64 size = 0;
    int in = -1;
    if (is_remote(from)) {
        std::string there;
        std::shared_ptr<Remote> r;
        for (int waited = 0; !r && waited < 30000 && !stop.stop_requested(); waited += 200) r = remote_for(from, &there, 200);
        if (!r) return *why = remote_error(from), false;
        RemoteStat st;
        if (!r->stat(there, &st)) return *why = remote_error(from), false;
        if (st.kind != 1) return *why = st.kind == 0 ? "there is no such file" : "it is not a file", false;
        size = st.size;
        if (r->agent_level() < 5) {  // (an older agent sends a file whole, however it is asked: read so, as before)
            std::string bytes;
            return fs_read_whole(from, &bytes, why, 4ull << 30, stop) && fs_write(to, bytes, why);
        }
    } else {
        in = ::open(from.c_str(), O_RDONLY | O_CLOEXEC);
        struct stat st{};
        if (in < 0 || ::fstat(in, &st) != 0 || !S_ISREG(st.st_mode)) {
            if (in >= 0) ::close(in);
            return *why = fs_kind(from) == 0 ? "there is no such file" : fs_kind(from) == 2 ? "it is not a file" : "the file could not be read", false;
        }
        size = static_cast<u64>(st.st_size);
    }
    const u64 shown = size > kPart ? Remote::transfer_shown(from, size) : 0;
    u64 done = 0;
    auto next = [&](std::string* part, bool* last) {
        if (stop.stop_requested() || (shown && !Remote::transfer_done(shown, done))) return *why = "stopped", false;
        const u64 n = std::min(kPart, size - done);
        part->clear();
        if (in < 0) {
            if (!fs_read_range(from, done, n, n, part, why, stop)) return false;
        } else {
            part->resize(static_cast<size_t>(n));
            for (size_t got = 0; got < n;) {
                const ssize_t k = ::read(in, part->data() + got, static_cast<size_t>(n) - got);
                if (k < 0 && errno == EINTR) continue;
                if (k <= 0) return *why = k < 0 ? errno_text(errno) : std::string("the file became shorter as it was read"), false;
                got += static_cast<size_t>(k);
            }
        }
        if (part->size() != n) return *why = "the file became shorter as it was read", false;
        done += n;
        *last = done >= size;
        return true;
    };
    bool ok;
    if (is_remote(to)) {
        std::string there;
        const std::shared_ptr<Remote> r = remote_for(to, &there);
        ok = r ? r->write_parts(there, next, why) : (*why = remote_error(to), false);
    } else {
        // (Beside the file, then in its place: never seen half written. A
        // link is written through to the file it names.)
        std::error_code ec;
        const std::filesystem::path real = std::filesystem::exists(to, ec) ? std::filesystem::canonical(to, ec) : std::filesystem::path(to);
        const std::string target = ec ? to : real.string();
        const std::string tmp = target + ".blit-tmp";
        struct stat had{};
        const bool was = ::stat(target.c_str(), &had) == 0;
        const int out = ::open(tmp.c_str(), O_WRONLY | O_CREAT | O_TRUNC | O_CLOEXEC, 0644);
        ok = out >= 0;
        if (!ok) *why = errno_text(errno);
        else if (was) ::fchmod(out, had.st_mode & 07777);  // (the mode the file it takes the place of had)
        std::string part;
        for (bool last = false; ok && !last;) {
            ok = next(&part, &last);
            for (size_t put = 0; ok && put < part.size();) {
                const ssize_t k = ::write(out, part.data() + put, part.size() - put);
                if (k < 0 && errno == EINTR) continue;
                if (k <= 0) ok = false, *why = errno_text(errno);
                else put += static_cast<size_t>(k);
            }
        }
        if (out >= 0 && ::close(out) != 0 && ok) ok = false, *why = errno_text(errno);
        if (ok && ::rename(tmp.c_str(), target.c_str()) != 0) ok = false, *why = errno_text(errno);
        if (!ok && out >= 0) ::unlink(tmp.c_str());
    }
    if (in >= 0) ::close(in);
    if (shown) Remote::transfer_end(shown);
    return ok;
}

bool fs_mkdirs(const std::string& path, std::string* err) {
    if (is_remote(path)) {
        std::string there;
        const std::shared_ptr<Remote> r = remote_for(path, &there);
        if (!r) return *err = remote_error(path), false;
        return r->make_dir(there, true, err);
    }
    std::error_code ec;
    std::filesystem::create_directories(path, ec);
    if (ec && fs_kind(path) != 2) return *err = ec.message(), false;
    return true;
}

std::string cache_dir() {
    if (const char* d = std::getenv("BLIT_CACHE_DIR"); d && *d) return d;
#if defined(__APPLE__)
    if (const char* home = std::getenv("HOME"); home && *home) return std::string(home) + "/Library/Caches/blit";
#else
    if (const char* x = std::getenv("XDG_CACHE_HOME"); x && *x) return std::string(x) + "/blit";
    if (const char* home = std::getenv("HOME"); home && *home) return std::string(home) + "/.cache/blit";
#endif
    return {};
}

std::string blit_data_dir() {
    if (const char* x = std::getenv("XDG_DATA_HOME"); x && *x) return std::string(x) + "/blit";
    if (const char* home = std::getenv("HOME"); home && *home) return std::string(home) + "/.local/share/blit";
    return {};
}

std::string blit_state_dir() {
    if (const char* d = std::getenv("BLIT_STATE_DIR"); d && *d) return d;
#if defined(__APPLE__)
    if (const char* home = std::getenv("HOME"); home && *home) return std::string(home) + "/Library/Application Support/blit";
#else
    if (const char* x = std::getenv("XDG_STATE_HOME"); x && *x) return std::string(x) + "/blit";
    if (const char* home = std::getenv("HOME"); home && *home) return std::string(home) + "/.local/state/blit";
#endif
    return {};
}

void fs_private_roots(const std::string& more) {
#if !defined(_WIN32)
    for (const std::string& d : {cache_dir(), blit_data_dir(), blit_state_dir(), more}) {
        if (d.empty()) continue;
        std::string err;
        if (fs_mkdirs(d, &err)) ::chmod(d.c_str(), 0700);
    }
#else
    (void)more;
#endif
}

namespace {

std::atomic<bool> g_state_in_repo{false};

}  // namespace

void set_state_in_repo(bool on) { g_state_in_repo = on; }

std::string project_state(const std::string& root, std::string_view what) {
    std::string dir = root;
    while (dir.size() > 1 && dir.back() == '/') dir.pop_back();
    const std::string in_repo = dir + "/.blit/" + std::string(what);
    if (g_state_in_repo || is_remote(dir) || fs_kind(in_repo) == 2) return in_repo;
    const std::string state = blit_state_dir();
    if (state.empty()) return in_repo;
    // (Named for the folder, to be found by eye, and a hash of its whole path, FNV-1a's.)
    u64 h = 0xcbf29ce484222325ull;
    for (const char c : dir) h = (h ^ static_cast<u8>(c)) * 0x100000001b3ull;
    char hex[20];
    std::snprintf(hex, sizeof hex, "%012llx", static_cast<unsigned long long>(h & 0xffffffffffffull));
    std::string name = dir.substr(dir.find_last_of('/') + 1);
    for (char& c : name)
        if (c == ' ' || c == ':' || c == '\\') c = '_';
    return state + "/projects/" + (name.empty() ? std::string("root") : name) + "-" + hex + "/" + std::string(what);
}

namespace {

// What comes out of fd until it closes, or until `until` (ns), or `stop`.
void read_all(int fd, std::string* out, u64 until, const std::stop_token& stop = {}) {
    char buf[16384];
    for (;;) {
        const u64 now = now_ns();
        if (now >= until || stop.stop_requested()) return;
        pollfd p{fd, POLLIN, 0};
        const int r = ::poll(&p, 1, static_cast<int>(std::min<u64>((until - now) / 1'000'000 + 1, stop.stop_possible() ? 200 : 1000)));
        if (r < 0 && errno != EINTR) return;
        if (r <= 0) continue;
        const ssize_t k = ::read(fd, buf, sizeof buf);
        if (k == 0 || (k < 0 && errno != EINTR && errno != EAGAIN)) return;
        if (k > 0) out->append(buf, static_cast<size_t>(k));
        if (out->size() > (64u << 20)) return;
    }
}

}  // namespace

bool fs_run(const std::string& dir, const std::string& command, std::string* out, int ms) { return fs_run(dir, command, out, ms, std::stop_token()); }

bool fs_run(const std::string& dir, const std::string& command, std::string* out, int ms, std::stop_token stop) {
    out->clear();
    // (A login shell's: the PATH a terminal would have, where a program started from the Dock has little.)
    const std::vector<std::string> argv = {"/bin/sh", "-c", "exec \"${SHELL:-/bin/sh}\" -lc \"$1\" </dev/null 2>/dev/null", "sh", command};
    const u64 until = now_ns() + static_cast<u64>(ms) * 1'000'000;
    std::string host, there;
    if (split_remote(dir, &host, &there)) {
        const std::shared_ptr<Remote> r = remote_for(dir, &there, kRemoteWaitMs);
        RemoteProc p;
        p.errors = false;  // (the shell sends them to /dev/null anyway)
        std::string err;
        if (!r || !r->spawn(argv, there, {}, &p, &err)) return false;
        ::close(p.in);
        read_all(p.out, out, until, stop);
        ::close(p.out);
        if (!stop.stop_possible()) {
            const int code = r->wait(p.id, static_cast<int>(std::max<i64>(0, static_cast<i64>(until - std::min(until, now_ns())) / 1'000'000)));
            if (code == -2) r->kill(p.id, SIGKILL);
            return code == 0;
        }
        for (;;) {  // (a little at a time, to see a stop)
            const int code = r->wait(p.id, 200);
            if (code != -2) return code == 0;
            if (stop.stop_requested() || now_ns() >= until) {
                r->kill(p.id, SIGKILL);
                return false;
            }
        }
    }
    int pipe_out[2];
    if (::pipe(pipe_out) != 0) return false;
    ::fcntl(pipe_out[0], F_SETFD, FD_CLOEXEC);
    posix_spawn_file_actions_t fa;
    posix_spawn_file_actions_init(&fa);
    posix_spawn_file_actions_addopen(&fa, 0, "/dev/null", O_RDONLY, 0);
    posix_spawn_file_actions_adddup2(&fa, pipe_out[1], 1);
    posix_spawn_file_actions_addclose(&fa, pipe_out[1]);
    posix_spawn_file_actions_addopen(&fa, 2, "/dev/null", O_WRONLY, 0);
    if (!dir.empty()) {
#if defined(__APPLE__) && defined(__MAC_26_0) && __MAC_OS_X_VERSION_MIN_REQUIRED >= __MAC_26_0
        posix_spawn_file_actions_addchdir(&fa, dir.c_str());
#else
        posix_spawn_file_actions_addchdir_np(&fa, dir.c_str());
#endif
    }
    std::vector<std::string> words = argv;
    std::vector<char*> args;
    for (std::string& w : words) args.push_back(w.data());
    args.push_back(nullptr);
    // Nothing else this process has open goes into the command: not the pipes of a language server
    // being started on another thread (whose reader would then wait for this command to end).
    posix_spawnattr_t attr;
    spawn_attr_init(&attr);
    short flags = 0;
#if defined(POSIX_SPAWN_CLOEXEC_DEFAULT)
    flags |= POSIX_SPAWN_CLOEXEC_DEFAULT;
#elif defined(__GLIBC__)
    posix_spawn_file_actions_addclosefrom_np(&fa, 3);  // (glibc: the same, as the last of the file actions)
#endif
    // (One that can be stopped: a process group of its own, which is
    // killed whole, the login shell and what it started.)
    if (stop.stop_possible()) {
        flags |= POSIX_SPAWN_SETPGROUP;
        posix_spawnattr_setpgroup(&attr, 0);
    }
    spawn_attr_flags(&attr, flags);
    pid_t pid = -1;
    const int rc = ::posix_spawn(&pid, args[0], &fa, &attr, args.data(), environ);
    posix_spawnattr_destroy(&attr);
    posix_spawn_file_actions_destroy(&fa);
    ::close(pipe_out[1]);
    if (rc != 0) {
        ::close(pipe_out[0]);
        return false;
    }
    read_all(pipe_out[0], out, until, stop);
    ::close(pipe_out[0]);
    int st = 0;
    while (::waitpid(pid, &st, WNOHANG) == 0) {
        if (now_ns() >= until || stop.stop_requested()) {
            ::kill(stop.stop_possible() ? -pid : pid, SIGKILL);
            ::waitpid(pid, &st, 0);
            return false;
        }
        ::usleep(2000);
    }
    return WIFEXITED(st) && WEXITSTATUS(st) == 0;
}

bool user_processes(const std::string& dir, std::vector<std::pair<std::string, i64>>* procs) {
    std::string out;
    if (!fs_run(dir, "ps -x -o pid= -o comm=", &out, 5000)) return false;
    const i64 self = static_cast<i64>(::getpid());
    for (size_t at = 0; at < out.size();) {
        size_t end = out.find('\n', at);
        if (end == std::string::npos) end = out.size();
        const std::string line = out.substr(at, end - at);
        at = end + 1;
        const size_t a = line.find_first_not_of(' ');
        if (a == std::string::npos) continue;
        const size_t sp = line.find(' ', a);
        if (sp == std::string::npos) continue;
        const i64 pid = std::atoll(line.c_str() + a);
        const std::string name = line.substr(line.find_first_not_of(' ', sp));
        if (pid <= 0 || pid == self) continue;
        procs->emplace_back(name.substr(name.find_last_of('/') + 1) + "  " + std::to_string(pid) + "  " + name, pid);
    }
    std::ranges::sort(*procs);
    return true;
}

}  // namespace blit
