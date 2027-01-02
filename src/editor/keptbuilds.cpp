// The builds kept of a project's programs (keptbuilds.hpp).
#include "keptbuilds.hpp"

#include <dirent.h>
#include <fcntl.h>
#include <sys/stat.h>
#include <unistd.h>

#include <algorithm>
#include <cstdio>
#include <cstdlib>
#include <cstring>
#include <ctime>
#include <filesystem>
#include <mutex>
#include <string_view>
#include <system_error>
#include <utility>

#if defined(__APPLE__)
#include <sys/clonefile.h>
#elif defined(__linux__)
#include <linux/fs.h>
#include <sys/ioctl.h>
#endif

#include "amount.hpp"
#include "fsio.hpp"
#include "json.hpp"
#include "strutil.hpp"
#include "vfs.hpp"

namespace blit {

namespace fs = std::filesystem;

namespace {

constexpr i64 kVersion = 1;            // build.json's
constexpr size_t kUncommitted = 10;    // of a program's builds of no commit, so many
constexpr u64 kRecordMost = 16u << 20;
constexpr const char *kRecord = "build.json", *kMaking = ".making-";
constexpr i64 kCutShort = 86'400;      // (a folder still being made after so many seconds is nobody's)

std::mutex g_mu;  // (one is kept at a time: each looks at what there is)

bool stat_of(const std::string& path, struct stat* st) { return ::stat(path.c_str(), st) == 0 && S_ISREG(st->st_mode); }

u64 size_of(const std::string& path) {
    struct stat st{};
    return !path.empty() && stat_of(path, &st) ? static_cast<u64>(st.st_size) : 0;
}

// A time as a folder's name has it, and read back (0: it is none).
std::string stamp_of(i64 at) {
    const std::time_t t = static_cast<std::time_t>(at);
    std::tm tm{};
    ::localtime_r(&t, &tm);
    char b[32];
    std::strftime(b, sizeof b, "%Y%m%d-%H%M%S", &tm);
    return b;
}
i64 stamp_read(std::string_view s) {
    if (s.size() < 15 || s[8] != '-') return 0;
    int v[6];
    constexpr int kAt[] = {0, 4, 6, 9, 11, 13}, kLong[] = {4, 2, 2, 2, 2, 2};
    for (int i = 0; i < 6; ++i) {
        v[i] = 0;
        for (const char c : s.substr(static_cast<size_t>(kAt[i]), static_cast<size_t>(kLong[i]))) {
            if (c < '0' || c > '9') return 0;
            v[i] = v[i] * 10 + (c - '0');
        }
    }
    std::tm tm{};
    tm.tm_year = v[0] - 1900, tm.tm_mon = v[1] - 1, tm.tm_mday = v[2], tm.tm_hour = v[3], tm.tm_min = v[4], tm.tm_sec = v[5], tm.tm_isdst = -1;
    const std::time_t t = std::mktime(&tm);
    return t > 0 ? static_cast<i64>(t) : 0;
}

// A copy that shares the file's blocks where the disk can (it costs nothing
// until one of the two is written), else one of all its bytes.
bool copy_of(const std::string& from, const std::string& to, const std::stop_token& stop, std::string* why) {
#if defined(__APPLE__)
    if (::clonefile(from.c_str(), to.c_str(), 0) == 0) return true;
#elif defined(__linux__) && defined(FICLONE)
    if (const int in = ::open(from.c_str(), O_RDONLY | O_CLOEXEC); in >= 0) {
        const int out = ::open(to.c_str(), O_WRONLY | O_CREAT | O_EXCL | O_CLOEXEC, 0600);
        const bool shared = out >= 0 && ::ioctl(out, FICLONE, in) == 0;
        if (out >= 0) ::close(out);
        ::close(in);
        if (shared) return true;
        if (out >= 0) ::unlink(to.c_str());
    }
#endif
    return fs_copy(from, to, why, stop);
}

std::string record_json(const KeptBuild& b) {
    json::Writer w;
    w.begin_object().member("version", kVersion).member("program", b.program).member("file", std::string(path_base(b.file))).member("map", std::string(path_base(b.map)));
    w.member("commit", b.commit).member("short", b.short_commit).member("subject", b.subject).member("branch", b.branch).member("clean", b.clean).member("at", b.at);
    w.key("sources");
    if (b.sources.known && !b.clean) w.raw(source_state_json(b.sources));
    else w.null();
    w.end_object();
    return std::move(w.out);
}

bool record_read(const std::string& dir, const std::string& id, KeptBuild* b) {
    const std::string in = dir + "/" + id;
    std::string text;
    json::Doc d;
    if (!fs_read(in + "/" + kRecord, &text, kRecordMost) || !d.parse(std::move(text))) return false;
    const json::Value v = d.root();
    if (v["version"].integer() != kVersion) return false;  // (a later blit's: neither offered nor let go here)
    const auto there = [&](const char* key) {
        const std::string name(v[key].str());
        const std::string path = in + "/" + name;
        return name.empty() || name.find('/') != std::string::npos || fs_kind(path) != 1 ? std::string() : path;
    };
    *b = {};
    b->id = id, b->program = v["program"].str(), b->file = there("file"), b->map = there("map");
    b->commit = v["commit"].str(), b->short_commit = v["short"].str(), b->subject = v["subject"].str(), b->branch = v["branch"].str();
    b->clean = v["clean"].boolean() && !b->commit.empty(), b->at = v["at"].integer();
    if (v["sources"].is_object()) {
        std::string sources;
        json::dump(sources, v["sources"]);
        if (!source_state_parse(sources, &b->sources)) b->sources = {};
    }
    b->bytes = size_of(b->file) + size_of(b->map);
    return !b->file.empty();
}

void take_away(const std::string& dir, const std::string& id) {
    std::error_code ec;
    if (!id.empty()) fs::remove_all(dir + "/" + id, ec);  // (what could not go is listed still, and goes the next time)
}

std::vector<std::string> folders_in(const std::string& dir) {
    std::vector<std::string> out;
    if (DIR* d = ::opendir(dir.c_str())) {
        while (const dirent* e = ::readdir(d))
            if (const std::string_view n = e->d_name; n != "." && n != "..") out.emplace_back(n);
        ::closedir(d);
    }
    return out;
}

// What was being made as a blit ended.
void sweep(const std::string& dir) {
    for (const std::string& n : folders_in(dir)) {
        struct stat st{};
        if (n.starts_with(kMaking) && ::lstat((dir + "/" + n).c_str(), &st) == 0 && static_cast<i64>(std::time(nullptr)) - static_cast<i64>(st.st_mtime) > kCutShort) take_away(dir, n);
    }
}

// Let go: of `b`'s program, another at its commit and those of no commit
// past the last ten; then, of all, what is over the limit.
void trim(const std::string& dir, const KeptBuild& b, u64 limit) {
    std::vector<KeptBuild> all = kept_builds(dir);
    const auto go = [&](const KeptBuild& x) { take_away(dir, x.id); };
    size_t loose = 0;
    std::erase_if(all, [&](const KeptBuild& x) {
        if (x.id == b.id || x.program != b.program) return loose += x.id == b.id && !x.clean, false;
        const bool over = x.clean ? b.clean && x.commit == b.commit : ++loose > kUncommitted;
        if (over) go(x);
        return over;
    });
    u64 total = 0;
    for (const KeptBuild& x : all) total += x.bytes;
    for (const bool committed : {false, true})
        for (size_t i = all.size(); i-- > 0 && total > limit;) {  // (the oldest first)
            if (all[i].clean != committed || all[i].id == b.id) continue;
            go(all[i]), total -= std::min(total, all[i].bytes);
        }
}

}  // namespace

