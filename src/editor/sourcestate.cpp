// The commit a run's sources were (sourcestate.hpp).
#include "sourcestate.hpp"

#include <sys/stat.h>
#include <unistd.h>

#include <algorithm>
#include <cerrno>
#include <charconv>
#include <filesystem>
#include <map>
#include <set>
#include <system_error>
#include <unordered_map>

#include "fsio.hpp"
#include "json.hpp"
#include "strutil.hpp"

namespace blit {

namespace {

constexpr size_t kMostChanged = 2000;              // files: more, and nothing is said
constexpr size_t kMostCopied = 50000;              // (the same, for a copy)
constexpr i64 kLargest = 64 << 20;                 // a file git does not track, larger than this: not a source
constexpr size_t kNearest = 40;                    // commits looked at after the base
constexpr std::string_view kField = "\x1f", kRecord = "\x1e";

// A file no build reads: its change does not make the sources another commit's.
bool beside(std::string_view path) {
    if (path.starts_with(".blit/") || path.find("/.blit/") != std::string_view::npos) return true;
    const std::string name = str_lower(path_base(path));
    if (name == ".gitignore" || name == "license") return true;
    static constexpr std::string_view kEnds[] = {".md", ".markdown", ".rst", ".adoc", ".png", ".jpg", ".jpeg", ".svg", ".gif", ".pdf", ".docx", ".drawio"};
    return std::ranges::any_of(kEnds, [&](std::string_view e) { return name.ends_with(e); });
}

std::vector<std::string_view> zero_parted(std::string_view s) {
    std::vector<std::string_view> out;
    while (!s.empty()) {
        const size_t end = std::min(s.find('\0'), s.size());
        out.push_back(s.substr(0, end));
        s.remove_prefix(std::min(end + 1, s.size()));
    }
    return out;
}

std::string first_line(const std::string& s) { return std::string(str_trim(std::string_view(s).substr(0, s.find('\n')))); }

}  // namespace

bool SourceState::clean() const {
    return known && std::ranges::none_of(changed, [](const File& f) { return f.tracked && !beside(f.path); });
}

SourceState source_state_read(const std::string& top, const GitRunner& git, SourceRead which) {
    const bool every = which == SourceRead::kEvery;
    SourceState s;
    std::string out;
    if (git({"rev-parse", "--verify", "HEAD"}, {}, &out) != 0) return s;
    s.base = first_line(out);
    if (git({"status", "--porcelain=v1", "-z", "--untracked-files=all", "--no-renames"}, {}, &out) != 0) return s;
    std::string ask;
    std::vector<size_t> asked;
    for (const std::string_view e : zero_parted(out)) {
        if (e.size() < 4) continue;
        SourceState::File f{std::string(e.substr(3)), "?", e[0] != '?'};
        struct stat st{};
        const bool there = ::lstat((top + "/" + f.path).c_str(), &st) == 0;
        if (!f.tracked && !there) continue;
        if (!f.tracked && every && ((!S_ISREG(st.st_mode) && !S_ISLNK(st.st_mode)) || st.st_size > kLargest)) {
            s.left.push_back(f.path);
            continue;
        }
        if (!f.tracked && !every && (!S_ISREG(st.st_mode) || st.st_size > kLargest || beside(f.path))) continue;
        if (!there) f.blob.clear();
        else if (S_ISREG(st.st_mode) && f.path.find('\n') == std::string::npos) asked.push_back(s.changed.size()), ask += f.path + "\n";
        s.changed.push_back(std::move(f));
        if (s.changed.size() > (every ? kMostCopied : kMostChanged)) return s.changed.clear(), s;
    }
    if (!asked.empty()) {
        if (git({"hash-object", "--stdin-paths"}, ask, &out) != 0) return s;
        size_t i = 0;
        for (const std::string_view line : str_split(out, '\n'))
            if (!str_trim(line).empty() && i < asked.size()) s.changed[asked[i++]].blob = str_trim(line);
        if (i != asked.size()) return s;
    }
    s.known = true;
    return s;
}

namespace {

// The folders above `path` in `to` made, each a folder of its own: a link or
// a file there, which would lead out of it or be in the way, taken away.
bool folders_for(const std::string& to, const std::string& path, std::string* why) {
    for (size_t at = path.find('/'); at != std::string::npos; at = path.find('/', at + 1)) {
        const std::string dir = to + "/" + path.substr(0, at);
        struct stat st{};
        const bool there = ::lstat(dir.c_str(), &st) == 0;
        if (there && S_ISDIR(st.st_mode)) continue;
        if ((there && ::unlink(dir.c_str()) != 0) || ::mkdir(dir.c_str(), 0777) != 0) return *why = dir + ": " + errno_text(errno), false;
    }
    return true;
}

}  // namespace

bool source_state_copy(const std::string& top, const SourceState& s, const std::string& to, const std::stop_token& stop, std::string* why) {
    namespace fs = std::filesystem;
    std::error_code ec;
    // What is gone first: a folder may be where a file was.
    for (const bool gone : {true, false})
        for (const SourceState::File& f : s.changed) {
            if (stop.stop_requested()) return why->clear(), false;
            const std::string from = top + "/" + f.path, at = to + "/" + f.path;
            // (Where a folder above it is now a link or a file, it is gone too.)
            struct stat st{}, was{};
            const bool there = ::lstat(from.c_str(), &st) == 0 && !f.blob.empty();
            if (gone != (!there || (S_ISDIR(st.st_mode) && !fs::exists(from + "/.git", ec)))) continue;
            if (!folders_for(to, f.path, why)) return false;
            const bool had = ::lstat(at.c_str(), &was) == 0;
            if (gone) {
                if (had && !S_ISDIR(was.st_mode) && ::unlink(at.c_str()) != 0) return *why = at + ": " + errno_text(errno), false;
                continue;
            }
            if (S_ISDIR(st.st_mode)) continue;  // (a submodule)
            if (had) fs::remove_all(at, ec);
            if (S_ISLNK(st.st_mode)) fs::copy_symlink(from, at, ec);
            else if (S_ISREG(st.st_mode)) fs::copy_file(from, at, ec);
            else continue;
            if (ec) return *why = f.path + ": " + ec.message(), false;
        }
    return true;
}

i64 source_state_written(const std::string& top, const SourceState& s) {
    i64 last = 0;
    for (const SourceState::File& f : s.changed) {
        struct stat st{};
        if (f.tracked && !beside(f.path) && ::stat((top + "/" + f.path).c_str(), &st) == 0) last = std::max(last, static_cast<i64>(st.st_mtime));
    }
    return last;
}

std::string source_state_json(const SourceState& s) {
    json::Writer w;
    w.begin_object().member("base", s.base).member("known", s.known).key("changed").begin_array();
    for (const SourceState::File& f : s.changed) w.begin_array().value(f.path).value(f.blob).value(f.tracked).end_array();
    w.end_array().end_object();
    return std::move(w.out);
}

bool source_state_parse(std::string_view text, SourceState* s) {
    json::Doc d;
    *s = {};
    if (!d.parse(std::string(text))) return false;
    const json::Value v = d.root();
    s->base = v["base"].str(), s->known = v["known"].boolean();
    for (const json::Value f : v["changed"]) s->changed.push_back({std::string(f.at(0).str()), std::string(f.at(1).str()), f.at(2).boolean()});
    return !s->base.empty();
}

std::vector<HistoryCommit> history_parse(std::string_view log) {
    std::vector<HistoryCommit> out;
    while (!log.empty()) {
        const size_t end = std::min(log.find(kRecord), log.size());
        const std::string_view one = str_trim(log.substr(0, end));
        log.remove_prefix(std::min(end + 1, log.size()));
        const std::vector<std::string_view> f = str_split(one, kField[0]);
        if (f.size() < 5) continue;
        HistoryCommit c;
        c.hash = f[0], c.author = f[3], c.subject = f[4];
        for (const std::string_view p : str_split(f[1], ' '))
            if (!p.empty()) c.parents.emplace_back(p);
        std::from_chars(f[2].data(), f[2].data() + f[2].size(), c.at);
        out.push_back(std::move(c));
    }
    return out;
}

std::vector<HistoryCommit> history_read(const GitRunner& git, const std::vector<std::string>& also) {
    std::vector<std::string> args = {"log", "--topo-order", "--ignore-missing", "-n", "20000", "--format=%H%x1f%P%x1f%ct%x1f%an%x1f%s%x1e", "HEAD"};
    for (const std::string& c : also)
        if (!c.empty() && c[0] != '-') args.push_back(c);
    args.push_back("--");
    std::string out;
    return git(args, {}, &out) == 0 ? history_parse(out) : std::vector<HistoryCommit>{};
}

std::string source_state_commit(const SourceState& s, const std::vector<HistoryCommit>& history, const GitRunner& git) {
    if (!s.known) return {};
    if (s.clean()) return s.base;
    std::map<std::string_view, const SourceState::File*> had;
    size_t tracked = 0;
    for (const SourceState::File& f : s.changed) {
        if (beside(f.path)) continue;
        had[f.path] = &f;
        tracked += f.tracked;
    }
    // The commits after it, the nearest first.
    std::unordered_map<std::string_view, std::vector<std::string_view>> after;
    for (const HistoryCommit& c : history)
        for (const std::string& p : c.parents) after[p].push_back(c.hash);
    std::vector<std::string_view> todo{s.base};
    std::set<std::string_view> seen{s.base};
    for (size_t i = 0; i < todo.size() && i <= kNearest; ++i) {
        if (i) {
            std::string out;
            // (":100644 100644 OLD NEW M", then the path.)
            if (git({"diff-tree", "-r", "-z", "--raw", "--no-abbrev", "--no-renames", s.base, std::string(todo[i])}, {}, &out) != 0) return {};
            const std::vector<std::string_view> part = zero_parted(out);
            size_t matched = 0;
            bool same = true;
            for (size_t k = 0; same && k + 1 < part.size(); k += 2) {
                if (beside(part[k + 1])) continue;
                const std::vector<std::string_view> f = str_split(part[k], ' ');
                const auto it = had.find(part[k + 1]);
                same = f.size() >= 5 && it != had.end() && (f[4].starts_with('D') ? it->second->blob.empty() : it->second->blob == f[3]);
                matched += same && it->second->tracked;
            }
            if (same && matched == tracked) return std::string(todo[i]);
        }
        for (const std::string_view c : after[todo[i]])
            if (seen.insert(c).second) todo.push_back(c);
    }
    return {};
}

std::vector<std::vector<std::string>> commits_files(const GitRunner& git, const std::vector<std::string>& commits) {
    std::vector<std::vector<std::string>> files(commits.size());
    if (commits.empty()) return files;
    std::vector<std::string> args = {"log", "--no-walk=unsorted", "-m", "--first-parent", "--name-only", "--no-renames", "-z", "--format=%x1e%H"};
    args.insert(args.end(), commits.begin(), commits.end());
    args.push_back("--");
    std::string out;
    if (git(args, {}, &out) != 0) return files;
    for (const std::string_view one : str_split(out, kRecord[0])) {
        const std::vector<std::string_view> part = zero_parted(one);
        if (part.empty()) continue;
        const auto it = std::ranges::find(commits, str_trim(part[0]));
        if (it == commits.end()) continue;
        for (size_t i = 1; i < part.size(); ++i)
            if (const std::string_view p = str_trim(part[i], "\n"); !p.empty()) files[static_cast<size_t>(it - commits.begin())].emplace_back(p);
    }
    return files;
}

}  // namespace blit
