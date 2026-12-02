#include "filewatch.hpp"

#include <algorithm>
#include <ctime>
#include <dirent.h>
#include <sys/stat.h>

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

bool FileSnapshots::read(const std::string& dir, Entries* out) {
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
    std::vector<std::string> todo{root};
    size_t seen = 0;
    while (!todo.empty() && seen < most && !stop.stop_requested()) {
        const std::string dir = std::move(todo.back());
        todo.pop_back();
        Entries e;
        if (!read(dir, &e)) continue;
        seen += e.size();
        for (const auto& [name, st] : e)
            if (st.dir && name != ".git" && std::ranges::find(skip, name) == skip.end()) todo.push_back(dir + "/" + name);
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
        else out->push_back({dir + "/" + name, FileChange::kDeleted});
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
            if (!st.dir) out->push_back({path, FileChange::kCreated});
            else if (depth < 32 && name != ".git") {  // (a folder made: what is in it, made)
                dirs_[path];
                look_one(path, out, depth + 1);
            }
        } else if (w->second.dir != st.dir) {
            if (w->second.dir) gone(path, out);
            else out->push_back({path, FileChange::kDeleted});
            if (!st.dir) out->push_back({path, FileChange::kCreated});
        } else if (!st.dir && (w->second.mtime != st.mtime || w->second.size != st.size)) {
            out->push_back({path, FileChange::kChanged});
        }
    }
    for (const auto& [name, st] : was)
        if (!now.contains(name)) {
            if (st.dir) gone(dir + "/" + name, out);
            else out->push_back({dir + "/" + name, FileChange::kDeleted});
        }
    was = std::move(now);  // (a std::map's entries stay put as others are added)
}

std::vector<std::string> FileSnapshots::under(const std::string& dir) const {
    std::vector<std::string> out;
    for (auto it = dirs_.lower_bound(dir); it != dirs_.end() && it->first.starts_with(dir); ++it)
        if (it->first.size() == dir.size() || it->first[dir.size()] == '/') out.push_back(it->first);
    return out;
}

std::vector<FileChange> FileSnapshots::look(const std::vector<std::string>& dirs) {
    if (!since_) since_ = wall_ns();
    std::vector<FileChange> out;
    std::vector<std::string> sorted = dirs;  // (a folder before those in it: what was made in it is seen as made)
    std::ranges::sort(sorted);
    for (const std::string& d : sorted) look_one(d, &out, 0);
    return out;
}

}  // namespace blit