bool kept_same(const std::string& a, const std::string& b, const std::stop_token& stop) {
    if (a.empty() || b.empty()) return a.empty() && b.empty();
    struct stat sa{}, sb{};
    if (!stat_of(a, &sa) || !stat_of(b, &sb) || sa.st_size != sb.st_size) return false;
    const int fa = ::open(a.c_str(), O_RDONLY | O_CLOEXEC), fb = ::open(b.c_str(), O_RDONLY | O_CLOEXEC);
    bool same = fa >= 0 && fb >= 0;
    std::vector<char> ba(1u << 20), bb(1u << 20);
    const auto fill = [](int fd, std::vector<char>* to) {
        size_t n = 0;
        while (n < to->size()) {
            const ssize_t got = ::read(fd, to->data() + n, to->size() - n);
            if (got <= 0) break;
            n += static_cast<size_t>(got);
        }
        return n;
    };
    while (same && !stop.stop_requested()) {
        const size_t na = fill(fa, &ba), nb = fill(fb, &bb);
        same = na == nb && std::memcmp(ba.data(), bb.data(), na) == 0;
        if (!na) break;
    }
    if (fa >= 0) ::close(fa);
    if (fb >= 0) ::close(fb);
    return same && !stop.stop_requested();
}

std::string kept_builds_dir(const std::string& root) { return root.empty() ? std::string() : project_state_here(root, "builds"); }

