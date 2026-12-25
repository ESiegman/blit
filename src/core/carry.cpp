#include "carry.hpp"

#include <algorithm>
#include <cerrno>
#include <utility>
#include <vector>

#include <dirent.h>
#include <sys/stat.h>

#include "fsio.hpp"
#include "remote.hpp"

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

}  // namespace blit
