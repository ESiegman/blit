#include "filewatch.hpp"

#include <algorithm>
#include <ctime>
#include <dirent.h>
#include <sys/stat.h>

#include "remote.hpp"

namespace blit {

namespace {

i64 mtime_of(const struct stat& st) {
#if defined(__APPLE__)
    return static_cast<i64>(st.st_mtimespec.tv_sec) * 1'000'000'000 + st.st_mtimespec.tv_nsec;
#else
    return static_cast<i64>(st.st_mtim.tv_sec) * 1'000'000'000 + st.st_mtim.tv_nsec;
#endif
}

i64 wall_ns() {
    timespec ts{};
    clock_gettime(CLOCK_REALTIME, &ts);
    return static_cast<i64>(ts.tv_sec) * 1'000'000'000 + ts.tv_nsec;
}

}  // namespace

// Another machine's folders, through its agent (kSnapshot: the folder's
// entries with their times and sizes in one round trip; with deep, every
// folder under it in that one too).
bool FileSnapshots::read_there(const std::string& dir, bool deep, const std::vector<std::string>& skip, size_t most, std::map<std::string, Entries>* out) {
#if defined(BLIT_NO_REMOTE) || defined(_WIN32)
    (void)dir, (void)deep, (void)skip, (void)most, (void)out;
    return false;
#else
    std::string there;
    const std::shared_ptr<Remote> r = remote_for(dir, &there, kRemoteWaitMs);
    std::vector<std::pair<std::string, std::vector<Remote::Stamped>>> folders;
    if (!r || !r->snapshot(there, deep, static_cast<u32>(std::min<size_t>(most, 0xFFFFFFFFu)), skip, &folders)) return false;
    const std::string prefix = dir.substr(0, dir.size() - there.size());  // ("ssh://host")
    for (auto& [d, entries] : folders) {
        Entries& e = (*out)[prefix + d];
        for (const Remote::Stamped& s : entries) e[s.name] = {s.modified_ns, s.size, s.dir};
    }
    return !folders.empty();
#endif
}

bool FileSnapshots::read(const std::string& dir, Entries* out) {
    if (is_remote(dir)) {
        std::map<std::string, Entries> one;
        if (!read_there(dir, false, {}, ~size_t{0} >> 1, &one) || one.empty()) return false;
        *out = std::move(one.begin()->second);
        return true;
    }
    DIR* d = ::opendir(dir.c_str());
    if (!d) return false;
    while (const dirent* e = ::readdir(d)) {
        const std::string name = e->d_name;
        if (name == "." || name == "..") continue;
        struct stat st{};
        if (::lstat((dir + "/" + name).c_str(), &st) != 0) continue;
        (*out)[name] = {mtime_of(st), static_cast<i64>(st.st_size), S_ISDIR(st.st_mode)};
    }
    ::closedir(d);
    return true;
}

void FileSnapshots::seed(const std::string& root, const std::vector<std::string>& skip, size_t most, std::stop_token stop) {
    if (!since_) since_ = wall_ns();
    if (is_remote(root)) {  // (in one round trip, read there)
        std::map<std::string, Entries> got;
        if (read_there(root, true, skip, most, &got))
            for (auto& [d, e] : got) dirs_[d] = std::move(e);
        return;
    }
    std::vector<std::string> todo{root};
    size_t seen = 0;
    while (!todo.empty() && seen < most && !stop.stop_requested()) {
        const std::string dir = std::move(todo.back());
        todo.pop_back();
        Entries e;
        if (!read(dir, &e)) continue;
        seen += e.size();
        for (const auto& [name, st] : e)
            if (st.dir && name != ".git" && name != ".jj" && std::ranges::find(skip, name) == skip.end()) todo.push_back(dir + "/" + name);
        dirs_[dir] = std::move(e);
    }
}

void FileSnapshots::gone(const std::string& dir, std::vector<FileChange>* out) {
    const auto it = dirs_.find(dir);
    if (it == dirs_.end()) return;
    const Entries was = std::move(it->second);
    dirs_.erase(it);
    for (const auto& [name, st] : was) {
        if (st.dir) gone(dir + "/" + name, out);
        if (!st.dir || tell_dirs_) out->push_back({dir + "/" + name, FileChange::kDeleted, st.dir});
    }
}

void FileSnapshots::look_one(const std::string& dir, std::vector<FileChange>* out, int depth) {
    Entries now;
    if (!read(dir, &now)) {
        gone(dir, out);
        return;
    }
    const auto it = dirs_.find(dir);
    if (it == dirs_.end()) {
        // Not seen before: made since its folder was seen (its files made),
        // else what is newer than the snapshots (changed, as far as is known).
        const size_t slash = dir.rfind('/');
        const auto up = slash == std::string::npos ? dirs_.end() : dirs_.find(dir.substr(0, slash));
        const bool made = up != dirs_.end() && !up->second.contains(dir.substr(slash + 1));
        for (const auto& [name, st] : now)
            if (!st.dir && (made || st.mtime >= since_)) out->push_back({dir + "/" + name, made ? FileChange::kCreated : FileChange::kChanged});
        dirs_[dir] = std::move(now);
        return;
    }
    Entries& was = it->second;
    for (const auto& [name, st] : now) {
        const auto w = was.find(name);
        const std::string path = dir + "/" + name;
        if (w == was.end()) {
            if (!st.dir || tell_dirs_) out->push_back({path, FileChange::kCreated, st.dir});
            if (st.dir && depth < 32 && name != ".git" && name != ".jj") {  // (a folder made: what is in it, made)
                dirs_[path];
                look_one(path, out, depth + 1);
            }
        } else if (w->second.dir != st.dir) {
            if (w->second.dir) gone(path, out);
            if (!w->second.dir || tell_dirs_) out->push_back({path, FileChange::kDeleted, w->second.dir});
            if (!st.dir || tell_dirs_) out->push_back({path, FileChange::kCreated, st.dir});
        } else if (!st.dir && (w->second.mtime != st.mtime || w->second.size != st.size)) {
            out->push_back({path, FileChange::kChanged});
        }
    }
    for (const auto& [name, st] : was)
        if (!now.contains(name)) {
            if (st.dir) gone(dir + "/" + name, out);
            if (!st.dir || tell_dirs_) out->push_back({dir + "/" + name, FileChange::kDeleted, st.dir});
        }
    was = std::move(now);  // (a std::map's entries stay put as others are added)
}

std::vector<std::string> FileSnapshots::under(const std::string& dir) const {
    std::vector<std::string> out;
    for (auto it = dirs_.lower_bound(dir); it != dirs_.end() && it->first.starts_with(dir); ++it)
        if (it->first.size() == dir.size() || it->first[dir.size()] == '/') out.push_back(it->first);
    return out;
}

// The name of a save's new file: safewrite.cpp's .NAME.blit-XXXXXX, or NAME.blit-tmp.
static bool of_a_save(std::string_view path) {
    if (path.ends_with(".blit-tmp")) return true;
    constexpr std::string_view kMark = ".blit-";
    constexpr size_t kTail = 6;
    const std::string_view name = path.substr(path.rfind('/') + 1);  // (no '/': all of it)
    return name.starts_with('.') && name.size() > 1 + kMark.size() + kTail && name.substr(name.size() - kTail - kMark.size(), kMark.size()) == kMark;
}

std::vector<FileChange> FileSnapshots::look(const std::vector<std::string>& dirs) {
    if (!since_) since_ = wall_ns();
    std::vector<FileChange> out;
    std::vector<std::string> sorted = dirs;  // (a folder before those in it: what was made in it is seen as made)
    std::ranges::sort(sorted);
    for (const std::string& d : sorted) look_one(d, &out, 0);
    std::erase_if(out, [](const FileChange& c) { return !c.dir && of_a_save(c.path); });
    return out;
}

}  // namespace blit