bool kept_build_add(const std::string& dir, KeptBuild b, const std::string& file, const std::string& map, u64 limit, const std::stop_token& stop, KeptBuild* kept, std::string* why) {
    const std::lock_guard lock(g_mu);
    struct stat st{}, later{};
    if (dir.empty()) return *why = "there is no folder to keep it in", false;
    if (!stat_of(file, &st)) return *why = "there is no such file", false;
    const u64 size = static_cast<u64>(st.st_size) + size_of(map);
    if (size > limit) return *why = limit ? "it is " + size_text(size) + ", and the limit is " + size_text(limit) + " (build.kept_mb)" : "the limit is 0 (build.kept_mb)", false;
    if (b.at <= 0) b.at = static_cast<i64>(std::time(nullptr));
    if (b.commit.empty()) b.clean = false;
    // The same program as one kept: that one, which may be of a commit by now.
    for (KeptBuild& x : kept_builds(dir)) {
        if (x.program != b.program || (x.clean && b.clean && x.commit != b.commit)) continue;
        if (!kept_same(x.file, file, stop) || !kept_same(x.map, map, stop)) continue;
        if (!x.clean && (b.clean || b.sources.known || !x.sources.known)) {  // (built again with other changes, or committed since)
            x.commit = b.commit, x.short_commit = b.short_commit, x.subject = b.subject, x.branch = b.branch, x.clean = b.clean, x.sources = std::move(b.sources);
            if (!fs_write(dir + "/" + x.id + "/" + kRecord, record_json(x), why)) return false;
            trim(dir, x, limit);
        }
        *kept = std::move(x);
        return true;
    }
    if (stop.stop_requested()) return *why = "stopped", false;
    if (!fs_mkdirs(dir, why)) return false;
    sweep(dir);
    const std::string stamp = stamp_of(b.at), making = kMaking + std::to_string(::getpid()) + "-" + stamp;
    take_away(dir, making);
    if (!fs_mkdirs(dir + "/" + making, why)) return false;
    const std::string name(path_base(file)), map_name = map.empty() ? std::string() : name.substr(0, name.rfind('.')) + ".map";
    b.file = name, b.map = map_name;
    const bool written = copy_of(file, dir + "/" + making + "/" + name, stop, why) && (map.empty() || copy_of(map, dir + "/" + making + "/" + map_name, stop, why)) &&
                         fs_write(dir + "/" + making + "/" + kRecord, record_json(b), why);
    // (Written over as it was read: a build that has begun since.)
    const bool whole = written && stat_of(file, &later) && later.st_size == st.st_size && file_stamp(file) == mtime_ns(st);
    if (written && !whole) *why = "it was written again as it was copied";
    bool put = false;
    for (int k = 1; whole && !put && k < 100; ++k) {
        char seq[16];
        std::snprintf(seq, sizeof seq, "-%02d", k);
        b.id = stamp + seq;
        put = ::access((dir + "/" + b.id).c_str(), F_OK) != 0 && std::rename((dir + "/" + making).c_str(), (dir + "/" + b.id).c_str()) == 0;
        if (!put) *why = dir + " could not be written";
    }
    if (!put) return take_away(dir, making), false;
    b.file = dir + "/" + b.id + "/" + name, b.map = map_name.empty() ? std::string() : dir + "/" + b.id + "/" + map_name;
    b.bytes = size;
    trim(dir, b, limit);
    *kept = std::move(b);
    return true;
}

