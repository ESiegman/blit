#include "treemem.hpp"

#include <fcntl.h>
#include <unistd.h>
#if defined(__APPLE__)
#include <libproc.h>
#include <sys/resource.h>
#endif

#include <algorithm>
#include <charconv>
#include <cstdio>
#if defined(__linux__)
#include <dirent.h>
#endif

namespace blit {

u64 proc_kb_line(std::string_view text, std::string_view name) {
    for (size_t at = 0; at < text.size();) {
        size_t nl = text.find('\n', at);
        if (nl == std::string_view::npos) nl = text.size();
        std::string_view line = text.substr(at, nl - at);
        at = nl + 1;
        if (!line.starts_with(name)) continue;
        line.remove_prefix(name.size());
        while (!line.empty() && (line[0] == ' ' || line[0] == '\t')) line.remove_prefix(1);
        u64 kb = 0;
        std::from_chars(line.data(), line.data() + line.size(), kb);
        return kb * 1024;
    }
    return 0;
}

namespace {

constexpr size_t kMostOfThem = 256;  // (a tree larger than this: the first of it)

#if defined(__linux__)

std::string slurp(const std::string& path) {
    std::string s;
    const int fd = ::open(path.c_str(), O_RDONLY | O_CLOEXEC);
    if (fd < 0) return s;
    char buf[4096];
    for (ssize_t k; (k = ::read(fd, buf, sizeof buf)) > 0 && s.size() < (1u << 20);) s.append(buf, static_cast<size_t>(k));
    ::close(fd);
    return s;
}
std::string of(i64 pid, const char* what) { return "/proc/" + std::to_string(pid) + "/" + what; }

void add_children(i64 pid, std::vector<i64>* out) {
    DIR* const d = ::opendir(of(pid, "task").c_str());
    if (!d) return;
    while (const dirent* e = ::readdir(d)) {
        if (e->d_name[0] < '1' || e->d_name[0] > '9') continue;
        const std::string s = slurp(of(pid, "task/") + e->d_name + "/children");
        for (const char *p = s.data(), *end = p + s.size(); p < end;) {
            i64 child = 0;
            const auto r = std::from_chars(p, end, child);
            if (child > 0) out->push_back(child);
            p = r.ptr == p ? p + 1 : r.ptr;
        }
    }
    ::closedir(d);
}
// (This process is their next of kin: kernelkeep.cpp's PR_SET_CHILD_SUBREAPER.)
void add_orphans(i64 /*root*/, std::vector<i64>* out) { add_children(::getpid(), out); }
u64 resident(i64 pid) { return proc_kb_line(slurp(of(pid, "status")), "VmRSS:"); }
// (Its share of what it shares with others: pages it was forked with are one page among them.)
u64 share(i64 pid) {
    const u64 pss = proc_kb_line(slurp(of(pid, "smaps_rollup")), "Pss:");
    return pss ? pss : resident(pid);
}
u64 high(i64 pid) { return proc_kb_line(slurp(of(pid, "status")), "VmHWM:"); }
void forget_high(i64 pid) {
    const int fd = ::open(of(pid, "clear_refs").c_str(), O_WRONLY | O_CLOEXEC);
    if (fd < 0) return;
    (void)!::write(fd, "5", 1);  // (its peak is what it has now)
    ::close(fd);
}

#elif defined(__APPLE__)

void add_children(i64 pid, std::vector<i64>* out) {
    pid_t pids[kMostOfThem];
    const int n = ::proc_listchildpids(static_cast<pid_t>(pid), pids, sizeof pids);
    for (int k = 0; k < std::min<int>(n, kMostOfThem); ++k)
        if (pids[k] > 0) out->push_back(pids[k]);
}
// (They are still in its group, where they took none of their own.)
void add_orphans(i64 root, std::vector<i64>* out) {
    pid_t pids[kMostOfThem];
    const int n = ::proc_listpgrppids(static_cast<pid_t>(root), pids, sizeof pids);
    for (int k = 0; k < std::min<int>(n, kMostOfThem); ++k)
        if (pids[k] > 0) out->push_back(pids[k]);
}
bool usage(i64 pid, rusage_info_v4* u) { return ::proc_pid_rusage(static_cast<int>(pid), RUSAGE_INFO_V4, reinterpret_cast<rusage_info_t*>(u)) == 0; }
u64 resident(i64 pid) {
    rusage_info_v4 u{};
    return usage(pid, &u) ? u.ri_phys_footprint : 0;
}
u64 share(i64 pid) { return resident(pid); }
u64 high(i64 pid) {
    rusage_info_v4 u{};
    return usage(pid, &u) ? u.ri_lifetime_max_phys_footprint : 0;
}
void forget_high(i64) {}

#else

void add_children(i64, std::vector<i64>*) {}
void add_orphans(i64, std::vector<i64>*) {}
u64 resident(i64) { return 0; }
u64 share(i64) { return 0; }
u64 high(i64) { return 0; }
void forget_high(i64) {}

#endif

}  // namespace

std::vector<i64> TreeMemory::tree() const {
    std::vector<i64> all;
    std::vector<i64> more;
    const auto add = [&] {
        for (const i64 pid : more)
            if (all.size() < kMostOfThem && std::ranges::find(all, pid) == all.end()) all.push_back(pid);
        more.clear();
    };
    if (root_ > 0) all.push_back(root_);
    if (root_ > 0 && keeper_) add_orphans(root_, &more), add();
    for (size_t k = 0; k < all.size(); ++k) add_children(all[k], &more), add();
    return all;
}

u64 TreeMemory::now() {
    const std::vector<i64> all = tree();
    u64 sum = 0;
    for (const i64 pid : all) sum += all.size() == 1 ? resident(pid) : share(pid);
    return sum;
}

void TreeMemory::begin() {
    main_ = 0, all_was_ = 0;
    u64 largest = 0;
    const std::vector<i64> all = tree();
    for (const i64 pid : all) {
        const u64 is = all.size() == 1 ? resident(pid) : share(pid);
        all_was_ += is;
        if (is >= largest) largest = is, main_ = pid;
    }
    main_was_ = main_ ? resident(main_) : 0;
    if (main_) forget_high(main_);
    main_high_ = main_ ? high(main_) : 0;
    seen_ = all_was_;
}

void TreeMemory::look() { seen_ = std::max(seen_, now()); }

u64 TreeMemory::most() {
    look();
    // (The largest one's own peak, higher than it was at begin(): that much
    // more than what all of them used then.)
    if (const u64 h = main_ ? high(main_) : 0; h > main_high_ && h > main_was_) seen_ = std::max(seen_, all_was_ + (h - main_was_));
    return seen_;
}

}  // namespace blit
