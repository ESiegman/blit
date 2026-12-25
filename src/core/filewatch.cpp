#include "filewatch.hpp"

#include <algorithm>
#include <cerrno>
#include <ctime>
#include <dirent.h>
#include <sys/stat.h>
#include <utility>

#include "remote.hpp"
#include "vfs.hpp"  // (dir_of)

namespace blit {

namespace {

i64 wall_ns() {
    timespec ts{};
    clock_gettime(CLOCK_REALTIME, &ts);
    return static_cast<i64>(ts.tv_sec) * 1'000'000'000 + ts.tv_nsec;
}

// Whether a folder on another machine is no longer there, as its agent says
// it: nothing by its name, in a folder above it that can be listed (what a
// stat could not get to is not told apart from what is not there). False
// with *asked false when there was nobody to ask.
bool gone_there(Remote& r, const std::string& dir, bool* asked) {
    RemoteStat st;
    if (!(*asked = r.stat(dir, &st)) || st.kind == 2) return false;
    if (st.kind != 0) return true;  // (a file, now)
    if (dir.size() <= 1) return false;
    const std::string up = dir_of(dir);
    std::vector<RemoteEntry> in;
    if (!r.list(up, &in)) return gone_there(r, up, asked);
    return std::ranges::find(in, dir.substr(dir.rfind('/') + 1), &RemoteEntry::name) == in.end();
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

FileSnapshots::Read FileSnapshots::read(const std::string& dir, Entries* out) {
    if (is_remote(dir)) {
        std::map<std::string, Entries> one;
        if (!read_there(dir, false, {}, ~size_t{0} >> 1, &one) || one.empty()) {
            std::string there;
            const std::shared_ptr<Remote> r = remote_for(dir, &there);
            bool asked = false;
            if (r && gone_there(*r, there, &asked)) return kGone;
            return asked ? kShut : kMissed;
        }
        *out = std::move(one.begin()->second);
        return kRead;
    }
    DIR* d = ::opendir(dir.c_str());
    if (!d) return errno == ENOENT || errno == ENOTDIR ? kGone : errno == EACCES || errno == EPERM ? kShut : kMissed;
    while (const dirent* e = ::readdir(d)) {
        const std::string name = e->d_name;
        if (name == "." || name == "..") continue;
        struct stat st{};
        if (::lstat((dir + "/" + name).c_str(), &st) != 0) continue;
        (*out)[name] = {mtime_ns(st), static_cast<i64>(st.st_size), S_ISDIR(st.st_mode)};
    }
    ::closedir(d);
    return kRead;
}

// The root a folder is under, the nearest (null: none was seeded).
FileSnapshots::Root* FileSnapshots::root_of(const std::string& dir) {
    for (std::string at = dir; !at.empty() && !roots_.empty();) {
        if (const auto it = roots_.find(at); it != roots_.end()) return &it->second;
        const size_t slash = at.rfind('/');
        if (slash == std::string::npos) break;
        at.resize(slash);
    }
    return nullptr;
}

// A folder as it was seen now, its entries counted for its root.
void FileSnapshots::keep(const std::string& dir, Entries e) {
    Entries& was = dirs_[dir];
    if (Root* r = root_of(dir)) r->entries += e.size() - std::min(r->entries, was.size());
    was = std::move(e);
}

void FileSnapshots::seen_empty(const std::string& dir, const std::vector<std::string>& skip, size_t most) {
    roots_[dir] = {skip, most, 0};
    dirs_[dir].clear();
}

void FileSnapshots::seed(const std::string& root, const std::vector<std::string>& skip, size_t most, std::stop_token stop) {
    if (!since_) since_ = wall_ns();
    roots_[root] = {skip, most, 0};
    if (is_remote(root)) {  // (in one round trip, read there)
        std::map<std::string, Entries> got;
        if (read_there(root, true, skip, most, &got))
            for (auto& [d, e] : got) keep(d, std::move(e));
        return;
    }
    std::vector<std::string> todo{root};
    size_t seen = 0;
    while (!todo.empty() && seen < most && !stop.stop_requested()) {
        const std::string dir = std::move(todo.back());
        todo.pop_back();
        Entries e;
        if (read(dir, &e) != kRead) continue;
        seen += e.size();
        for (const auto& [name, st] : e)
            if (st.dir && name != ".git" && name != ".jj" && std::ranges::find(skip, name) == skip.end()) todo.push_back(dir + "/" + name);
        keep(dir, std::move(e));
    }
}

void FileSnapshots::gone(const std::string& dir, std::vector<FileChange>* out) {
    const auto it = dirs_.find(dir);
    if (it == dirs_.end()) return;
    const Entries was = std::move(it->second);
    dirs_.erase(it);
    if (Root* r = root_of(dir)) r->entries -= std::min(r->entries, was.size());
    for (const auto& [name, st] : was) {
        if (st.dir) gone(dir + "/" + name, out);
        if (!st.dir || tell_dirs_) out->push_back({dir + "/" + name, FileChange::kDeleted, st.dir});
    }
}

// A folder made: what is in it, made too; but not in one that seed would
// have passed by, for its name or for how much is seen already.
void FileSnapshots::look_into(const std::string& dir, std::vector<FileChange>* out, int depth) {
    const std::string name = dir.substr(dir.rfind('/') + 1);
    if (depth >= 32 || name == ".git" || name == ".jj") return;
    if (const Root* r = root_of(dir); r && (r->entries >= r->most || std::ranges::find(r->skip, name) != r->skip.end())) return;
    dirs_[dir];
    look_one(dir, out, depth + 1);
}

void FileSnapshots::look_one(const std::string& dir, std::vector<FileChange>* out, int depth) {
    Entries now;
    switch (read(dir, &now)) {
        case kRead: break;
        case kGone: return gone(dir, out);
        case kMissed: missed_.insert(dir); return;  // (as it was last seen, until it can be read)
        case kShut: return;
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
        return keep(dir, std::move(now));
    }
    const Entries was = std::exchange(it->second, now);  // (a folder made in it is counted with what it holds itself)
    if (Root* r = root_of(dir)) r->entries += now.size() - std::min(r->entries, was.size());
    for (const auto& [name, st] : now) {
        const auto w = was.find(name);
        const std::string path = dir + "/" + name;
        if (w == was.end()) {
            if (!st.dir || tell_dirs_) out->push_back({path, FileChange::kCreated, st.dir});
            if (st.dir) look_into(path, out, depth);
        } else if (w->second.dir != st.dir) {
            if (w->second.dir) gone(path, out);
            if (!w->second.dir || tell_dirs_) out->push_back({path, FileChange::kDeleted, w->second.dir});
            if (!st.dir || tell_dirs_) out->push_back({path, FileChange::kCreated, st.dir});
            if (st.dir) look_into(path, out, depth);
        } else if (!st.dir && (w->second.mtime != st.mtime || w->second.size != st.size)) {
            out->push_back({path, FileChange::kChanged});
        }
    }
    for (const auto& [name, st] : was)
        if (!now.contains(name)) {
            if (st.dir) gone(dir + "/" + name, out);
            if (!st.dir || tell_dirs_) out->push_back({dir + "/" + name, FileChange::kDeleted, st.dir});
        }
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
    std::set<std::string> sorted = std::exchange(missed_, {});  // (a folder before those in it: what was made in it is seen as made)
    sorted.insert(dirs.begin(), dirs.end());
    std::set<std::string> away;  // (machines that did not answer: not waited for again for each of their folders)
    for (const std::string& d : sorted) {
        std::string host, there;
        const bool remote = split_remote(d, &host, &there);
        if (remote && away.contains(host)) {
            missed_.insert(d);
            continue;
        }
        look_one(d, &out, 0);
        if (remote && missed_.contains(d)) away.insert(host);
    }
    std::erase_if(out, [](const FileChange& c) { return !c.dir && of_a_save(c.path); });
    return out;
}

}  // namespace blit
