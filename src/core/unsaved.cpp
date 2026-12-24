#include "unsaved.hpp"

#include <dirent.h>
#include <fcntl.h>
#include <signal.h>
#include <sys/file.h>
#include <sys/stat.h>
#include <unistd.h>

#include <algorithm>
#include <cerrno>
#include <cstdio>
#include <cstdlib>
#include <cstring>
#include <ctime>
#include <map>
#include <mutex>

#include "fsio.hpp"
#include "safewrite.hpp"

namespace blit {

namespace {

constexpr std::string_view kList = ".list";
constexpr u64 kListMost = 64u << 20;

std::mutex g_mu;
std::map<std::string, int> g_locks;  // (g_mu) each folder of runs this one has its file in: that file, open and locked

std::vector<std::string> names_in(const std::string& dir) {
    std::vector<std::string> out;
    if (DIR* d = ::opendir(dir.c_str())) {
        while (const dirent* e = ::readdir(d))
            if (std::string_view(e->d_name) != "." && std::string_view(e->d_name) != "..") out.emplace_back(e->d_name);
        ::closedir(d);
    }
    return out;
}

bool file_there(const std::string& path) {
    struct stat st;
    return ::stat(path.c_str(), &st) == 0 && S_ISREG(st.st_mode);
}

bool pid_running(const std::string& name) {
    const long pid = std::strtol(name.c_str(), nullptr, 10);
    return pid > 0 && (::kill(static_cast<pid_t>(pid), 0) == 0 || errno == EPERM);
}

// (The process and when it began: a process number is used again.)
const std::string& run_name() {
    static const std::string name = [] {
        timespec now{};
        ::clock_gettime(CLOCK_REALTIME, &now);
        char b[48];
        std::snprintf(b, sizeof b, "%ld-%llx", static_cast<long>(::getpid()),
                      static_cast<unsigned long long>(now.tv_sec) * 1000 + static_cast<unsigned long long>(now.tv_nsec) / 1'000'000);
        return std::string(b);
    }();
    return name;
}

// Whether the file of a run is locked by it.
bool locked(const std::string& file, const std::string& run) {
    const int fd = ::open(file.c_str(), O_RDONLY | O_CLOEXEC);
    if (fd < 0) return false;  // (taken away: the run has ended)
    const bool free = ::flock(fd, LOCK_SH | LOCK_NB) == 0;
    const int why = errno;
    ::close(fd);
    if (free) return false;
    return why == EWOULDBLOCK || pid_running(run);  // (a disk with no locks: as well as can be told)
}

// The run a file of the folder is of ("" for one that is no run's).
std::string run_of(std::string_view name) {
    const size_t dot = name.find('.');
    return dot == std::string_view::npos ? std::string() : std::string(name.substr(0, dot));
}

}  // namespace

const std::string& unsaved_run(const std::string& runs) {
    const std::string& mine = run_name();
    std::lock_guard l(g_mu);
    if (g_locks.contains(runs)) return mine;
    std::string err;
    if (!fs_mkdirs(runs, &err)) return mine;
    for (const std::string& name : names_in(runs))
        if (name[0] != '.' && name != mine && !locked(runs + "/" + name, name)) ::unlink((runs + "/" + name).c_str());
    // (Locked before it has its name, so that no other blit finds it free.)
    const std::string made = runs + "/." + mine;
    const int fd = ::open(made.c_str(), O_RDWR | O_CREAT | O_CLOEXEC, 0600);
    if (fd < 0) return mine;
    (void)::flock(fd, LOCK_EX | LOCK_NB);
    if (::rename(made.c_str(), (runs + "/" + mine).c_str()) != 0) {
        ::unlink(made.c_str());
        ::close(fd);
        return mine;
    }
    g_locks[runs] = fd;  // (never closed: the lock goes with the process)
    return mine;
}

bool unsaved_running(const std::string& runs, const std::string& run) { return run == run_name() || locked(runs + "/" + run, run); }

std::string unsaved_line(const UnsavedText& t) {
    return "snap\t" + t.name + "\t" + std::to_string(t.line) + "\t" + std::to_string(t.col) + "\t" + std::to_string(t.stamp) + "\t" + t.path + "\n";
}

bool unsaved_line_read(std::string_view line, UnsavedText* out) {
    std::string_view f[6];
    for (size_t i = 0; i < 5; ++i) {
        const size_t tab = line.find('\t');
        if (tab == std::string_view::npos) return false;
        f[i] = line.substr(0, tab);
        line.remove_prefix(tab + 1);
    }
    f[5] = line;  // (last: a path may have tabs)
    if (f[0] != "snap" || f[1].empty() || f[1][0] == '.' || f[1].find('/') != std::string_view::npos) return false;
    out->name = f[1];
    out->line = std::strtoull(std::string(f[2]).c_str(), nullptr, 10);
    out->col = std::strtoull(std::string(f[3]).c_str(), nullptr, 10);
    out->stamp = std::strtoll(std::string(f[4]).c_str(), nullptr, 10);
    out->path = f[5];
    return true;
}

std::vector<UnsavedText> unsaved_left(const std::string& folder, const std::string& runs, const std::vector<UnsavedText>& named, std::set<std::string>* files) {
    std::vector<UnsavedText> out;
    for (const UnsavedText& t : named) {
        if (!file_there(folder + "/" + t.name)) continue;
        out.push_back(t);
        if (!pid_running(t.name)) files->insert(t.name);
    }
    std::vector<std::string> names = names_in(folder);
    std::ranges::sort(names);
    std::set<std::string> ended;
    for (const std::string& name : names) {
        if (name[0] == '.' || !name.ends_with(kList)) continue;
        const std::string run = name.substr(0, name.size() - kList.size());
        std::string list;
        if (unsaved_running(runs, run) || !fs_read(folder + "/" + name, &list, kListMost)) continue;
        ended.insert(run);
        for (size_t at = 0; at < list.size();) {
            const size_t nl = std::min(list.find('\n', at), list.size());
            UnsavedText t;
            if (unsaved_line_read(std::string_view(list).substr(at, nl - at), &t) && file_there(folder + "/" + t.name)) out.push_back(std::move(t));
            at = nl + 1;
        }
    }
    for (const std::string& name : names)
        if (name[0] != '.' && ended.contains(run_of(name))) files->insert(name);
    return out;
}

bool unsaved_write(const std::string& folder, const std::string& name, std::span<const Piece> pieces, std::string* why) {
    if (!fs_mkdirs(folder, why)) return false;
    SafeWrite w;
    bool ok = w.begin(folder + "/" + name, SafeWrite::kForce) == SafeWrite::kOpen;
    for (const Piece& p : pieces) ok = ok && w.add(std::string_view(p.p, p.len));
    if (ok && w.commit()) return true;
    *why = w.why();
    return false;
}

bool unsaved_list_write(const std::string& folder, const std::string& run, const std::string& list, std::string* why) {
    const std::string file = folder + "/" + run + std::string(kList);
    if (list.empty()) {
        if (::unlink(file.c_str()) == 0 || errno == ENOENT || errno == ENOTDIR) return true;
        return *why = std::strerror(errno), false;
    }
    return fs_mkdirs(folder, why) && safe_write(file, list, why, SafeWrite::kForce) == SafeWrite::kOpen;
}

void unsaved_clean(const std::string& folder, const std::string& runs, const std::set<std::string>& keep, const std::set<std::string>& taken) {
    size_t left = 0;
    for (const std::string& name : names_in(folder)) {
        bool gone = false;
        if (name[0] == '.') {  // (half written: safewrite.cpp's name for it)
            const std::string run = run_of(std::string_view(name).substr(1));
            gone = !run.empty() && !unsaved_running(runs, run);
        } else {
            gone = !keep.contains(name) && (taken.contains(name) || (run_of(name) == run_name() && !name.ends_with(kList)));
        }
        if (!gone || ::unlink((folder + "/" + name).c_str()) != 0) ++left;
    }
    if (!left) ::rmdir(folder.c_str());
}

}  // namespace blit
