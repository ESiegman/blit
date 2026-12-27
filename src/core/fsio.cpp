#include "fsio.hpp"


#include <dirent.h>
#include <fcntl.h>
#include <signal.h>
#include <sys/stat.h>
#include <unistd.h>

#include <algorithm>
#include <atomic>
#include <cctype>
#include <cerrno>
#include <cstdio>
#include <cstdlib>
#include <cstring>
#include <ctime>
#include <filesystem>
#include <memory>
#include <mutex>

#include "buildscan.hpp"
#include "fnv.hpp"
#include "process.hpp"
#include "remote.hpp"
#include "shell.hpp"
#include "strutil.hpp"
#include "treehost.hpp"
#include "safewrite.hpp"
#include "vfs.hpp"

extern char** environ;

namespace blit {

std::string parent_of(const std::string& path) {
    std::string host, there;
    if (split_remote(path, &host, &there)) return there.size() > 1 ? remote_path(host, parent_of(there)) : std::string();  // (another machine's: its parent there)
    return dir_of(path);
}

std::string path_there(const std::string& path) {
    std::string host, there;
    return split_remote(path, &host, &there) ? there : path;
}

void fs_forget(const std::string& path) {
    std::string out;
    if (is_remote(path)) (void)fs_run(parent_of(path), "rm -f " + sh_word(path_there(path)), &out);
    else ::unlink(path.c_str());
}

void fs_forget_made(const std::string& path) {
    const std::string part = path.ends_with(".npy") ? path.substr(0, path.size() - 4) + "-part.npy" : std::string();
    if (is_remote(path)) {
        std::string out;
        (void)fs_run(parent_of(path), "rm -f " + sh_word(path_there(path)) + (part.empty() ? std::string() : " " + sh_word(path_there(part))), &out);
        return;
    }
    fs_forget(path);
    if (!part.empty()) fs_forget(part);
}

std::string_view path_inside(std::string_view path, std::string_view folder) {
    while (folder.ends_with('/')) folder.remove_suffix(1);
    return path.size() > folder.size() && path.starts_with(folder) && path[folder.size()] == '/' ? path.substr(folder.size()) : path;
}

namespace {

// A whole path without its "." and ".." and doubled slashes, so that a file
// has one name however it was typed. ".." after a link goes up from where
// the link leads, as the system has it: that link is followed here (`here`:
// a path on this machine), or, on another machine, the ".." stays. What a
// path ends in is not followed.
std::string tidy_path(const std::string& path, bool here) {
    const std::string closed = path + "/";
    if (!closed.contains("/./") && !closed.contains("/../") && !path.contains("//")) return path;
    std::string out;
    bool kept = false;  // (a ".." that stays: those after it do too)
    for (size_t at = 0; at < path.size();) {
        const size_t end = std::min(path.find('/', at), path.size());
        const std::string part = path.substr(at, end - at);
        at = end + 1;
        if (part.empty() || part == ".") continue;
        if (part != "..") {
            out += "/" + part;
            continue;
        }
        if (!here || kept) {
            kept = true;
            out += "/..";
            continue;
        }
        if (struct stat st{}; ::lstat(out.c_str(), &st) == 0 && S_ISLNK(st.st_mode)) {
            char* real = ::realpath(out.c_str(), nullptr);
            if (!real) {  // (a link to nothing: left as it was typed)
                kept = true;
                out += "/..";
                continue;
            }
            out = real;
            std::free(real);
        }
        out.resize(out.empty() ? 0 : out.find_last_of('/'));
    }
    if (out.empty()) return "/";
    return path.ends_with('/') ? out + "/" : out;
}

}  // namespace

std::string full_path(const std::string& path) {
    if (path.empty()) return {};
    if (tree_address(path)) return tree_address_whole(path);
    if (path[0] == '/') return tidy_path(path, true);
    if (std::string host, there; split_remote(path, &host, &there)) {
        const std::string tidied = there.starts_with('/') ? tidy_path(there, false) : there;
        return tidied == there || !path.ends_with(there) ? path : path.substr(0, path.size() - there.size()) + tidied;
    }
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
    return tidy_path(cwd + path, true);
}

std::string plain_path(const std::string& path) {
    const std::string slashed = "/" + path + "/";
    const bool up = slashed.find("/../") != std::string::npos;
    if (tree_address(path)) return path;
    if (std::string host, there; is_remote(path)) {
        if (!split_remote(path, &host, &there) || !path.ends_with(there)) return path;
        if (up && (host.ends_with('~') || there.starts_with("/~"))) {  // (above the home folder: only that machine knows)
            int depth = host.ends_with('~') ? 0 : -1;
            for (size_t at = 1, end = 0; at <= there.size(); at = end + 1) {
                end = std::min(there.find('/', at), there.size());
                const std::string_view name = std::string_view(there).substr(at, end - at);
                if (name == "..") --depth;
                else if (!name.empty() && name != ".") ++depth;
                if (depth < 0) return path;
            }
        }
        return path.substr(0, path.size() - there.size()) + tidy_path(there);
    }
    if (path.empty() || (!up && slashed.find("/./") == std::string::npos && slashed.find("//", 1) >= slashed.size() - 2)) return path;
    std::string tidy = tidy_path(path);
    if (!up) return tidy;
    tidy = tidy_path(full_path(path));
    // (The folder a name after ".." is in, as the disk has it.)
    const size_t leaf = path.find_last_of('/') + 1;
    const std::string name = path.substr(leaf);
    if (name.empty() || name == "." || name == "..") {
        std::error_code e, e2;
        const std::filesystem::path real = std::filesystem::canonical(path, e), said = std::filesystem::canonical(tidy, e2);
        return !e && (e2 || real != said) ? real.string() : tidy;
    }
    std::error_code e, e2;
    const std::filesystem::path real = std::filesystem::canonical(path.substr(0, leaf), e), said = std::filesystem::canonical(dir_of(tidy), e2);
    return !e && (e2 || real != said) ? (real / name).string() : tidy;
}

bool is_same_file(const std::string& a, const std::string& b) {
    const std::string x = full_path(a), y = full_path(b);
    if (x == y) return true;
    if (is_remote(x) || is_remote(y)) return false;
    struct stat s, t;
    return ::stat(x.c_str(), &s) == 0 && ::stat(y.c_str(), &t) == 0 && s.st_dev == t.st_dev && s.st_ino == t.st_ino;
}

std::vector<FsEntry> fs_list(const std::string& dir, FsLinks links, std::string* why) {
    std::vector<FsEntry> out;
    if (is_remote(dir)) {
        std::string there;
        std::vector<RemoteEntry> list;
        if (const std::shared_ptr<Remote> r = remote_for(dir, &there); r && r->list(there, &list)) {
            for (RemoteEntry& e : list) out.push_back({std::move(e.name), e.dir});
        } else if (why) {
            why->clear();
            const int kind = fs_kind(dir, why);
            if (why->empty()) *why = kind == 0 ? "there is no such folder" : kind == 2 ? "the folder could not be read" : "it is not a folder";
        }
    } else if (DIR* d = ::opendir(dir.c_str())) {
        while (const dirent* e = ::readdir(d)) {
            const char* name = e->d_name;
            if (name[0] == '.' && (name[1] == 0 || (name[1] == '.' && name[2] == 0))) continue;
            bool is_dir = e->d_type == DT_DIR;
            if (e->d_type == DT_UNKNOWN || e->d_type == DT_LNK) {
                const int kind = fs_kind(dir + "/" + name);
                if (kind == 0 && links == FsLinks::kWorking) continue;
                is_dir = kind == 2;
            }
            out.push_back({name, is_dir});
        }
        ::closedir(d);
    } else if (why) {
        *why = errno == ENOENT ? "there is no such folder" : errno == ENOTDIR ? "it is not a folder" : errno_text(errno);
    }
    std::sort(out.begin(), out.end(), [](const FsEntry& a, const FsEntry& b) { return a.name < b.name; });
    return out;
}

bool fs_same_but_case(const std::string& from, const std::string& to) {
    const size_t a = from.rfind('/'), b = to.rfind('/');
    if (from == to || a == std::string::npos || a != b || from.compare(0, a, to, 0, b) != 0) return false;
    const std::string was = from.substr(a + 1), now = to.substr(b + 1);
    struct stat sa {}, sb {};
    const bool one = !is_remote(from) && ::lstat(from.c_str(), &sa) == 0 && ::lstat(to.c_str(), &sb) == 0 && sa.st_dev == sb.st_dev && sa.st_ino == sb.st_ino;
    const bool alike = std::ranges::equal(was, now, [](unsigned char x, unsigned char y) { return std::tolower(x) == std::tolower(y); });
    if (is_remote(from) ? !alike : !one) return false;
    bool has_was = false;
    for (const FsEntry& e : fs_list(from.substr(0, std::max<size_t>(a, 1)))) {
        if (e.name == now) return false;  // (both listed: two files, or two links to one)
        has_was |= e.name == was;
    }
    return has_was;
}

void fs_drop_old(const std::string& dir, i64 seconds) {
    if (is_remote(dir)) return;
    const std::time_t now = std::time(nullptr);
    for (const FsEntry& e : fs_list(dir)) {
        struct stat st{};
        const std::string f = dir + "/" + e.name;
        if (!e.dir && ::lstat(f.c_str(), &st) == 0 && now - st.st_mtime > seconds) ::unlink(f.c_str());
    }
}

int fs_kind(const std::string& path, std::string* why) {
    if (is_remote(path)) {
        std::string there;
        RemoteStat rs;
        const std::shared_ptr<Remote> r = remote_for(path, &there);
        if (!r || !r->stat(there, &rs)) {
            if (why) *why = remote_error(path);
            return 0;
        }
        return rs.kind == 2 ? 2 : rs.kind == 0 ? 0 : 1;
    }
    struct stat st;
    if (::stat(path.c_str(), &st) != 0) {
        if (why && errno != ENOENT && errno != ENOTDIR) *why = errno_text(errno);
        return 0;
    }
    return S_ISDIR(st.st_mode) ? 2 : 1;
}

bool fs_missing(const std::string& path) {
    if (is_remote(path)) {
        std::string there;
        RemoteStat rs;
        const std::shared_ptr<Remote> r = remote_for(path, &there);
        return r && r->stat(there, &rs) && rs.kind == 0;
    }
    struct stat st;
    return ::stat(path.c_str(), &st) != 0 && (errno == ENOENT || errno == ENOTDIR);
}

namespace {

// Hidden folders that no build writes its program into: a repository's, a
// tool's own cache or installation, Vivado's work in progress, blit's.
// (Every other one is looked in by built_under: PlatformIO's .pio, .build.)
constexpr std::string_view kNotBuilt[] = {".git",    ".hg",     ".svn",    ".jj",     ".blit",       ".cache", ".ccache", ".venv",       ".tox",
                                          ".direnv", ".cargo", ".conan", ".conan2", ".platformio", ".gradle", ".embuild", ".espressif", ".Xil", "node_modules"};

// files_under and built_under on another machine: one `find` there, in place
// of a question a folder (false: it could not be run). The folders are
// followed as the walk here follows them, links too. `built`: built_under's
// folders, the newest file first. `regex`: only files with a line it matches.
bool files_there(const std::string& dir, std::span<const std::string_view> ends, int depth, size_t most, bool built, const std::string& regex, std::vector<std::string>* out) {
    std::string there, names;
    const std::shared_ptr<Remote> r = remote_for(dir, &there);
    if (!r) return false;
    for (const std::string_view end : ends) {
        std::string pattern = "*";
        for (const char c : end) {
            if (c == '*' || c == '?' || c == '[' || c == '\\') pattern += '\\';
            pattern += c;
        }
        names += (names.empty() ? "" : " -o ") + std::string("-name ") + sh_quote(pattern);
    }
    std::string left_out = "-name '.?*' -o -name node_modules";
    if (built) {
        left_out.clear();
        for (const std::string_view n : kNotBuilt) left_out += (left_out.empty() ? "-name " : " -o -name ") + std::string(n);
    }
    // (The last line says that it got to its end: find's own answer is 1 for any folder it may not read.)
    constexpr std::string_view kEnd = "/@@end";
    const std::string find = "find -L . -maxdepth " + std::to_string(depth + 1) + " \\( " + left_out + " \\) -prune -o ! -type d \\( " + names + " \\) " + (built ? std::string("-exec ls -dtL {} +") : regex.empty() ? std::string("-print") : "-exec grep -lE -e " + sh_quote(regex) + " {} +") + " 2>/dev/null; echo " + std::string(kEnd);
    RemoteProc p;
    p.errors = false;
    std::string err, said;
    if (!r->spawn({"/bin/sh", "-c", find}, there, {}, &p, &err)) return false;
    ::close(p.in);
    process_read_all(p.out, &said, process_now_ms() + 30'000);
    ::close(p.out);
    const bool whole = said.ends_with(std::string(kEnd) + "\n");
    r->end(p.id, 0, whole ? 1000 : 0);
    if (!whole) {  // (stopped at the limit: what it found by then)
        said.resize(said.rfind('\n') + 1);
        if (said.empty()) return false;
    }
    std::vector<std::string> found;
    for (size_t at = 0; at < said.size();) {
        const size_t end = said.find('\n', at);
        if (const std::string_view line = std::string_view(said).substr(at, end - at); line.starts_with("./")) found.emplace_back(line.substr(2));
        at = end + 1;
    }
    // (By folder and then by name, as the walk has them: a '/' before any letter.)
    if (!built) std::ranges::sort(found, [](const std::string& a, const std::string& b) {
        return std::ranges::lexicographical_compare(a, b, {}, [](char c) { return c == '/' ? 0 : static_cast<unsigned char>(c); }, [](char c) { return c == '/' ? 0 : static_cast<unsigned char>(c); });
    });
    if (found.size() > most) found.resize(most);
    for (std::string& f : found) out->push_back(dir + "/" + f);
    return true;
}

}  // namespace

std::vector<std::string> files_under(const std::string& dir, std::initializer_list<std::string_view> ends, int depth, size_t most) {
    std::vector<std::string> out;
    if (is_remote(dir) && files_there(dir, {ends.begin(), ends.size()}, depth, most, false, {}, &out)) return out;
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

std::vector<std::string> built_under(const std::string& dir, const std::vector<std::string>& ends, int depth, size_t most) {
    std::vector<std::string> out;
    if (dir.empty()) return out;
    if (is_remote(dir)) {
        const std::vector<std::string_view> names(ends.begin(), ends.end());
        (void)files_there(dir, names, depth, most, true, {}, &out);
        return out;
    }
    std::vector<std::pair<i64, std::string>> all;
    size_t seen = 0;
    auto walk = [&](auto& self, const std::string& at, int left) -> void {
        for (const FsEntry& e : fs_list(at)) {
            if (++seen > 200'000) return;
            if (std::ranges::find(kNotBuilt, e.name) != std::end(kNotBuilt)) continue;
            std::string p = at + "/" + e.name;
            if (e.dir) {
                if (left > 0) self(self, p, left - 1);
            } else if (std::ranges::any_of(ends, [&](const std::string& end) { return e.name.ends_with(end); })) {
                const i64 when = file_stamp(p);
                all.emplace_back(when, std::move(p));
            }
        }
    };
    walk(walk, dir, depth);
    std::ranges::stable_sort(all, std::ranges::greater{}, &std::pair<i64, std::string>::first);
    if (all.size() > most) all.resize(most);
    for (auto& [when, p] : all) out.push_back(std::move(p));
    return out;
}

std::vector<std::string> files_under_with(const std::string& dir, std::initializer_list<std::string_view> ends, int depth, size_t most, const std::string& regex) {
    std::vector<std::string> out;
    if (is_remote(dir) && files_there(dir, {ends.begin(), ends.size()}, depth, most, false, regex, &out)) return out;
    return files_under(dir, ends, depth, most);
}

bool fs_read(const std::string& path, std::string* text, u64 most) {
    text->clear();
    if (is_remote(path)) {
        std::string there;
        const std::shared_ptr<Remote> r = remote_for(path, &there);
        return r && r->read(there, most, text) == 0;
    }
    // (A file alone: a serial port or a named pipe waits for the other end for
    // as long as it says nothing, the window with it, and a port opened may
    // reset its board. A task's command that names one, as an upload's "-p
    // /dev/cu.usbmodem1", had blit look in it for the names of its variants.)
    struct stat st{};
    if (::stat(path.c_str(), &st) != 0 || (!S_ISREG(st.st_mode) && path != "/dev/null")) return false;
    FILE* f = std::fopen(path.c_str(), "rb");
    if (!f) return false;
    char buf[65536];
    for (size_t k; text->size() < most && (k = std::fread(buf, 1, sizeof buf, f)) > 0;) text->append(buf, k);
    const bool failed = std::ferror(f);  // (a part of it is not the file)
    std::fclose(f);
    if (failed) return text->clear(), false;
    if (text->size() > most) text->resize(most);
    return true;
}

bool fs_read_whole(const std::string& path, std::string* bytes, std::string* why, u64 most, std::stop_token stop, i64* modified) {
    if (is_remote(path)) return fs_read_range(path, 0, ~0ull, most, bytes, why, stop, {}, modified);
    i64 here = 0;
    switch (read_whole(path, most, bytes, &here)) {
        case kReadOk: return true;
        case kReadNone: return *why = "there is no such file", false;
        case kReadTooBig: return *why = "the file is too big (over " + std::to_string(most >> 20) + " MB)", false;
        default: return *why = "the file could not be read", false;
    }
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
    u64 size = 0;
    i64 here = 0;
    switch (read_part(path, offset, length, bytes, &size, &here, most)) {
        case kReadOk: break;
        case kReadNone: return *why = "there is no such file", false;
        case kReadTooBig: return *why = too_big, false;
        default: return *why = "the file could not be read", false;
    }
    if (progress) progress(bytes->size(), bytes->size());
    return true;
}

bool fs_read_tail(const std::string& path, u64 most, std::string* bytes, std::string* why, std::stop_token stop, u64* left_out) {
    u64 size = 0;
    if (is_remote(path)) {
        std::string there;
        std::shared_ptr<Remote> r;
        for (int waited = 0; !r && waited < 30000 && !stop.stop_requested(); waited += 200) r = remote_for(path, &there, 200);
        if (RemoteStat st; r && r->stat(there, &st)) size = st.size;
    } else {
        std::error_code ec;
        size = std::filesystem::file_size(path, ec);
        if (ec) size = 0;  // (none there: the read says so)
    }
    *left_out = size > most ? size - most : 0;
    return fs_read_range(path, *left_out, most, most, bytes, why, stop);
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

i64 file_stamp(const std::string& path) {
    struct stat st;
    return !path.empty() && !is_remote(path) && ::stat(path.c_str(), &st) == 0 ? mtime_ns(st) : 0;
}

i64 fs_stamp(const std::string& path) { return is_remote(path) ? fs_remote_stamp(path) : file_stamp(path); }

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
        if (std::string to_there; is_remote(to) && r->copies_there() && remote_for(to, &to_there, kRemoteWaitMs, stop) == r) {  // (one machine: copied there)
            const u64 shown = size > kPart ? Remote::transfer_shown(from, size) : 0;
            const bool ok = r->copy_there(there, to_there, [&] { return stop.stop_requested() || (shown && !Remote::transfer_done(shown, 0)); }, why);
            if (shown) Remote::transfer_end(shown);
            return ok;
        }
        if (r->agent_level() < 5) {  // (an older agent sends a file whole, however it is asked: read so, as before)
            std::string bytes;
            return fs_read_whole(from, &bytes, why, 4ull << 30, stop) && fs_write(to, bytes, why);
        }
    } else {
        in = ::open(from.c_str(), O_RDONLY | O_CLOEXEC | O_NONBLOCK);  // (a FIFO is refused below, not waited for)
        struct stat st{};
        if (in < 0 || ::fstat(in, &st) != 0 || !S_ISREG(st.st_mode)) {
            if (in >= 0) ::close(in);
            return *why = fs_kind(from) == 0 ? "there is no such file" : fs_kind(from) == 2 ? "it is not a file" : "the file could not be read", false;
        }
        if (struct stat over{}; !is_remote(to) && ::stat(to.c_str(), &over) == 0 && over.st_dev == st.st_dev && over.st_ino == st.st_ino) {  // (under another name: written over as it is read)
            ::close(in);
            return *why = "it is the same file", false;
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
        RemoteStat st;
        if (!r || !r->stat(there, &st)) ok = false, *why = remote_error(to);
        else if (st.kind == 1 && st.mode && !(st.mode & 0222)) ok = false, *why = "it is read-only";  // (as here: only a save that says so writes over one)
        else ok = r->write_parts(there, next, why);
    } else {
        // (As a save: beside it, then in its place; a read-only one refused.)
        SafeWrite out;
        ok = out.begin(to) == SafeWrite::kOpen;
        std::string part;
        bool read = true;  // (else why says why not)
        for (bool last = false; ok && !last;) {
            read = ok = next(&part, &last);
            ok = ok && out.add(part);
        }
        ok = ok && out.commit();
        if (!ok && read) *why = out.why();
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
    if (const int why = make_dirs(path, true, 0777, 0777); why != 0 && fs_kind(path) != 2) return *err = errno_text(why), false;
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

std::string private_tmp_new(std::string_view name, std::string* why) {
    std::error_code ec;
    std::string at = std::filesystem::temp_directory_path(ec).string(), err;
    while (at.size() > 1 && at.ends_with('/')) at.pop_back();
    // (No folder for temporary files, or none that can be written: blit's cache.)
    for (const std::string& in : {at, cache_dir().empty() ? std::string() : cache_dir() + "/tmp"}) {
        if (in.empty() || (in != at && !fs_mkdirs(in, &err))) continue;
        std::string made = in + "/blit-" + std::string(name) + (name.empty() ? "" : "-") + "XXXXXX";
        if (::mkdtemp(made.data())) return made;
        err = "cannot make a folder in " + in + ": " + errno_text(errno);
    }
    if (why) *why = err.empty() ? "there is no folder for temporary files" : err;
    return {};
}

std::string private_tmp(std::string* why) {
    struct Own {
        std::mutex mu;
        std::string path;
        pid_t pid = 0;
    };
    static Own& own = *new Own;  // (never freed: a worker may still ask as blit quits)
    std::lock_guard l(own.mu);
    if (!own.path.empty() && fs_kind(own.path) == 2) return own.path;  // (else made again: a cleaner of old temporary files took it)
    const bool first = own.path.empty();
    own.path = private_tmp_new({}, why);
    own.pid = ::getpid();
    if (first && !own.path.empty())
        std::atexit([] {
            std::lock_guard g(own.mu);
            std::error_code ec;
            if (!own.path.empty() && own.pid == ::getpid()) std::filesystem::remove_all(own.path, ec);
        });
    return own.path;
}

std::string private_tmp_on(const std::string& root, std::string* why) {
    std::string host, there;
    if (!split_remote(root, &host, &there)) return private_tmp(why);
    if (const std::shared_ptr<Remote> r = remote_for(root, &there); r && !r->cache().empty()) return remote_path(host, r->cache());
    if (why) *why = "not connected to " + host;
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
    const std::string here = project_state_here(dir, what);
    return here.empty() ? in_repo : here;
}

std::string project_state_here(const std::string& root, std::string_view what) {
    std::string dir = root;
    while (dir.size() > 1 && dir.back() == '/') dir.pop_back();
    const std::string state = blit_state_dir();
    if (state.empty()) return {};
    // (Named for the folder, to be found by eye, and a hash of its whole path.)
    const u64 h = fnv1a(dir);
    char hex[20];
    std::snprintf(hex, sizeof hex, "%012llx", static_cast<unsigned long long>(h & 0xffffffffffffull));
    std::string name = dir.substr(dir.find_last_of('/') + 1);
    for (char& c : name)
        if (c == ' ' || c == ':' || c == '\\') c = '_';
    return state + "/projects/" + (name.empty() ? std::string("root") : name) + "-" + hex + "/" + std::string(what);
}

bool fs_run(const std::string& dir, const std::string& command, std::string* out, int ms) { return fs_run(dir, command, out, ms, std::stop_token()); }

namespace {

// Said before what a command run by a login shell says: all before it is
// what the shell's own files print (a banner, the time).
constexpr std::string_view kRunStart = "-- blit runs --";

void run_said(std::string* out) {
    const size_t at = out->find(std::string(kRunStart) + "\n");
    out->erase(0, at == std::string::npos ? at : at + kRunStart.size() + 1);  // (not there: it was not reached)
}

}  // namespace

bool git_dirs(const std::string& top, std::string* own, std::string* common) {
    const std::string dotgit = path_join(top, ".git");
    const int kind = fs_kind(dotgit);
    if (kind != 1 && kind != 2) return false;
    std::string host, there;
    const bool remote = split_remote(top, &host, &there);
    // (A path one of git's files says, from the folder it is said of.)
    auto said = [&](const std::string& from, std::string_view path) {
        if (!path.starts_with('/')) return path_join(from, path);
        return remote ? remote_path(host, std::string(path)) : std::string(path);
    };
    std::string text;
    *own = dotgit;
    if (kind == 1) {  // ("gitdir: PATH")
        if (!fs_read(dotgit, &text, 4096)) return false;
        const std::string_view line = str_trim(text);
        if (!line.starts_with("gitdir:")) return false;
        *own = said(top, str_trim(line.substr(7)));
    }
    *common = *own;
    if (kind == 1 && fs_read(*own + "/commondir", &text, 4096)) *common = said(*own, str_trim(text));
    return true;
}

bool fs_run(const std::string& dir, const std::string& command, std::string* out, int ms, std::stop_token stop) {
    out->clear();
    // (A login shell's: the PATH a terminal would have, where a program started from the Dock has little; and sh's words whatever that shell is.)
    const std::vector<std::string> argv = {"/bin/sh", "-c", "exec </dev/null 2>/dev/null; " + std::string(kLoginSh), "sh", "echo '" + std::string(kRunStart) + "'; " + command};
    const i64 until = process_now_ms() + ms;
    std::string host, there;
    if (split_remote(dir, &host, &there)) {
        const std::shared_ptr<Remote> r = remote_for(dir, &there, kRemoteWaitMs, stop);
        RemoteProc p;
        p.errors = false;  // (the shell sends them to /dev/null anyway)
        std::string err;
        if (!r || !r->spawn(argv, there, {}, &p, &err)) return false;
        ::close(p.in);
        process_read_all(p.out, out, until, stop);
        ::close(p.out);
        run_said(out);
        const std::stop_callback off(stop, [&] { r->kill(p.id, SIGKILL); });
        return r->end(p.id, 0, static_cast<int>(std::max<i64>(0, until - process_now_ms()))) == 0;
    }
    // (In a process group of its own, which is killed whole once its time
    // is up or it is stopped: the login shell and what it started.)
    ProcessSpec spec;
    spec.argv = argv;
    spec.cwd = dir;
    const bool ok = process_run(spec, out, ms, stop) == 0;
    run_said(out);
    return ok;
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