std::vector<KeptBuild> kept_builds(const std::string& dir) {
    std::vector<KeptBuild> out;
    for (const std::string& id : folders_in(dir))
        if (KeptBuild b; stamp_read(id) && record_read(dir, id, &b)) out.push_back(std::move(b));
    std::ranges::sort(out, [](const KeptBuild& a, const KeptBuild& b) { return a.at != b.at ? a.at > b.at : a.id > b.id; });
    return out;
}

std::vector<KeptBuild> kept_maps(const std::string& dir) {
    std::vector<KeptBuild> out;
    for (const std::string& n : folders_in(dir)) {
        KeptBuild b;
        if (!n.ends_with(".map") || !(b.at = stamp_read(n))) continue;
        b.map = dir + "/" + n, b.bytes = size_of(b.map);
        out.push_back(std::move(b));
    }
    std::ranges::sort(out, [](const KeptBuild& a, const KeptBuild& b) { return a.map > b.map; });  // (their names are their times)
    return out;
}

void kept_builds_settle(const std::string& dir, const GitRunner& git, std::vector<KeptBuild>* builds) {
    if (!git || std::ranges::none_of(*builds, [](const KeptBuild& b) { return !b.clean && b.sources.known; })) return;
    std::vector<std::string> also;
    for (const KeptBuild& b : *builds)
        if (!b.clean && b.sources.known) also.push_back(b.sources.base);
    const std::vector<HistoryCommit> history = history_read(git, also);
    for (KeptBuild& b : *builds) {
        if (b.clean || !b.sources.known) continue;
        const std::string commit = source_state_commit(b.sources, history, git);
        if (commit.empty()) continue;
        if (b.short_commit.empty()) b.short_commit = commit.substr(0, 8);
        b.commit = commit, b.short_commit = commit.substr(0, b.short_commit.size()), b.clean = true, b.sources = {};
        if (const auto at = std::ranges::find(history, commit, &HistoryCommit::hash); at != history.end()) b.subject = at->subject;
        std::string why;
        (void)fs_write(dir + "/" + b.id + "/" + kRecord, record_json(b), &why);  // (found again the next time, if it could not be kept)
    }
}

std::vector<KeptBuild> kept_builds_of(const std::vector<KeptBuild>& all, const std::string& program) {
    std::vector<KeptBuild> out;
    for (const bool own : {true, false})
        for (const KeptBuild& b : all)
            if ((b.program == program) == own && path_base(b.program) == path_base(program) &&
                std::ranges::none_of(out, [&](const KeptBuild& o) { return b.clean && o.clean && o.program == b.program && o.commit == b.commit; }))  // (two that came to be of one commit)
                out.push_back(b);
    return out;
}

const KeptBuild* kept_build_at(const std::vector<KeptBuild>& builds, const std::string& program, const std::string& commit) {
    for (const KeptBuild& b : builds)
        if (b.clean && b.program == program && b.commit == commit) return &b;
    return nullptr;
}

std::string kept_build_when(const KeptBuild& b) {
    if (!b.commit.empty()) return (b.short_commit.empty() ? b.commit.substr(0, 8) : b.short_commit) + (b.clean ? "" : " and changes");
    const std::time_t t = static_cast<std::time_t>(b.at);
    std::tm tm{};
    ::localtime_r(&t, &tm);
    char s[32];
    std::strftime(s, sizeof s, "%Y-%m-%d %H:%M:%S", &tm);
    return s;
}

std::string kept_build_row(const KeptBuild& b, const std::string& program, i64 now) {
    std::string row = kept_build_when(b);
    if (!b.commit.empty() && !b.subject.empty()) row += (b.clean ? "  " : " after  ") + b.subject;
    row += "  \xC2\xB7 ";
    row += b.file.empty() ? "its map alone" : "kept";
    if (b.at) row += (b.file.empty() ? ", " : " ") + ago_text(now - b.at);
    if (!b.branch.empty()) row += ", " + b.branch;
    if (b.bytes) row += ", " + size_text(b.bytes);
    if (!b.file.empty() && b.program != program) row += ", " + b.program;
    return row;
}

}  // namespace blit
