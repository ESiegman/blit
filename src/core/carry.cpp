#include "carry.hpp"

#include <algorithm>
#include <atomic>
#include <cerrno>
#include <cstdio>
#include <cstdlib>
#include <filesystem>
#include <utility>
#include <vector>

#include <dirent.h>
#include <fcntl.h>
#include <sys/stat.h>
#include <unistd.h>
#if defined(__APPLE__)
#include <copyfile.h>
#endif

#include "fsio.hpp"
#include "remote.hpp"
#include "strutil.hpp"
#include "vfs.hpp"

namespace blit {

namespace {

struct Item {
    std::string name;
    int kind = 0;  // 1 a file, 2 a folder, 0 left out (a link to a folder, or no file)
};

std::shared_ptr<Remote> reach(const std::string& path, std::string* there, std::string* why, std::stop_token stop) {
    std::shared_ptr<Remote> r;
    for (int waited = 0; !r && waited < 30000 && !stop.stop_requested(); waited += 200) r = remote_for(path, there, 200);
    if (!r) *why = remote_error(path);
    return r;
}

int kind_of(const struct stat& st) { return S_ISDIR(st.st_mode) ? 2 : S_ISREG(st.st_mode) ? 1 : 0; }

// What a folder holds; `real`: the folder's own path with no link in it (a
// remote one's), which is how a link to a folder there is told from a
// folder: the agent lists both as folders.
bool listed(const std::string& dir, std::vector<Item>* out, std::string* why, std::stop_token stop) {
    out->clear();
    if (!is_remote(dir)) {
        DIR* d = ::opendir(dir.c_str());
        if (!d) return *why = dir + ": " + errno_text(errno), false;
        errno = 0;
        while (const dirent* e = ::readdir(d)) {
            const std::string name = e->d_name;
            if (name == "." || name == "..") continue;
            struct stat link{}, st{};
            const std::string p = dir + "/" + name;
            Item it{name, 0};
            if (::lstat(p.c_str(), &link) == 0 && ::stat(p.c_str(), &st) == 0) it.kind = S_ISLNK(link.st_mode) && S_ISDIR(st.st_mode) ? 0 : kind_of(st);
            out->push_back(std::move(it));
            errno = 0;
        }
        const int err = errno;
        ::closedir(d);
        if (err) return *why = dir + ": " + errno_text(err), false;
        return true;
    }
    std::string there;
    const std::shared_ptr<Remote> r = reach(dir, &there, why, stop);
    if (!r) return false;
    std::vector<RemoteEntry> list;
    if (!r->list(there, &list)) return *why = dir + ": the folder could not be read", false;
    std::string real = r->realpath(there);
    if (!real.ends_with('/')) real += '/';
    for (RemoteEntry& e : list) {
        if (stop.stop_requested()) return *why = "stopped", false;
        Item it{std::move(e.name), 0};
        const std::string p = (there.ends_with('/') ? there : there + "/") + it.name;
        RemoteStat st;
        if (e.dir) it.kind = r->realpath(p) == real + it.name ? 2 : 0;
        else if (!r->stat(p, &st)) return *why = remote_error(dir), false;
        else it.kind = st.kind == 1 ? 1 : 0;
        out->push_back(std::move(it));
    }
    return true;
}

std::string above(const std::string& path) { return path.substr(0, std::max<size_t>(path.find_last_of('/'), 1)); }

}  // namespace

bool carry_there(const std::string& path, int* kind, std::string* why, std::stop_token stop) {
    *kind = 0;
    if (!is_remote(path)) {
        struct stat st{};
        if (::lstat(path.c_str(), &st) != 0) {
            if (errno == ENOENT || errno == ENOTDIR) return true;
            return *why = errno_text(errno), false;
        }
        *kind = ::stat(path.c_str(), &st) == 0 && S_ISDIR(st.st_mode) ? 2 : 1;
        return true;
    }
    std::string there;
    const std::shared_ptr<Remote> r = reach(path, &there, why, stop);
    if (!r) return false;
    RemoteStat st;
    if (!r->stat(there, &st)) return *why = remote_error(path), false;
    *kind = st.kind == 0 ? 0 : st.kind == 2 ? 2 : 1;
    return true;
}

std::string carry_numbered(std::string_view name, int n, bool folder) {
    const std::string number = " (" + std::to_string(n) + ")";
    size_t dot = folder ? std::string_view::npos : name.rfind('.');
    if (dot == 0 || dot == std::string_view::npos) return std::string(name) + number;
    if (name.substr(0, dot).ends_with(".tar") && dot > 4) dot -= 4;
    return std::string(name.substr(0, dot)) + number + std::string(name.substr(dot));
}

std::string carry_unnumbered(std::string_view name, bool folder) {
    size_t dot = folder ? std::string_view::npos : name.rfind('.');
    if (dot == 0 || dot == std::string_view::npos) dot = name.size();
    else if (name.substr(0, dot).ends_with(".tar") && dot > 4) dot -= 4;
    const std::string_view stem = name.substr(0, dot);
    const size_t open = stem.rfind(" (");
    if (open == 0 || open == std::string_view::npos || !stem.ends_with(')')) return {};
    const std::string_view number = stem.substr(open + 2, stem.size() - open - 3);
    if (number.empty() || number.size() > 3 || number.find_first_not_of("0123456789") != std::string_view::npos) return {};
    return std::string(stem.substr(0, open)) + std::string(name.substr(dot));
}

std::string carry_free(const std::string& dir, const std::string& name, bool folder, std::string* why, std::stop_token stop) {
    for (int n = 2; n < 1000; ++n) {
        const std::string free = carry_numbered(name, n, folder);
        int kind = 0;
        if (!carry_there(dir + "/" + free, &kind, why, stop)) return {};
        if (!kind) return free;
    }
    return *why = "no free name beside it", std::string();
}

bool carry(const std::string& from, const std::string& to, Carried* done, std::string* why, std::stop_token stop) {
    *done = {};
    int kind = 0;
    if (!carry_there(from, &kind, why, stop)) return false;
    if (kind == 0) return *why = "there is no such file", false;
    if (kind == 1) {
        if (!fs_mkdirs(above(to), why) || !fs_copy(from, to, why, stop)) return false;  // (a part at a time)
        done->files = 1;
        return true;
    }
    std::vector<std::pair<std::string, std::string>> todo = {{from, to}};
    std::vector<Item> items;
    while (!todo.empty()) {
        const auto [src, dst] = std::move(todo.back());
        todo.pop_back();
        if (stop.stop_requested()) return *why = "stopped", false;
        if (!listed(src, &items, why, stop) || !fs_mkdirs(dst, why)) return false;
        for (const Item& it : items) {
            if (stop.stop_requested()) return *why = "stopped", false;
            if (it.kind == 2) todo.emplace_back(src + "/" + it.name, dst + "/" + it.name);
            else if (it.kind == 0) ++done->left_out;
            else if (!fs_copy(src + "/" + it.name, dst + "/" + it.name, why, stop)) return *why = it.name + ": " + *why, false;
            else ++done->files;
        }
    }
    return true;
}

// ---------------------------------------------------------------- on this machine

namespace {

// One thing copied: where it is under what is copied ("" itself), and as it
// was then, to tell whether it has been changed since.
struct Was {
    std::string rel;
    struct stat st{};
};

std::string name_at(const std::string& path) { return std::string(path_base(path)); }

std::string under(const std::string& top, const std::string& rel) { return rel.empty() ? top : top + "/" + rel; }

bool names_in(const std::string& dir, std::vector<std::string>* out, std::string* why) {
    out->clear();
    DIR* d = ::opendir(dir.c_str());
    if (!d) return *why = name_at(dir) + ": " + errno_text(errno), false;
    errno = 0;
    while (const dirent* e = ::readdir(d)) {
        if (const std::string_view name = e->d_name; name != "." && name != "..") out->emplace_back(name);
        errno = 0;
    }
    const int err = errno;
    ::closedir(d);
    return err ? (*why = name_at(dir) + ": " + errno_text(err), false) : true;
}

// Its rights and its time (on a Mac what else it is marked with) as the
// original's. Not all file systems keep them: what cannot be is left.
void marks_as(const std::string& from, const std::string& to, const struct stat& st) {
    const bool link = S_ISLNK(st.st_mode);
#if defined(__APPLE__)
    (void)::copyfile(from.c_str(), to.c_str(), nullptr, COPYFILE_METADATA | COPYFILE_NOFOLLOW);
    const timespec times[2] = {st.st_atimespec, st.st_mtimespec};
#else
    (void)from;
    const timespec times[2] = {st.st_atim, st.st_mtim};
#endif
    if (!link) (void)::chmod(to.c_str(), st.st_mode & 0777);
    (void)::utimensat(AT_FDCWD, to.c_str(), times, AT_SYMLINK_NOFOLLOW);
}

// All of `from` put together at `to`, and what it was made of (*was, each
// folder before what is in it).
bool put_together(const std::string& from, const std::string& to, std::vector<Was>* was, size_t* left_out, std::string* why, const std::stop_token& stop) {
    std::vector<std::string> todo = {""}, names;
    while (!todo.empty()) {
        if (stop.stop_requested()) return *why = "stopped", false;
        Was w{std::move(todo.back()), {}};
        todo.pop_back();
        const std::string src = under(from, w.rel), dst = under(to, w.rel);
        auto fail = [&](const std::string& reason) { return *why = name_at(src) + ": " + reason, false; };
        if (::lstat(src.c_str(), &w.st) != 0) return fail(errno_text(errno));
        if (S_ISDIR(w.st.st_mode)) {
            if (::mkdir(dst.c_str(), 0700) != 0) return fail(errno_text(errno));  // (its own rights once it is full)
            if (!names_in(src, &names, why)) return false;
            for (const std::string& n : names) todo.push_back(w.rel.empty() ? n : w.rel + "/" + n);
        } else if (S_ISLNK(w.st.st_mode)) {
            std::error_code ec;
            std::filesystem::copy_symlink(src, dst, ec);
            if (ec) return fail(ec.message());
            marks_as(src, dst, w.st);
        } else if (S_ISREG(w.st.st_mode)) {
            if (std::string bad; !fs_copy(src, dst, &bad, stop)) return stop.stop_requested() ? (*why = "stopped", false) : fail(bad);
            marks_as(src, dst, w.st);
        } else {
            if (!left_out) return fail("a pipe, a socket or a device is not copied");
            ++*left_out;
            continue;
        }
        was->push_back(std::move(w));
    }
    for (auto w = was->rbegin(); w != was->rend(); ++w)  // (what is in a folder changes its time: the innermost first)
        if (S_ISDIR(w->st.st_mode)) marks_as(under(from, w->rel), under(to, w->rel), w->st);
    return true;
}

// (A folder's rights may keep what is in it from being deleted: a copy of a read-only one.)
void take_away(const std::string& path) {
    std::error_code ec;
    std::vector<std::string> dirs = {path}, names;
    for (size_t i = 0; i < dirs.size(); ++i) {
        struct stat st{};
        if (::lstat(dirs[i].c_str(), &st) != 0 || !S_ISDIR(st.st_mode)) continue;
        (void)::chmod(dirs[i].c_str(), 0700);
        std::string why;
        if (const std::string at = dirs[i]; names_in(at, &names, &why))
            for (const std::string& n : names) dirs.push_back(at + "/" + n);
    }
    std::filesystem::remove_all(path, ec);
}

bool copied(const std::string& from, const std::string& to, std::vector<Was>* was, size_t* left_out, std::string* why, const std::stop_token& stop) {
    struct stat st{};
    if (path_within(to, from)) return *why = "\"" + name_at(from) + "\" cannot go inside itself", false;
    if (::lstat(to.c_str(), &st) == 0) return *why = "\"" + name_at(to) + "\" is already there", false;
    static std::atomic<u32> made{0};
    const std::string aside = path_join(above(to), ".blit-copying-" + std::to_string(::getpid()) + "-" + std::to_string(++made) + ".blit-tmp");  // (a name the folder watch and the file tree pass over)
    bool ok = put_together(from, aside, was, left_out, why, stop);
    if (ok && ::lstat(to.c_str(), &st) == 0) ok = false, *why = "\"" + name_at(to) + "\" is already there";  // (made meanwhile)
    if (ok && std::rename(aside.c_str(), to.c_str()) != 0) ok = false, *why = errno_text(errno);
    if (!ok) take_away(aside);
    return ok;
}

// As it was when it was copied? (A folder: what is in it says so, when it is not empty at the end.)
bool as_it_was(const std::string& path, const struct stat& was) {
    struct stat st{};
    if (::lstat(path.c_str(), &st) != 0) return false;
    if (S_ISDIR(was.st_mode)) return S_ISDIR(st.st_mode);
    return st.st_ino == was.st_ino && st.st_dev == was.st_dev && st.st_size == was.st_size && mtime_ns(st) == mtime_ns(was);
}

}  // namespace

bool copy_here(const std::string& from, const std::string& to, size_t* left_out, std::string* why, std::stop_token stop) {
    std::vector<Was> was;
    if (left_out) *left_out = 0;
    return copied(from, to, &was, left_out, why, stop);
}

bool rename_here(const std::string& from, const std::string& to, bool* far, std::string* why) {
    *far = false;
#if BLIT_DEV
    // (The tests: a folder that is as if on a disk of its own.)
    if (const char* disk = std::getenv("BLIT_FAR_FOLDER"); disk && *disk && path_within(from, disk) != path_within(to, disk)) return *far = true, *why = errno_text(EXDEV), false;
#endif
    if (std::rename(from.c_str(), to.c_str()) == 0) return true;
    *far = errno == EXDEV;
    return *why = errno_text(errno), false;
}

bool move_across(const std::string& from, const std::string& to, std::string* why, std::stop_token stop) {
    if (::access(above(from).c_str(), W_OK) != 0) return *why = name_at(from) + ": " + errno_text(errno), false;  // (it could not be deleted after)
    std::vector<Was> was;
    if (!copied(from, to, &was, nullptr, why, stop)) return false;
    for (const Was& w : was) {  // (all of it looked at before any is deleted)
        const std::string path = under(from, w.rel);
        std::string no;
        if (!as_it_was(path, w.st)) no = "changed while it was copied";
        else if (S_ISDIR(w.st.st_mode) && ::access(path.c_str(), W_OK | X_OK) != 0) no = errno_text(errno);
        if (no.empty()) continue;
        take_away(to);
        return *why = name_at(path) + ": " + no, false;
    }
    std::string kept;
    for (auto w = was.rbegin(); w != was.rend(); ++w) {
        const std::string path = under(from, w->rel);
        std::string no;
        if (!as_it_was(path, w->st)) no = "changed since";
        else if ((S_ISDIR(w->st.st_mode) ? ::rmdir(path.c_str()) : ::unlink(path.c_str())) != 0) no = errno_text(errno);
        if (!no.empty() && kept.empty()) kept = name_at(path) + ": " + no;
    }
    if (kept.empty()) return true;
    return *why = "copied to " + to + ", but not all of the original could be deleted (" + kept + ")", false;
}

}  // namespace blit
