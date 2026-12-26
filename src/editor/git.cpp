#include "git.hpp"

#include "shell.hpp"
#include "remote.hpp"

#include <algorithm>
#include <atomic>
#include <cctype>
#include <charconv>
#include <chrono>
#include <climits>
#include <condition_variable>
#include <cstdio>
#include <cstdlib>
#include <cstring>
#include <deque>
#include <mutex>
#include <thread>
#include <unordered_map>
#include <utility>

#include "conflictread.hpp"
#include "encoding.hpp"
#include "jj.hpp"
#include "fsio.hpp"
#include "jobqueue.hpp"
#include "lsp.hpp"
#include "missing.hpp"
#include "strutil.hpp"
#include "threadstart.hpp"
#include "uri.hpp"
#include "utf8.hpp"
#include "vfs.hpp"
#include "windowshost.hpp"
#include "process.hpp"

#if !defined(_WIN32)
#include <fcntl.h>
#include <poll.h>
#include <signal.h>
#include <sys/stat.h>
#include <sys/wait.h>
#include <unistd.h>
extern char** environ;
#endif

namespace blit {

// ---------------------------------------------------------------- reading git's output

namespace {

// The rest of `s` after its n-th space (git's records are fields separated
// by single spaces, with the path, which may hold spaces, last).
std::string_view after_fields(std::string_view s, int n) {
    size_t at = 0;
    for (int i = 0; i < n; ++i) {
        at = s.find(' ', at);
        if (at == std::string_view::npos) return {};
        ++at;
    }
    return s.substr(at);
}

}  // namespace

bool is_object_id(std::string_view s) {
    return (s.size() == 40 || s.size() == 64) && std::ranges::all_of(s, [](char c) { return std::isxdigit(static_cast<unsigned char>(c)) != 0; });
}

GitStatus parse_status(std::string_view z) {
    GitStatus st;
    st.repo = true;
    while (!z.empty()) {
        const size_t nul = z.find('\0');
        const std::string_view rec = z.substr(0, nul);
        z = nul == std::string_view::npos ? std::string_view{} : z.substr(nul + 1);
        if (rec.size() < 3) continue;
        if (rec.starts_with("# branch.oid ")) {
            st.head = rec.substr(13, 8);
            st.head_full = rec.substr(13);
            if (st.head.starts_with("(")) st.head.clear(), st.head_full.clear();  // "(initial)": no commit yet
        } else if (rec.starts_with("# branch.head ")) {
            st.branch = rec.substr(14);
            if (st.branch == "(detached)") st.branch.clear();
        } else if (rec.starts_with("# branch.upstream ")) {
            st.upstream = rec.substr(18);
        } else if (rec.starts_with("# branch.ab ")) {
            st.compared = std::sscanf(std::string(rec.substr(12)).c_str(), "+%d -%d", &st.ahead, &st.behind) == 2;
        } else if (rec[0] == '1' || rec[0] == '2' || rec[0] == 'u') {
            GitEntry e;
            e.index = rec[2];
            e.work = rec.size() > 3 ? rec[3] : '.';
            e.conflict = rec[0] == 'u';
            e.path = after_fields(rec, rec[0] == '1' ? 8 : rec[0] == '2' ? 9 : 10);
            if (rec[0] == '2') {  // a rename: the old name is the next record
                const size_t next = z.find('\0');
                e.from = z.substr(0, next);
                z = next == std::string_view::npos ? std::string_view{} : z.substr(next + 1);
            }
            if (!e.path.empty()) st.entries.push_back(std::move(e));
        } else if (rec[0] == '?') {
            GitEntry e;
            e.index = e.work = '?';
            e.path = rec.substr(2);
            st.entries.push_back(std::move(e));
        } else if (rec[0] == '!' && st.ignored.size() < 5000) {  // (--ignored: what is left out; a folder all of it is, once)
            st.ignored.emplace_back(rec.substr(2));
        }
    }
    return st;
}

namespace {

// Names in the order a person counts them: "v1.10" after "v1.9", the runs
// of digits compared as numbers.
bool version_less(std::string_view a, std::string_view b) {
    size_t i = 0, j = 0;
    while (i < a.size() && j < b.size()) {
        const bool da = std::isdigit(static_cast<unsigned char>(a[i])), db = std::isdigit(static_cast<unsigned char>(b[j]));
        if (da && db) {
            size_t i1 = i, j1 = j;
            while (i1 < a.size() && std::isdigit(static_cast<unsigned char>(a[i1]))) ++i1;
            while (j1 < b.size() && std::isdigit(static_cast<unsigned char>(b[j1]))) ++j1;
            std::string_view x = a.substr(i, i1 - i), y = b.substr(j, j1 - j);
            while (x.size() > 1 && x[0] == '0') x.remove_prefix(1);
            while (y.size() > 1 && y[0] == '0') y.remove_prefix(1);
            if (x.size() != y.size()) return x.size() < y.size();
            if (x != y) return x < y;
            i = i1, j = j1;
        } else {
            if (a[i] != b[j]) return a[i] < b[j];
            ++i, ++j;
        }
    }
    return a.size() - i < b.size() - j;
}

}  // namespace

std::vector<GitBranch> parse_branches(std::string_view text, std::vector<std::string>* tags) {
    std::vector<GitBranch> out;
    while (!text.empty()) {
        const size_t nl = text.find('\n');
        const std::string_view line = text.substr(0, nl);
        text = nl == std::string_view::npos ? std::string_view{} : text.substr(nl + 1);
        const size_t tab = line.find('\t');
        if (tab == std::string_view::npos) continue;
        std::string_view ref = line.substr(tab + 1);
        ref = ref.substr(0, ref.find('\t'));  // (a third field, the commit it is at, when asked for: see read_status)
        GitBranch b;
        b.current = line.starts_with("*");
        if (ref.starts_with("refs/heads/")) {
            ref.remove_prefix(11);
        } else if (ref.starts_with("refs/remotes/")) {
            ref.remove_prefix(13);
            b.remote = true;
            if (ref.ends_with("/HEAD")) continue;  // a pointer to another branch, not one itself
        } else {
            if (tags && ref.starts_with("refs/tags/")) tags->emplace_back(ref.substr(10));
            continue;
        }
        b.name = ref;
        out.push_back(std::move(b));
    }
    if (tags) std::sort(tags->begin(), tags->end(), [](const std::string& a, const std::string& b) { return version_less(b, a); });
    return out;
}

std::vector<GitStash> parse_stashes(std::string_view text) {
    std::vector<GitStash> out;
    while (!text.empty()) {
        const size_t nl = text.find('\n');
        std::string_view line = text.substr(0, nl);
        text = nl == std::string_view::npos ? std::string_view{} : text.substr(nl + 1);
        GitStash s;
        std::string* const fields[] = {&s.name, &s.when, &s.subject};
        for (std::string* f : fields) {
            const size_t sep = line.find('\x1f');
            *f = line.substr(0, sep);
            line = sep == std::string_view::npos ? std::string_view{} : line.substr(sep + 1);
        }
        if (s.name.starts_with("stash@{")) out.push_back(std::move(s));
    }
    return out;
}

std::vector<GitWorktree> parse_worktrees(std::string_view text) {
    std::vector<GitWorktree> out;
    while (!text.empty()) {
        const size_t nl = text.find('\n');
        const std::string_view line = text.substr(0, nl);
        text = nl == std::string_view::npos ? std::string_view{} : text.substr(nl + 1);
        if (line.starts_with("worktree ")) {
            out.push_back({});
            out.back().path = std::string(line.substr(9));
        } else if (out.empty()) {
            continue;
        } else if (line.starts_with("HEAD ")) {
            out.back().head = std::string(line.substr(5));
        } else if (line.starts_with("branch ")) {
            std::string_view b = line.substr(7);
            if (b.starts_with("refs/heads/")) b.remove_prefix(11);
            out.back().branch = std::string(b);
        } else if (line == "locked" || line.starts_with("locked ")) {
            out.back().locked = true;
        } else if (line == "prunable" || line.starts_with("prunable ")) {
            out.back().prunable = true;
        } else if (line == "bare") {
            out.pop_back();  // (no files to work on: not listed)
        }
    }
    return out;
}

std::vector<GitSubmodule> parse_submodules(std::string_view text) {
    std::vector<GitSubmodule> out;
    while (!text.empty()) {
        const size_t nl = text.find('\n');
        std::string_view line = text.substr(0, nl);
        text = nl == std::string_view::npos ? std::string_view{} : text.substr(nl + 1);
        if (line.size() < 42) continue;
        GitSubmodule m;
        m.state = line[0];
        line.remove_prefix(1);
        const size_t sp = line.find(' ');
        if (sp == std::string_view::npos) continue;
        m.commit = std::string(line.substr(0, sp));
        line.remove_prefix(sp + 1);
        if (const size_t paren = line.find(" ("); paren != std::string_view::npos && line.ends_with(")")) {
            m.describe = std::string(line.substr(paren + 2, line.size() - paren - 3));
            line = line.substr(0, paren);
        }
        m.path = std::string(line);
        out.push_back(std::move(m));
    }
    return out;
}

std::vector<GitCommit> parse_log(std::string_view text) {
    std::vector<GitCommit> out;
    while (!text.empty()) {
        const size_t nl = text.find('\n');
        std::string_view line = text.substr(0, nl);
        text = nl == std::string_view::npos ? std::string_view{} : text.substr(nl + 1);
        GitCommit c;
        std::string parents, time;
        std::string* const fields[] = {&c.hash, &c.author, &c.when, &c.subject, &c.full, &parents, &c.refs, &time};
        for (std::string* f : fields) {
            if (line.data() == nullptr) break;  // (the older form: four fields)
            const size_t sep = line.find('\x1f');
            *f = line.substr(0, sep);
            line = sep == std::string_view::npos ? std::string_view{} : line.substr(sep + 1);
        }
        for (size_t at = 0; at < parents.size();) {
            size_t sp = parents.find(' ', at);
            if (sp == std::string::npos) sp = parents.size();
            if (sp > at) c.parents.push_back(parents.substr(at, sp - at));
            at = sp + 1;
        }
        c.time = std::atoll(time.c_str());
        if (c.full.empty()) c.full = c.hash;
        if (!c.hash.empty()) out.push_back(std::move(c));
    }
    return out;
}

std::vector<GitGraphRow> graph_lanes(std::span<const GitCommit> log, u32 most_lanes) {
    std::vector<GitGraphRow> out;
    out.reserve(log.size());
    std::vector<std::string> lanes;  // the commit each lane waits for ("": free)
    std::vector<u8> colour;          // each lane's colour, given when it starts
    u8 next = 0;
    // (ending: the lanes that end at the row being made, not free until the next.)
    auto free_lane = [&](std::span<const u8> ending) -> size_t {
        for (size_t i = 0; i < lanes.size(); ++i)
            if (lanes[i].empty() && (i >= ending.size() || !ending[i])) return i;
        lanes.emplace_back();
        colour.push_back(0);
        return lanes.size() - 1;
    };
    for (const GitCommit& c : log) {
        const std::vector<std::string> before = lanes;
        size_t col = std::ranges::find(lanes, c.full) - lanes.begin();
        if (col == lanes.size() || c.full.empty()) {  // a tip: nothing came down to it
            col = free_lane({});
            colour[col] = next++;
        }
        // Lanes that waited for it too (branches that started here) end here.
        std::vector<u8> ends(lanes.size(), 0);
        std::vector<u8> ended(lanes.size(), 0);  // (their colours)
        for (size_t i = 0; i < lanes.size(); ++i)
            if (i != col && !c.full.empty() && lanes[i] == c.full) ends[i] = 1, ended[i] = colour[i], lanes[i].clear();
        lanes[col] = c.parents.empty() ? std::string() : c.parents[0];
        // A merge's other parents: a lane already waiting for one is joined; else one starts.
        std::vector<u8> joins, starts;
        for (size_t k = 1; k < c.parents.size(); ++k) {
            size_t j = std::ranges::find(lanes, c.parents[k]) - lanes.begin();
            bool fresh = false;
            if (j == lanes.size()) {
                j = free_lane(ends);
                lanes[j] = c.parents[k];
                colour[j] = next++;
                fresh = true;
            }
            if (joins.size() < lanes.size()) joins.resize(lanes.size(), 0), starts.resize(lanes.size(), 0);
            joins[j] = 1;
            starts[j] = fresh;
        }
        const size_t n = std::max(before.size(), lanes.size());
        ends.resize(n, 0), ended.resize(n, 0), joins.resize(n, 0), starts.resize(n, 0), colour.resize(std::max(colour.size(), n), 0);
        // The horizontal line, from the commit to the farthest lane it meets each way.
        size_t lo = col, hi = col;
        for (size_t i = 0; i < n; ++i)
            if (ends[i] || joins[i]) lo = std::min(lo, i), hi = std::max(hi, i);
        auto lane_colour = [&](size_t i) -> u8 { return ends[i] ? ended[i] : colour[i]; };
        GitGraphRow row;
        for (size_t i = 0; i < n; ++i) {
            const bool passes = i < before.size() && !before[i].empty() && i < lanes.size() && !lanes[i].empty() && !ends[i];
            const bool between = i > lo && i < hi;
            char32_t ch = U' ';
            if (i == col) ch = U'●';
            else if (ends[i]) ch = i > col ? U'╯' : U'╰';
            else if (joins[i]) ch = starts[i] ? (i > col ? U'╮' : U'╭') : (i > col ? U'┤' : U'├');
            else if (passes) ch = between ? U'┼' : U'│';
            else if (between) ch = U'─';
            row.cells += ch;
            row.lanes.push_back(ch == U'─' ? lane_colour(i < col ? lo : hi) : lane_colour(i));
            if (i + 1 < n) {
                const bool line = i >= lo && i < hi;
                row.cells += line ? U'─' : U' ';
                row.lanes.push_back(lane_colour(i < col ? lo : hi));
            }
        }
        while (!lanes.empty() && lanes.back().empty()) lanes.pop_back(), colour.pop_back();
        // (Trailing blanks go; past the most lanes drawn, an ellipsis.)
        while (!row.cells.empty() && row.cells.back() == U' ') row.cells.pop_back(), row.lanes.pop_back();
        if (row.cells.size() > 2 * static_cast<size_t>(most_lanes)) {
            row.cells.resize(2 * most_lanes - 1), row.lanes.resize(2 * most_lanes - 1);
            row.cells.back() = U'…';
        }
        out.push_back(std::move(row));
    }
    return out;
}

// `git blame --porcelain`: for each line of the file a header ("<hash> <line
// then> <line now> [<how many>]"), the first time a commit is met some
// "key value" lines about it, and then the line itself after a tab.
bool parse_blame(std::string_view text, GitBlame* out) {
    out->commits.clear();
    out->lines.clear();
    out->orig.clear();
    std::unordered_map<std::string, u32> seen;
    u32 current = 0, orig = 0;
    bool have = false;
    while (!text.empty()) {
        const size_t nl = text.find('\n');
        const std::string_view line = text.substr(0, nl);
        text = nl == std::string_view::npos ? std::string_view{} : text.substr(nl + 1);
        if (line.starts_with("\t")) {  // the line itself: it belongs to the commit just named
            if (!have) return false;
            out->lines.push_back(current);
            out->orig.push_back(orig);
            have = false;
        } else if (!have && is_object_id(line.substr(0, line.find(' ')))) {
            const std::string hash(line.substr(0, line.find(' ')));
            const auto [it, fresh] = seen.try_emplace(hash, static_cast<u32>(out->commits.size()));
            if (fresh) {
                out->commits.emplace_back();
                out->commits.back().hash = hash;
            }
            current = it->second;
            have = true;
            // ("HASH ORIG FINAL [COUNT]": the line's number in that commit's version)
            orig = static_cast<u32>(std::strtoul(std::string(line.substr(std::min(hash.size() + 1, line.size()))).c_str(), nullptr, 10));
        } else if (have) {
            GitBlame::Commit& c = out->commits[current];
            if (line.starts_with("author ")) c.author = line.substr(7);
            else if (line.starts_with("author-time ")) c.time = std::strtoll(std::string(line.substr(12)).c_str(), nullptr, 10);
            else if (line.starts_with("summary ")) c.summary = line.substr(8);
            else if (line.starts_with("filename ")) c.path = line.substr(9);
            else if (const size_t sp = line.find(' ', 9); line.starts_with("previous ") && sp != std::string_view::npos && is_object_id(line.substr(9, sp - 9))) {
                c.previous = line.substr(9, sp - 9);
                c.previous_path = line.substr(sp + 1);
            }
        }
    }
    // Lines not committed yet are blamed on a commit of all zeros.
    for (GitBlame::Commit& c : out->commits)
        if (c.hash.find_first_not_of('0') == std::string::npos) {
            c.time = 0;
            c.author = "Not committed yet";
            c.summary.clear();
        }
    return !out->lines.empty();
}

std::string gh_failed(int code, const std::string& out, const std::string& err) {
    const std::string& said = err.empty() ? out : err;
    const size_t nl = said.find('\n');
    const std::string first = said.substr(0, nl);
    if (code < 0) return first;
    if (said.find("no git remotes found") != std::string::npos || said.find("none of the git remotes configured for this repository point to a known GitHub host") != std::string::npos)
        return "This repository has no GitHub remote: add one (\"Git: Add a remote\xE2\x80\xA6\"), or make one with gh repo create";
    if (said.find("not a git repository") != std::string::npos) return "Not in a git repository: GitHub's runs, issues and pull requests are a repository's";
    if (said.find("gh auth login") != std::string::npos) return "gh is not signed in to GitHub: run gh auth login in a terminal";
    return "gh: " + first;
}

// The web address of a remote: its host (with a port, for http(s)) and its
// path, without ".git", whatever form the URL takes.
namespace {

bool web_of(std::string_view url, std::string* host, std::string* path) {
    std::string_view rest;
    bool http = false;
    if (const size_t scheme = url.find("://"); scheme != std::string_view::npos) {
        http = url.starts_with("http");
        rest = url.substr(scheme + 3);
        const size_t slash = rest.find('/');
        if (slash == std::string_view::npos) return false;
        std::string_view h = rest.substr(0, slash);
        if (const size_t at = h.rfind('@'); at != std::string_view::npos) h.remove_prefix(at + 1);
        if (!http)
            if (const size_t colon = h.find(':'); colon != std::string_view::npos) h = h.substr(0, colon);  // (ssh's port is not the web's)
        *host = std::string(h);
        rest.remove_prefix(slash + 1);
    } else {  // user@host:path, as scp writes it
        const size_t colon = url.find(':');
        if (colon == std::string_view::npos) return false;
        std::string_view h = url.substr(0, colon);
        if (const size_t at = h.rfind('@'); at != std::string_view::npos) h.remove_prefix(at + 1);
        *host = std::string(h);
        rest = url.substr(colon + 1);
    }
    while (rest.starts_with('/')) rest.remove_prefix(1);
    while (rest.ends_with('/')) rest.remove_suffix(1);
    if (rest.ends_with(".git")) rest.remove_suffix(4);
    *path = std::string(rest);
    return !host->empty() && !path->empty();
}

}  // namespace

std::string github_repo(std::string_view url) {
    std::string host, path;
    if (!web_of(url, &host, &path)) return {};
    for (char& c : host) c = static_cast<char>(std::tolower(static_cast<unsigned char>(c)));
    host = host.substr(0, host.find(':'));
    // (ssh.github.com: ssh on the web's port, for a network that lets no other out.)
    if (host != "github.com" && host != "www.github.com" && host != "ssh.github.com") return {};
    const size_t slash = path.find('/');
    if (slash == std::string::npos || slash == 0 || slash + 1 >= path.size() || path.find('/', slash + 1) != std::string::npos) return {};
    return path;
}

std::string forge_of(std::string_view url) {
    std::string host, path;
    if (!web_of(url, &host, &path)) return {};
    std::string h;
    for (const char c : host) h += static_cast<char>(std::tolower(static_cast<unsigned char>(c)));
    if (h.find("gitlab") != std::string::npos) return "gitlab";
    if (h.find("bitbucket") != std::string::npos) return "bitbucket";
    if (h.find("gitea") != std::string::npos || h.find("codeberg") != std::string::npos || h.find("forgejo") != std::string::npos) return "gitea";
    if (h == "git.sr.ht") return "sourcehut";
    return "github";  // (GitHub's own, GitHub Enterprise's, and any other host: its form is the commonest)
}

bool forge_named(std::string_view url) {
    const std::string h = forge_host(url);
    return !h.empty() && (h.find("github") != std::string::npos || forge_of(url) != "github");
}

std::string forge_host(std::string_view url) {
    std::string host, path;
    if (!web_of(url, &host, &path)) return {};
    for (char& c : host) c = static_cast<char>(std::tolower(static_cast<unsigned char>(c)));
    return host;
}

std::string permalink(std::string_view url, std::string_view forge, std::string_view sha, std::string_view rel, u32 first, u32 last) {
    std::string host, path;
    if (!web_of(url, &host, &path) || sha.empty() || rel.empty()) return {};
    const std::string found = forge.empty() ? forge_of(url) : std::string();  // (kept: forge views it)
    if (forge.empty()) forge = found;
    const std::string a = std::to_string(first), b = std::to_string(last);
    const bool one = last <= first;
    std::string out = "https://" + host + "/" + percent_encoded(path, kUriPath);
    const std::string file = percent_encoded(rel, kUriPath);
    if (forge == "gitlab") return out + "/-/blob/" + std::string(sha) + "/" + file + "#L" + a + (one ? "" : "-" + b);
    if (forge == "bitbucket") return out + "/src/" + std::string(sha) + "/" + file + "#lines-" + a + (one ? "" : ":" + b);
    if (forge == "gitea") return out + "/src/commit/" + std::string(sha) + "/" + file + "#L" + a + (one ? "" : "-L" + b);
    if (forge == "sourcehut") return out + "/tree/" + std::string(sha) + "/item/" + file + "#L" + a + (one ? "" : "-" + b);
    return out + "/blob/" + std::string(sha) + "/" + file + "#L" + a + (one ? "" : "-L" + b);
}

std::string gitignore_line(std::string_view path) {
    if (path.empty() || path.find_first_of("\n\r") != std::string_view::npos) return {};
    std::string out = "/";  // (from the top: this one, not every file of the name; and a # or ! first is then no comment or negation)
    size_t spaces = path.size();  // (where the trailing spaces start, which git drops unless escaped)
    while (spaces > 0 && path[spaces - 1] == ' ') --spaces;
    for (size_t i = 0; i < path.size(); ++i) {
        const char c = path[i];
        if (c == '*' || c == '?' || c == '[' || c == ']' || c == '\\' || (c == ' ' && i >= spaces)) out += '\\';
        out += c;
    }
    return out;
}

void parse_remotes(std::string_view config, std::vector<std::string>* remotes, std::string* push_default) {
    remotes->clear();
    push_default->clear();
    while (!config.empty()) {
        const size_t nl = config.find('\n');
        const std::string_view line = config.substr(0, nl);
        config = nl == std::string_view::npos ? std::string_view{} : config.substr(nl + 1);
        const size_t sp = line.find(' ');
        const std::string_view key = line.substr(0, sp), value = sp == std::string_view::npos ? std::string_view{} : line.substr(sp + 1);
        if (!key.starts_with("remote.")) continue;
        if (key == "remote.pushdefault") {  // (git prints the section and the name in lower case, a remote's own name as it is)
            *push_default = std::string(value);
            continue;
        }
        if (!key.ends_with(".url") || key.size() <= 11) continue;
        const std::string name(key.substr(7, key.size() - 11));
        if (std::ranges::find(*remotes, name) == remotes->end()) remotes->push_back(name);
    }
}

std::string message_without_comments(std::string_view text) {
    std::string out;
    for (size_t at = 0; at < text.size();) {
        size_t nl = text.find('\n', at);
        if (nl == std::string_view::npos) nl = text.size();
        std::string_view line = text.substr(at, nl - at);
        at = nl + 1;
        if (line.starts_with('#')) continue;
        if (line.ends_with('\r')) line.remove_suffix(1);
        out += line;
        out += '\n';
    }
    while (!out.empty() && (out.back() == '\n' || out.back() == ' ' || out.back() == '\t')) out.pop_back();
    return out;
}

// ---------------------------------------------------------------- comparing lines

std::vector<u64> line_hashes(std::string_view text) {
    const Piece whole{text.data(), static_cast<u32>(std::min<size_t>(text.size(), 0xFFFFFFFFu)), 0};
    return line_hashes(std::span<const Piece>(&whole, text.empty() ? 0 : 1));
}

std::vector<u64> line_hashes(std::span<const Piece> pieces) {
    std::vector<u64> out;
    std::string carry;  // the start of a line that crosses from one piece into the next
    bool open = false;  // a line has begun and not ended
    const std::hash<std::string_view> hash;
    for (const Piece& pc : pieces) {
        const char* p = pc.p;
        size_t n = pc.len;
        while (n > 0) {
            const char* nl = static_cast<const char*>(std::memchr(p, '\n', n));
            if (!nl) {
                carry.append(p, n);
                open = true;
                break;
            }
            const std::string_view rest(p, static_cast<size_t>(nl - p));
            if (open) {
                carry.append(rest);
                out.push_back(hash(carry));
                carry.clear();
                open = false;
            } else {
                out.push_back(hash(rest));
            }
            n -= rest.size() + 1;
            p = nl + 1;
        }
    }
    if (open) out.push_back(hash(carry));
    return out;
}

namespace {

// The runs of lines a formatter changes in `now`, as edits of it: a line for
// a line each its own, where `line` takes it; a run of another length whole,
// where `run` takes the lines [a, b) it stands for (of lines only put in: those
// either side).
std::vector<LineEdit> formatted_line_edits(std::string_view now, std::string_view formatted, const std::function<bool(u32 line)>& line,
                                           const std::function<bool(u32 a, u32 b)>& run) {
    // Where each line starts (and, last, where the text ends).
    auto starts = [](std::string_view t) {
        std::vector<u64> at = {0};
        for (size_t i = 0; i < t.size(); ++i)
            if (t[i] == '\n' && i + 1 < t.size()) at.push_back(i + 1);
        if (t.empty()) at.clear();
        at.push_back(t.size());
        return at;
    };
    const std::vector<u64> nh = line_hashes(now), fh = line_hashes(formatted);
    const std::vector<u64> ns = starts(now), fs = starts(formatted);
    // Lines [o0, o1) of `now` given lines [f0, f1) of the formatted text.
    std::vector<LineEdit> out;
    auto edit = [&](u32 o0, u32 o1, u32 f0, u32 f1) {
        const u32 nl = static_cast<u32>(ns.size() - 1), fl = static_cast<u32>(fs.size() - 1);
        o0 = std::min(o0, nl), o1 = std::min(o1, nl), f0 = std::min(f0, fl), f1 = std::min(f1, fl);
        out.push_back({ns[o0], ns[o1], std::string(formatted.substr(fs[f0], fs[f1] - fs[f0]))});
    };
    for (const GitHunk& f : diff_lines(nh, fh)) {
        if (f.removed == f.count) {  // (a line for a line, as reindenting makes: each its own, taken where it was changed)
            for (u32 k = 0; k < f.count; ++k)
                if (line(f.old_line + k)) edit(f.old_line + k, f.old_line + k + 1, f.line + k, f.line + k + 1);
            continue;
        }
        // (Else all of it or none: in `now`'s lines, those it replaces; lines put in, the lines either side.)
        const u32 a = f.removed ? f.old_line : (f.old_line ? f.old_line - 1 : 0), b = f.old_line + std::max<u32>(f.removed, 1);
        if (run(a, b)) edit(f.old_line, f.old_line + f.removed, f.line, f.line + f.count);
    }
    return out;
}

}  // namespace

std::vector<LineEdit> changed_line_edits(std::string_view base, std::string_view now, std::string_view formatted) {
    // The lines of `now` changed since `base` (a run taken away: the lines either side of where it was).
    std::vector<std::pair<u32, u32>> changed;
    for (const GitHunk& h : diff_lines(line_hashes(base), line_hashes(now)))
        changed.emplace_back(h.count ? h.line : (h.line ? h.line - 1 : 0), h.line + std::max<u32>(h.count, 1));
    const auto touches = [&](u32 a, u32 b) { return std::ranges::any_of(changed, [&](const std::pair<u32, u32>& c) { return a < c.second && c.first < b; }); };
    return formatted_line_edits(now, formatted, [&](u32 l) { return touches(l, l + 1); }, [&](u32 a, u32 b) { return touches(a, b); });
}

std::vector<LineEdit> line_edits_within(std::string_view now, std::string_view formatted, u32 first, u32 last) {
    return formatted_line_edits(now, formatted, [&](u32 l) { return l >= first && l <= last; }, [&](u32 a, u32 b) { return a >= first && b <= last + 1; });
}

std::vector<GitHunk> diff_lines(std::span<const u64> base, std::span<const u64> now) {
    std::vector<GitHunk> out;
    // What the two have in common at either end is no part of the problem.
    size_t pre = 0;
    while (pre < base.size() && pre < now.size() && base[pre] == now[pre]) ++pre;
    size_t suf = 0;
    while (suf < base.size() - pre && suf < now.size() - pre && base[base.size() - 1 - suf] == now[now.size() - 1 - suf]) ++suf;
    const std::span<const u64> a = base.subspan(pre, base.size() - pre - suf), b = now.subspan(pre, now.size() - pre - suf);
    const int n = static_cast<int>(a.size()), m = static_cast<int>(b.size());
    // Lines [a0, a1) of the old text became lines [b0, b1) of the new.
    auto emit = [&](int a0, int a1, int b0, int b1) {
        if (a0 == a1 && b0 == b1) return;
        const u8 kind = a0 == a1 ? GitHunk::kAdded : b0 == b1 ? GitHunk::kDeleted : GitHunk::kModified;
        out.push_back({static_cast<u32>(pre) + static_cast<u32>(b0), static_cast<u32>(b1 - b0), kind, static_cast<u32>(a1 - a0)});
        out.back().old_line = static_cast<u32>(pre) + static_cast<u32>(a0);
    };
    if (n == 0 || m == 0) {
        emit(0, n, 0, m);
        return out;
    }

    // Myers: the furthest each diagonal k = x - y reaches with d edits, for
    // d = 0, 1, 2... until one reaches the end of both. What each round
    // started from is kept, to walk back along the path afterwards. That
    // is d numbers for round d, so the search gives up beyond a number of
    // edits past which the answer would be "nearly everything" anyway.
    constexpr int kMaxEdits = 1500;
    const int limit = std::min(n + m, kMaxEdits);
    std::vector<int> v(static_cast<size_t>(2 * limit + 3), 0);
    auto V = [&](int k) -> int& { return v[static_cast<size_t>(k + limit + 1)]; };
    std::vector<std::vector<int>> trace;
    int edits = -1;
    for (int d = 0; d <= limit && edits < 0; ++d) {
        trace.emplace_back(v.begin() + (limit + 1 - d), v.begin() + (limit + 1 + d) + 1);  // diagonals -d..d
        for (int k = -d; k <= d; k += 2) {
            int x = (k == -d || (k != d && V(k - 1) < V(k + 1))) ? V(k + 1) : V(k - 1) + 1;
            int y = x - k;
            while (x < n && y < m && a[static_cast<size_t>(x)] == b[static_cast<size_t>(y)]) ++x, ++y;
            V(k) = x;
            if (x >= n && y >= m) {
                edits = d;
                break;
            }
        }
    }
    if (edits < 0) {
        emit(0, n, 0, m);
        return out;
    }
    // Back along the path, noting each edit: where it was in both texts,
    // and whether it took a line of the old one or gave one of the new.
    struct Edit {
        int x, y;
        bool removed;
    };
    std::vector<Edit> path;
    int x = n, y = m;
    for (int d = edits; d > 0; --d) {
        const std::vector<int>& t = trace[static_cast<size_t>(d)];
        auto T = [&](int k) { return t[static_cast<size_t>(k + d)]; };
        const int k = x - y;
        const int from = (k == -d || (k != d && T(k - 1) < T(k + 1))) ? k + 1 : k - 1;
        const int px = T(from), py = px - from;
        path.push_back({px, py, from == k - 1});
        x = px;
        y = py;
    }
    std::reverse(path.begin(), path.end());
    // Edits with nothing unchanged between them are one run.
    int a0 = 0, a1 = 0, b0 = 0, b1 = 0;
    bool open = false;
    for (const Edit& e : path) {
        if (!open || e.x != a1 || e.y != b1) {
            if (open) emit(a0, a1, b0, b1);
            a0 = a1 = e.x;
            b0 = b1 = e.y;
            open = true;
        }
        if (e.removed) ++a1;
        else ++b1;
    }
    if (open) emit(a0, a1, b0, b1);
    return out;
}

i64 line_now(std::span<const GitHunk> changes, u64 line) {
    i64 shift = 0;
    for (const GitHunk& h : changes) {
        if (line < h.old_line) break;
        if (line < static_cast<u64>(h.old_line) + h.removed) return -1;
        shift += static_cast<i64>(h.count) - static_cast<i64>(h.removed);
    }
    return static_cast<i64>(line) + shift;
}

// ---------------------------------------------------------------- diffs, read and laid out

namespace {

// A line of a text whose line starts are known, without its end.
std::string_view line_of(std::string_view text, const GitDiff& d, u32 i) {
    std::string_view l = text.substr(d.line_off[i], d.line_off[i + 1] - d.line_off[i]);
    if (l.ends_with('\n')) l.remove_suffix(1);
    return l;
}

// "@@ -12,3 +12,4 @@ ...": where a hunk is in either text, and how long it is.
bool hunk_head(std::string_view l, GitDiff::Hunk* h) {
    if (!l.starts_with("@@ -")) return false;
    const std::string s(l.substr(0, std::min<size_t>(l.size(), 80)));
    unsigned a = 0, b = 1, c = 0, d = 1;
    if (std::sscanf(s.c_str(), "@@ -%u,%u +%u,%u @@", &a, &b, &c, &d) == 4 || std::sscanf(s.c_str(), "@@ -%u +%u,%u @@", &a, &c, &d) == 3 ||
        std::sscanf(s.c_str(), "@@ -%u,%u +%u @@", &a, &b, &c) == 3 || std::sscanf(s.c_str(), "@@ -%u +%u @@", &a, &c) == 2) {
        h->old_start = a, h->old_count = b, h->new_start = c, h->new_count = d;
        return true;
    }
    return false;
}

// Whether two runs of lines [a0, a1) and [b0, b1) meet. An empty run is a
// place between two lines: it meets a run it is in or at either end of.
bool touches(u32 a0, u32 a1, u32 b0, u32 b1) {
    if (a0 == a1 && b0 == b1) return a0 == b0;
    if (a0 == a1) return b0 <= a0 && a0 <= b1;
    if (b0 == b1) return a0 <= b0 && b0 <= a1;
    return a0 < b1 && b0 < a1;
}

// A number for each line that is equal for equal lines (the end counts: a
// last line without one differs).
std::vector<u64> hashes_of(const std::vector<std::string_view>& lines) {
    std::vector<u64> out;
    out.reserve(lines.size());
    const std::hash<std::string_view> hash;
    for (const std::string_view l : lines) out.push_back(hash(l));
    return out;
}

// Where a run of changed lines starts in the old text: the runs before it
// moved everything along by what they added less what they took away.
struct Spans {
    u32 old0, old1, new0, new1;
};
std::vector<Spans> spans_of(const std::vector<GitHunk>& hunks) {
    std::vector<Spans> out;
    i64 shift = 0;
    for (const GitHunk& h : hunks) {
        const u32 o = static_cast<u32>(static_cast<i64>(h.line) - shift);
        out.push_back({o, o + h.removed, h.line, h.line + h.count});
        shift += static_cast<i64>(h.count) - static_cast<i64>(h.removed);
    }
    return out;
}

}  // namespace

int GitDiff::hunk_at(u32 line) const {
    auto it = std::upper_bound(hunks.begin(), hunks.end(), line, [](u32 l, const Hunk& h) { return l < h.first; });
    if (it == hunks.begin()) return -1;
    --it;
    return line < it->last ? static_cast<int>(it - hunks.begin()) : -1;
}

GitDiff parse_diff(std::string_view text) {
    GitDiff d;
    for (size_t at = 0; at < text.size();) {
        d.line_off.push_back(at);
        const size_t nl = text.find('\n', at);
        at = nl == std::string_view::npos ? text.size() : nl + 1;
    }
    d.line_off.push_back(text.size());
    const u32 n = d.lines();
    u32 head0 = 0, head1 = 0;
    bool have = false, first = false;
    for (u32 i = 0; i < n;) {
        const std::string_view l = line_of(text, d, i);
        if (l.starts_with("diff ")) {
            head0 = i;
            have = first = true;
            ++i;
            continue;
        }
        GitDiff::Hunk h;
        if (!have || !hunk_head(l, &h)) {
            ++i;
            continue;
        }
        if (first) head1 = i, first = false;
        h.first = i;
        h.head0 = head0;
        h.head1 = head1;
        // Its lines: as many as the heading says of each text.
        u32 olds = h.old_count, news = h.new_count, j = i + 1;
        while (j < n && (olds || news)) {
            const std::string_view b = line_of(text, d, j);
            const char c = b.empty() ? ' ' : b[0];
            if (c == ' ') {
                if (!olds || !news) break;
                --olds, --news;
            } else if (c == '-') {
                if (!olds) break;
                --olds;
            } else if (c == '+') {
                if (!news) break;
                --news;
            } else if (c != '\\') {
                break;
            }
            ++j;
        }
        while (j < n && line_of(text, d, j).starts_with("\\")) ++j;  // "\ No newline at end of file"
        h.last = j;
        d.hunks.push_back(h);
        i = j;
    }
    return d;
}

std::string diff_patch(std::string_view text, const GitDiff& diff, std::span<const u8> chosen, bool reverse) {
    std::string out;
    u32 file = ~0u;
    i64 shift = 0;  // in this file: what the hunks put in the patch so far added, less what they took away
    auto picked = [&](u32 i) { return i < chosen.size() && chosen[i]; };
    for (const GitDiff::Hunk& h : diff.hunks) {
        bool any = false;
        for (u32 i = h.first + 1; i < h.last && !any; ++i) {
            const std::string_view l = line_of(text, diff, i);
            any = !l.empty() && (l[0] == '+' || l[0] == '-') && picked(i);
        }
        if (!any) continue;
        if (h.head0 != file) {
            file = h.head0;
            shift = 0;
            for (u32 i = h.head0; i < h.head1; ++i) out.append(line_of(text, diff, i)).push_back('\n');
        }
        std::string body;
        u32 olds = 0, news = 0;
        bool kept = false;  // the line before was kept (a "\ No newline" goes with it)
        for (u32 i = h.first + 1; i < h.last; ++i) {
            const std::string_view l = line_of(text, diff, i);
            const char c = l.empty() ? ' ' : l[0];
            const std::string_view rest = l.empty() ? l : l.substr(1);
            if (c == '\\') {
                if (kept) body.append(l).push_back('\n');
                continue;
            }
            kept = true;
            if ((c == '+' || c == '-') && !picked(i)) {
                if ((c == '+') != reverse) {  // not there before (or, backwards, after): left out
                    kept = false;
                    continue;
                }
                body.append(" ").append(rest).push_back('\n');  // there both before and after: context
                ++olds, ++news;
                continue;
            }
            if (c == '+') ++news;
            else if (c == '-') ++olds;
            else ++olds, ++news;
            body.append(1, c).append(rest).push_back('\n');
        }
        // One side is as git printed it; the other moved by the hunks before
        // it. (A run of no lines is numbered by the line before it.)
        u32 os = h.old_start, ns = h.new_start;
        if (!reverse) {
            const i64 before = (h.old_count ? h.old_start - 1 : h.old_start) + shift;
            ns = static_cast<u32>(std::max<i64>(0, news ? before + 1 : before));
        } else {
            const i64 before = (h.new_count ? h.new_start - 1 : h.new_start) - shift;
            os = static_cast<u32>(std::max<i64>(0, olds ? before + 1 : before));
        }
        shift += static_cast<i64>(news) - static_cast<i64>(olds);
        out += "@@ -" + std::to_string(os) + "," + std::to_string(olds) + " +" + std::to_string(ns) + "," + std::to_string(news) + " @@\n";
        out += body;
    }
    return out;
}

namespace {

// How a line of a diff is coloured: in a hunk, by its first character;
// outside one, git's headings (and a commit's) are muted.
u8 diff_style(std::string_view l, bool in_hunk) {
    if (l.starts_with("@@")) return 3;
    if (in_hunk) return l.starts_with("+") ? 1 : l.starts_with("-") ? 2 : l.starts_with("\\") ? 4 : 0;
    for (const char* head : {"diff ", "index ", "--- ", "+++ ", "commit ", "Author:", "Date:", "Merge:", "new file", "deleted file", "rename ", "similarity ",
                             "old mode", "new mode", "Binary files"})
        if (l.starts_with(head)) return 4;
    return 0;
}

// A line as cells: its characters (bytes [b0, b1) of `text`), each one or
// two columns wide, tabs made spaces and other control characters too.
struct Cells {
    std::string text;
    struct Ch {
        u32 b0, b1;
        u8 w;
        bool changed;
    };
    std::vector<Ch> ch;
    void set(std::string_view s, u32 tab_width) {
        text.clear();
        ch.clear();
        if (s.ends_with('\r')) s.remove_suffix(1);
        u32 col = 0;
        const u8* p = reinterpret_cast<const u8*>(s.data());
        for (size_t i = 0; i < s.size();) {
            const Decoded d = decode_utf8(p + i, s.size() - i);
            const u32 b0 = static_cast<u32>(text.size());
            if (d.cp == '\t') {
                const u32 n = tab_width - col % std::max<u32>(tab_width, 1);
                for (u32 k = 0; k < n; ++k) ch.push_back({b0 + k, b0 + k + 1, 1, false}), text.push_back(' ');
                col += n;
            } else if (d.cp < 0x20 || d.cp == 0x7F) {
                ch.push_back({b0, b0 + 1, 1, false});
                text.push_back(' ');
                ++col;
            } else {
                const u32 w = cp_width(d.cp);
                text.append(s.substr(i, d.len));
                if (w == 0 && !ch.empty()) ch.back().b1 = static_cast<u32>(text.size());  // (a mark: with the character before it)
                else ch.push_back({b0, static_cast<u32>(text.size()), static_cast<u8>(w ? w : 1), false}), col += w ? w : 1;
            }
            i += d.len;
        }
    }
};

// What changed within a line that became another: the words, spaces and
// signs of each are compared. False when so little stayed the same that it
// is clearer to call the whole line changed.
bool mark_changes(Cells& a, Cells& b) {
    auto words = [](const Cells& c, std::vector<u32>* starts, std::vector<u64>* hashes) {
        const std::hash<std::string_view> hash;
        for (u32 i = 0; i < c.ch.size();) {
            const u8 first = static_cast<u8>(c.text[c.ch[i].b0]);
            auto kind = [](u8 x) { return std::isalnum(x) || x == '_' || x >= 0x80 ? 0 : x == ' ' ? 1 : 2; };
            u32 j = i + 1;
            if (kind(first) != 2)
                while (j < c.ch.size() && kind(static_cast<u8>(c.text[c.ch[j].b0])) == kind(first)) ++j;
            starts->push_back(i);
            hashes->push_back(hash(std::string_view(c.text).substr(c.ch[i].b0, c.ch[j - 1].b1 - c.ch[i].b0)));
            i = j;
        }
        starts->push_back(static_cast<u32>(c.ch.size()));
    };
    std::vector<u32> sa, sb;
    std::vector<u64> ha, hb;
    words(a, &sa, &ha);
    words(b, &sb, &hb);
    if (ha.size() > 4000 || hb.size() > 4000) return false;
    const std::vector<GitHunk> hunks = diff_lines(ha, hb);
    for (const Spans& s : spans_of(hunks)) {
        for (u32 w = s.old0; w < s.old1; ++w)
            for (u32 k = sa[w]; k < sa[w + 1]; ++k) a.ch[k].changed = true;
        for (u32 w = s.new0; w < s.new1; ++w)
            for (u32 k = sb[w]; k < sb[w + 1]; ++k) b.ch[k].changed = true;
    }
    // What is left the same, not counting spaces, against what there is.
    u32 same = 0, all = 0;
    for (const Cells* c : {&a, &b})
        for (const Cells::Ch& x : c->ch)
            if (c->text[x.b0] != ' ') ++all, same += !x.changed;
    return same * 3 >= all;
}

}  // namespace

void diff_colours(std::string_view text, std::vector<u32>* off, std::vector<u8>* style) {
    u32 olds = 0, news = 0;  // (lines of each text still to come in the hunk)
    for (size_t at = 0; at < text.size();) {
        const size_t nl = std::min(text.find('\n', at), text.size());
        const std::string_view l = text.substr(at, nl - at);
        const char c = l.empty() || l == "\r" ? ' ' : l[0];
        GitDiff::Hunk h;
        bool in = false;
        if ((olds || news) && (c == ' ' || c == '-' || c == '+')) {
            in = true;
            if (c != '+' && olds) --olds;
            if (c != '-' && news) --news;
        } else if (c == '\\') {  // "\ No newline at end of file"
            in = true;
        } else if (hunk_head(l, &h)) {
            olds = h.old_count, news = h.new_count;
        } else {
            olds = news = 0;
        }
        const u8 st = diff_style(l, in);
        if (style->empty() || style->back() != st) off->push_back(static_cast<u32>(at)), style->push_back(st);
        at = nl + 1;
    }
}

std::string stat_name_now(std::string_view name) {
    constexpr std::string_view kTo = " => ";
    const size_t to = name.find(kTo);
    if (to == std::string_view::npos) return std::string(name);
    const size_t open = name.rfind('{', to), close = name.find('}', to);
    const std::string_view after = name.substr(to + kTo.size());
    if (close == std::string_view::npos) return std::string(after);
    const std::string_view now = name.substr(to + kTo.size(), close - to - kTo.size());
    std::string_view rest = name.substr(close + 1);
    // (A long name cut at its start may have lost the brace, and what is before it.)
    if (open == std::string_view::npos) return name.starts_with("...") ? "..." + std::string(now) + std::string(rest) : std::string(after);
    const std::string_view before = name.substr(0, open);
    if (now.empty() && (before.empty() || before.ends_with('/')) && rest.starts_with('/')) rest.remove_prefix(1);  // ("src/{old => }/x.c": src/x.c)
    return std::string(before) + std::string(now) + std::string(rest);
}

// ---------------------------------------------------------------- three ways

namespace {

std::vector<std::string> split_lines(std::string_view s) { return str_owned(str_whole_lines(s)); }

}  // namespace

namespace {

// Whether a conflict is simple: no line changed by both sides, and no two
// things put in at one place.
bool apart(const GitMerge::Chunk& c) {
    for (const GitMerge::Span& y : c.ys)
        for (const GitMerge::Span& t : c.ts)
            if ((y.b0 < t.b1 && t.b0 < y.b1) || (y.b0 == y.b1 && t.b0 == t.b1 && y.b0 == t.b0)) return false;
    return true;
}

}  // namespace

void merge_changes(const GitMerge& m, GitMerge::Chunk& c) {
    const std::hash<std::string_view> hash;
    auto hashes = [&](const std::vector<std::string>& lines, u32 a, u32 b) {
        std::vector<u64> out;
        for (u32 i = a; i < b; ++i) out.push_back(hash(lines[i]));
        return out;
    };
    const std::vector<u64> old = hashes(m.base, c.b0, c.b1);
    auto changes = [&](const std::vector<u64>& now, u32 n0) {
        std::vector<GitMerge::Span> out;
        for (const Spans& s : spans_of(diff_lines(old, now))) out.push_back({c.b0 + s.old0, c.b0 + s.old1, n0 + s.new0, n0 + s.new1});
        return out;
    };
    c.ys = changes(hashes(m.yours, c.y0, c.y1), c.y0);
    c.ts = changes(hashes(m.theirs, c.t0, c.t1), c.t0);
    c.simple = apart(c);
}

GitMerge merge3(std::string_view base, std::string_view yours, std::string_view theirs) {
    GitMerge m;
    m.base = split_lines(base), m.yours = split_lines(yours), m.theirs = split_lines(theirs);
    const std::vector<u64> hb = line_hashes(base), hy = line_hashes(yours), ht = line_hashes(theirs);
    const std::vector<Spans> sy = spans_of(diff_lines(hb, hy)), st = spans_of(diff_lines(hb, ht));
    u32 pos = 0;
    i64 shy = 0, sht = 0;  // (each side's lines less the base's, before pos)
    auto same = [&](u32 upto) {
        if (upto <= pos) return;
        GitMerge::Chunk c;
        c.b0 = pos, c.b1 = upto;
        c.y0 = static_cast<u32>(pos + shy), c.y1 = static_cast<u32>(upto + shy);
        c.t0 = static_cast<u32>(pos + sht), c.t1 = static_cast<u32>(upto + sht);
        m.chunks.push_back(std::move(c));
        pos = upto;
    };
    size_t iy = 0, it = 0;
    constexpr u32 kNone = ~0u;
    while (iy < sy.size() || it < st.size()) {
        const u32 start = std::min(iy < sy.size() ? sy[iy].old0 : kNone, it < st.size() ? st[it].old0 : kNone);
        same(start);
        // The changes of either side that overlap or touch, from there.
        GitMerge::Chunk c;
        c.b0 = start;
        c.y0 = static_cast<u32>(start + shy), c.t0 = static_cast<u32>(start + sht);
        u32 b1 = start;
        for (bool grew = true; grew;) {
            grew = false;
            if (iy < sy.size() && sy[iy].old0 <= b1) {
                c.ys.push_back({sy[iy].old0, sy[iy].old1, sy[iy].new0, sy[iy].new1});
                shy += static_cast<i64>(sy[iy].new1 - sy[iy].new0) - static_cast<i64>(sy[iy].old1 - sy[iy].old0);
                b1 = std::max(b1, sy[iy++].old1), grew = true;
            }
            if (it < st.size() && st[it].old0 <= b1) {
                c.ts.push_back({st[it].old0, st[it].old1, st[it].new0, st[it].new1});
                sht += static_cast<i64>(st[it].new1 - st[it].new0) - static_cast<i64>(st[it].old1 - st[it].old0);
                b1 = std::max(b1, st[it++].old1), grew = true;
            }
        }
        c.b1 = b1;
        c.y1 = static_cast<u32>(b1 + shy), c.t1 = static_cast<u32>(b1 + sht);
        if (c.ts.empty()) {
            c.kind = GitMerge::Chunk::kYours;
        } else if (c.ys.empty()) {
            c.kind = GitMerge::Chunk::kTheirs;
        } else {
            const bool alike = c.y1 - c.y0 == c.t1 - c.t0 && std::equal(m.yours.begin() + c.y0, m.yours.begin() + c.y1, m.theirs.begin() + c.t0);
            c.kind = alike ? GitMerge::Chunk::kBoth : GitMerge::Chunk::kConflict;
            c.simple = apart(c);
        }
        if (c.kind != GitMerge::Chunk::kConflict) c.ys.clear(), c.ts.clear();
        m.chunks.push_back(std::move(c));
        pos = b1;
    }
    same(static_cast<u32>(m.base.size()));
    return m;
}

u32 GitMerge::open() const {
    u32 n = 0;
    for (const Chunk& c : chunks) n += c.kind == Chunk::kConflict && c.take == Chunk::kOpen;
    return n;
}

std::vector<std::string> GitMerge::lines_of(const Chunk& c) const {
    std::vector<std::string> out;
    auto add = [&](const std::vector<std::string>& from, u32 a, u32 b) {
        for (u32 i = a; i < b && i < from.size(); ++i) out.push_back(from[i]);
    };
    auto end_line = [&] {  // (a marker after a last line without its end goes on a line of its own)
        if (!out.empty() && !out.back().ends_with('\n')) out.back() += '\n';
    };
    switch (c.kind) {
        case Chunk::kSame: add(base, c.b0, c.b1); break;
        case Chunk::kYours:
        case Chunk::kBoth: add(yours, c.y0, c.y1); break;
        case Chunk::kTheirs: add(theirs, c.t0, c.t1); break;
        case Chunk::kConflict:
            switch (c.take) {
                case Chunk::kOpen: {
                    // (The markers' lines end as those around them do.)
                    const bool crlf = c.y1 > c.y0 ? yours[c.y0].ends_with("\r\n") : c.t1 > c.t0 && theirs[c.t0].ends_with("\r\n");
                    const char* const eol = crlf ? "\r\n" : "\n";
                    auto marker = [&](const char* mark, const std::string& name) {
                        end_line();
                        out.push_back(mark + (name.empty() ? name : " " + name) + eol);
                    };
                    marker("<<<<<<<", yours_name);
                    add(yours, c.y0, c.y1);
                    if (base_markers && !c.no_base) {
                        marker("|||||||", base_name);
                        add(base, c.b0, c.b1);
                    }
                    marker("=======", {});
                    add(theirs, c.t0, c.t1);
                    marker(">>>>>>>", theirs_name);
                    break;
                }
                case Chunk::kTakeTheirs: add(theirs, c.t0, c.t1); break;
                case Chunk::kTakeYours: add(yours, c.y0, c.y1); break;
                case Chunk::kTakeYoursTheirs:
                    add(yours, c.y0, c.y1), end_line(), add(theirs, c.t0, c.t1);
                    break;
                case Chunk::kTakeTheirsYours:
                    add(theirs, c.t0, c.t1), end_line(), add(yours, c.y0, c.y1);
                    break;
                case Chunk::kTakeEach: {  // the base, with each side's changes in their places
                    std::vector<std::pair<const Span*, bool>> all;
                    for (const Span& s : c.ys) all.emplace_back(&s, true);
                    for (const Span& s : c.ts) all.emplace_back(&s, false);
                    // (By where each starts; at one place, what is put in before what is changed.)
                    std::ranges::sort(all, [](const std::pair<const Span*, bool>& x, const std::pair<const Span*, bool>& y) {
                        const bool xi = x.first->b1 == x.first->b0, yi = y.first->b1 == y.first->b0;
                        return x.first->b0 != y.first->b0 ? x.first->b0 < y.first->b0 : xi && !yi;
                    });
                    u32 p = c.b0;
                    for (const auto& [s, mine] : all) {
                        add(base, p, s->b0);
                        add(mine ? yours : theirs, s->n0, s->n1);
                        p = std::max(p, s->b1);
                    }
                    add(base, p, c.b1);
                    break;
                }
            }
            break;
    }
    return out;
}

std::string GitMerge::result() const {
    std::string out;
    for (const Chunk& c : chunks)
        for (const std::string& l : lines_of(c)) out += l;
    return out;
}

void merge_view(const GitMerge& m, u32 cols, u32 tab_width, GitMergeView* out, bool base) {
    out->text.clear();
    out->off.clear();
    out->style.clear();
    out->chunk_of_row.clear();
    std::string& s = out->text;
    auto mark = [&](u8 st) {
        const u32 at = static_cast<u32>(s.size());
        if (!out->style.empty() && out->style.back() == st) return;
        if (!out->off.empty() && out->off.back() == at) {
            out->style.back() = st;
            if (out->style.size() >= 2 && out->style[out->style.size() - 2] == st) out->off.pop_back(), out->style.pop_back();
            return;
        }
        out->off.push_back(at);
        out->style.push_back(st);
    };
    const u32 columns = base ? 4 : 3, rules = 3 * (columns - 1);
    const u32 w = std::max<u32>(12, cols > rules ? (cols - rules) / columns : 0);
    // A line as the rows of a column w wide (each padded to it but the last
    // column's), and where each starts in its side's code.
    out->codes.assign(columns, {});
    out->runs.clear();
    struct Row {
        std::string text;
        u32 code = 0, at = 0;
    };
    Cells cells;
    auto rows_of = [&](const std::string& line, u32 code, std::vector<Row>* rows) {
        std::string_view l = line;
        if (l.ends_with('\n')) l.remove_suffix(1);
        cells.set(l, tab_width);
        std::string& side = out->codes[code].text;
        const u32 from = static_cast<u32>(side.size());
        side += cells.text;
        side += '\n';
        Row row{{}, code, from};
        u32 used = 0;
        for (const Cells::Ch& ch : cells.ch) {
            if (used + ch.w > w) {
                const u32 next = row.at + static_cast<u32>(row.text.size());
                rows->push_back(std::move(row));
                row = Row{{}, code, next};
                used = 0;
            }
            row.text.append(cells.text, ch.b0, ch.b1 - ch.b0);
            used += ch.w;
        }
        rows->push_back(std::move(row));
    };
    auto width = [](std::string_view r) {
        u32 n = 0;
        const u8* p = reinterpret_cast<const u8*>(r.data());
        for (size_t i = 0; i < r.size();) {
            const Decoded d = decode_utf8(p + i, r.size() - i);
            n += cp_width(d.cp);
            i += d.len;
        }
        return n;
    };
    auto cell = [&](const std::string& r, u8 st, bool pad, const Row* from = nullptr) {
        mark(st);
        if (from && !r.empty()) out->runs.push_back({static_cast<u32>(s.size()), static_cast<u32>(r.size()), from->code, from->at});
        s += r;
        if (pad) {
            mark(0);
            const u32 n = width(r);
            s.append(n < w ? w - n : 0, ' ');
        }
    };
    // (With what the side is, where that is known, as much of it as there is room for.)
    auto title = [&](std::string t, const std::string& is, bool pad) {
        if (!is.empty()) t += ": " + is;
        if (width(t) > w) {
            u32 n = 0;
            size_t end = 0;
            const u8* p = reinterpret_cast<const u8*>(t.data());
            while (end < t.size()) {
                const Decoded d = decode_utf8(p + end, t.size() - end);
                if (n + cp_width(d.cp) >= w) break;
                n += cp_width(d.cp);
                end += d.len;
            }
            t = t.substr(0, end) + "\xE2\x80\xA6";
        }
        cell(t, 3, pad);
    };
    if (base) title("Common ancestor", {}, true), mark(4), s += " │ ";
    title("Theirs", m.theirs_is, true), mark(4), s += " │ ", title("Result", {}, true), mark(4), s += " │ ", title("Yours", m.yours_is, false);
    s += '\n';
    out->chunk_of_row.push_back(~0u);
    using C = GitMerge::Chunk;
    for (u32 k = 0; k < m.chunks.size(); ++k) {
        const C& c = m.chunks[k];
        std::vector<Row> old, left, mid, right;
        if (base)
            for (u32 i = c.b0; i < c.b1; ++i) rows_of(m.base[i], 3, &old);
        for (u32 i = c.t0; i < c.t1; ++i) rows_of(m.theirs[i], 0, &left);
        for (const std::string& l : m.lines_of(c)) rows_of(l, 1, &mid);
        for (u32 i = c.y0; i < c.y1; ++i) rows_of(m.yours[i], 2, &right);
        u8 sl = 0, sm = 0, sr = 0;
        switch (c.kind) {
            case C::kSame: break;
            case C::kYours: sl = 4, sm = 1, sr = 1; break;
            case C::kTheirs: sl = 1, sm = 1, sr = 4; break;
            case C::kBoth: sl = sm = sr = 1; break;
            case C::kConflict:
                switch (c.take) {
                    case C::kOpen: sl = sm = sr = 2; break;
                    case C::kTakeTheirs: sl = 1, sm = 1, sr = 4; break;
                    case C::kTakeYours: sl = 4, sm = 1, sr = 1; break;
                    default: sl = sm = sr = 1; break;
                }
                break;
        }
        // (The ancestor's lines plain where they are read to settle a conflict, muted where the result has others.)
        const u8 so = c.kind == C::kSame || (c.kind == C::kConflict && c.take == C::kOpen) ? 0 : 4;
        const size_t n = std::max({old.size(), left.size(), mid.size(), right.size(), size_t{1}});
        static const std::string none;
        for (size_t r = 0; r < n; ++r) {
            if (base) {
                if (c.no_base && r == 0) cell("(not in markers)", 4, true);
                else cell(r < old.size() ? old[r].text : none, so, true, r < old.size() ? &old[r] : nullptr);
                mark(4), s += " │ ";
            }
            cell(r < left.size() ? left[r].text : none, sl, true, r < left.size() ? &left[r] : nullptr);
            mark(4), s += " │ ";
            cell(r < mid.size() ? mid[r].text : none, sm, true, r < mid.size() ? &mid[r] : nullptr);
            mark(4), s += " │ ";
            cell(r < right.size() ? right[r].text : none, sr, false, r < right.size() ? &right[r] : nullptr);
            s += '\n';
            out->chunk_of_row.push_back(k);
        }
    }
}

void diff_view(std::string_view text, const GitDiff& diff, u32 cols, u32 tab_width, GitDiffView* out) {
    out->text.clear();
    out->off.clear();
    out->style.clear();
    out->left.clear();
    out->right.clear();
    out->cols = cols;
    out->codes.clear();
    out->runs.clear();
    std::string& s = out->text;
    // Each file's code, as it was and as it is: the file a hunk is of (its
    // header's "+++ b/..." line, or "--- a/..." for one taken away), and
    // the two codes of it.
    u32 file_head = ~0u, old_code = 0, new_code = 0;
    auto file_of = [&](const GitDiff::Hunk& hk) {
        if (hk.head0 == file_head) return;
        file_head = hk.head0;
        std::string path;
        for (u32 i = hk.head0; i < hk.head1; ++i) {
            std::string_view l = line_of(text, diff, i);
            if (l.ends_with('\r')) l.remove_suffix(1);
            if (l.starts_with("+++ ") && l != "+++ /dev/null") path = l.substr(l.starts_with("+++ b/") ? 6 : 4);
            else if (l.starts_with("--- ") && path.empty() && l != "--- /dev/null") path = l.substr(l.starts_with("--- a/") ? 6 : 4);
        }
        old_code = static_cast<u32>(out->codes.size());
        new_code = old_code + 1;
        out->codes.push_back({path, {}});
        out->codes.push_back({path, {}});
    };
    // Bytes of the tab's text from `out_at` on, which are `piece`, as the next of a code's.
    auto code_run = [&](u32 code, u32 out_at, std::string_view piece, bool line_end) {
        std::string& t = out->codes[code].text;
        if (!piece.empty()) out->runs.push_back({out_at, static_cast<u32>(piece.size()), code, static_cast<u32>(t.size())});
        t += piece;
        if (line_end) t += '\n';
    };
    auto mark = [&](u8 st) {
        const u32 at = static_cast<u32>(s.size());
        if (!out->style.empty() && out->style.back() == st) return;
        if (!out->off.empty() && out->off.back() == at) {
            out->style.back() = st;
            if (out->style.size() >= 2 && out->style[out->style.size() - 2] == st) out->off.pop_back(), out->style.pop_back();
            return;
        }
        out->off.push_back(at);
        out->style.push_back(st);
    };
    const u32 n = diff.lines();
    if (cols == 0) {  // one column: the diff as it is, coloured line by line
        s.assign(text);
        size_t h = 0;
        for (u32 i = 0; i < n; ++i) {
            while (h < diff.hunks.size() && diff.hunks[h].last <= i) ++h;
            const bool in = h < diff.hunks.size() && diff.hunks[h].first < i;
            const u32 at = static_cast<u32>(diff.line_off[i]);
            const std::string_view l = line_of(text, diff, i);
            const u8 st = diff_style(l, in);
            if (out->style.empty() || out->style.back() != st) out->off.push_back(at), out->style.push_back(st);
            if (in && !l.empty() && (l[0] == ' ' || l[0] == '+' || l[0] == '-')) {  // (a line of code: as it was, as it is, or both)
                file_of(diff.hunks[h]);
                std::string_view body = l.substr(1);
                if (body.ends_with('\r')) body.remove_suffix(1);
                if (l[0] != '+') code_run(old_code, at + 1, body, true);
                if (l[0] != '-') code_run(new_code, at + 1, body, true);
            }
        }
        return;
    }

    // Two columns: the old text's line numbers and lines on the left, the
    // new text's on the right, each column as wide as half the room, and
    // lines too long for it carried on in the rows below.
    u32 most = 1;
    for (const GitDiff::Hunk& h : diff.hunks) most = std::max({most, h.old_start + h.old_count, h.new_start + h.new_count});
    u32 numw = 1;
    for (u32 k = most; k >= 10; k /= 10) ++numw;
    numw = std::max<u32>(numw, 3);
    const u32 w = std::max<u32>(20, cols > 2 * numw + 5 ? (cols - 2 * numw - 5) / 2 : 0);
    auto full = [&](u32 i, u8 st) {  // a line across the whole width
        mark(st);
        s.append(line_of(text, diff, i)).push_back('\n');
        out->left.push_back(i);
        out->right.push_back(i);
    };
    auto number = [&](u32 k, bool show) {
        mark(4);
        std::string d = show ? std::to_string(k) : std::string();
        s.append(numw > d.size() ? numw - d.size() : 0, ' ').append(d).push_back(' ');
    };
    Cells a, b;
    // A line of each text beside each other (either may be missing): `ai`
    // and `bi` their lines in the diff, `ak` and `bk` their numbers; `sa`
    // and `sb` their colours, and those of what stayed the same within them.
    auto beside = [&](u32 ai, u32 bi, u32 ak, u32 bk, u8 sa, u8 sb, u8 same_a, u8 same_b) {
        const bool has_a = ai != ~0u, has_b = bi != ~0u;
        size_t ka = 0, kb = 0;  // the next character of each
        bool first = true;
        // (Each side's line, the next in its code; where it starts there.)
        const u32 a_at = has_a ? static_cast<u32>(out->codes[old_code].text.size()) : 0, b_at = has_b ? static_cast<u32>(out->codes[new_code].text.size()) : 0;
        if (has_a) out->codes[old_code].text.append(a.text).push_back('\n');
        if (has_b) out->codes[new_code].text.append(b.text).push_back('\n');
        auto run = [&](u32 code, u32 base, u32 from, u32 out_at) {
            if (s.size() > out_at) out->runs.push_back({out_at, static_cast<u32>(s.size() - out_at), code, base + from});
        };
        while (first || ka < a.ch.size() || kb < b.ch.size()) {
            number(ak, has_a && first);
            u32 used = 0;
            u32 out_at = static_cast<u32>(s.size()), from = ka < a.ch.size() ? a.ch[ka].b0 : 0;
            if (has_a)
                for (; ka < a.ch.size() && used + a.ch[ka].w <= w; ++ka) {
                    mark(a.ch[ka].changed ? sa : same_a);
                    s.append(std::string_view(a.text).substr(a.ch[ka].b0, a.ch[ka].b1 - a.ch[ka].b0));
                    used += a.ch[ka].w;
                }
            if (has_a) run(old_code, a_at, from, out_at);
            mark(0);
            s.append(w - used + 1, ' ');
            mark(4);
            s.append("\xE2\x94\x82 ");  // a line down between the two
            number(bk, has_b && first);
            used = 0;
            out_at = static_cast<u32>(s.size()), from = kb < b.ch.size() ? b.ch[kb].b0 : 0;
            if (has_b)
                for (; kb < b.ch.size() && used + b.ch[kb].w <= w; ++kb) {
                    mark(b.ch[kb].changed ? sb : same_b);
                    s.append(std::string_view(b.text).substr(b.ch[kb].b0, b.ch[kb].b1 - b.ch[kb].b0));
                    used += b.ch[kb].w;
                }
            if (has_b) run(new_code, b_at, from, out_at);
            mark(0);
            s.push_back('\n');
            out->left.push_back(ai);
            out->right.push_back(bi);
            first = false;
            if (!has_a) ka = a.ch.size();
            if (!has_b) kb = b.ch.size();
        }
    };
    auto body = [&](u32 i) { return line_of(text, diff, i).substr(1); };
    size_t h = 0;
    for (u32 i = 0; i < n;) {
        if (h >= diff.hunks.size() || i < diff.hunks[h].first) {
            full(i, diff_style(line_of(text, diff, i), false));
            ++i;
            continue;
        }
        const GitDiff::Hunk& hk = diff.hunks[h++];
        file_of(hk);
        full(i, 3);
        u32 ok = hk.old_start, nk = hk.new_start;
        std::vector<u32> minus, plus;
        // Lines taken away and the lines put in their place, paired off.
        auto flush = [&] {
            for (size_t k = 0; k < std::max(minus.size(), plus.size()); ++k) {
                const u32 ai = k < minus.size() ? minus[k] : ~0u, bi = k < plus.size() ? plus[k] : ~0u;
                a.set(ai != ~0u ? body(ai) : std::string_view{}, tab_width);
                b.set(bi != ~0u ? body(bi) : std::string_view{}, tab_width);
                const bool within = ai != ~0u && bi != ~0u && mark_changes(a, b);
                beside(ai, bi, ok, nk, 2, 1, within ? 4 : 2, within ? 4 : 1);
                if (ai != ~0u) ++ok;
                if (bi != ~0u) ++nk;
            }
            minus.clear();
            plus.clear();
        };
        for (i = hk.first + 1; i < hk.last; ++i) {
            const std::string_view l = line_of(text, diff, i);
            const char c = l.empty() ? ' ' : l[0];
            if (c == '-') {
                if (!plus.empty()) flush();
                minus.push_back(i);
            } else if (c == '+') {
                plus.push_back(i);
            } else if (c != '\\') {
                flush();
                a.set(l.empty() ? l : l.substr(1), tab_width);
                b.ch = a.ch, b.text = a.text;
                beside(i, i, ok++, nk++, 0, 0, 0, 0);
            }
        }
        flush();
        i = hk.last;
    }
}

std::string stage_lines(std::string_view head, std::string_view index, std::string_view now, u32 line0, u32 line1, bool stage) {
    const std::vector<std::string_view> idx = str_whole_lines(index), cur = str_whole_lines(now);
    const std::vector<Spans> iw = spans_of(diff_lines(hashes_of(idx), hashes_of(cur)));
    std::string out;
    if (stage) {
        // The index's lines, but where they differ from the text now in a
        // run that meets the lines asked for, the text's.
        u32 i = 0;
        for (const Spans& sp : iw) {
            if (!touches(sp.new0, sp.new1, line0, line1)) continue;
            for (; i < sp.old0; ++i) out += idx[i];
            for (u32 k = sp.new0; k < sp.new1; ++k) out += cur[k];
            i = sp.old1;
        }
        for (; i < idx.size(); ++i) out += idx[i];
        return out;
    }
    // Where those lines are in the index (they are staged, so the same there),
    // and then the index's lines, but where they differ from the committed
    // text in a run that meets those, the committed text's.
    auto in_index = [&](u32 line) {
        i64 shift = 0;
        for (const Spans& sp : iw) {
            if (line < sp.new0) break;
            if (line < sp.new1) return sp.old0 + std::min(line - sp.new0, sp.old1 - sp.old0);
            shift = static_cast<i64>(sp.new1) - static_cast<i64>(sp.old1);
        }
        return static_cast<u32>(std::max<i64>(0, static_cast<i64>(line) - shift));
    };
    const u32 i0 = in_index(line0), i1 = std::max(i0, in_index(line1));
    const std::vector<std::string_view> old = str_whole_lines(head);
    u32 i = 0;
    for (const Spans& sp : spans_of(diff_lines(hashes_of(old), hashes_of(idx)))) {
        if (!touches(sp.new0, sp.new1, i0, i1)) continue;
        for (; i < sp.new0; ++i) out += idx[i];
        for (u32 k = sp.old0; k < sp.old1; ++k) out += old[k];
        i = sp.new1;
    }
    for (; i < idx.size(); ++i) out += idx[i];
    return out;
}

// ---------------------------------------------------------------- git in a folder not trusted

namespace {

std::mutex g_trust_mu;
std::function<bool(const std::string&)> g_held_back;  // (g_trust_mu)

// A setting the folder's own configuration may set that runs a program
// (git-config(1)), and what it is set back to with no value of the user's:
// "" for none (an empty command, which git runs nothing for), or a value
// of git's own. Key: as `git config --list` prints it (its section and
// name lower case, a subsection as written).
bool runs_a_program(const std::string& key, std::string* none) {
    const size_t dot = key.find('.'), last = key.rfind('.');
    if (dot == std::string::npos) return false;
    const std::string section = key.substr(0, dot), name = key.substr(last + 1);
    const bool sub = last != dot;  // (section.subsection.name)
    *none = {};
    if (section == "core" && !sub) {
        // (core.fsmonitor and core.hooksPath: off always, git_guard_words.)
        if (name == "pager") return *none = "cat", true;
        if (name == "editor") return *none = "true", true;
        if (name == "sshcommand") return *none = "ssh", true;
        return name == "askpass" || name == "gitproxy" || name == "alternaterefscommand";
    }
    if (section == "sequence" && !sub && name == "editor") return *none = "true", true;
    if (section == "diff") return sub ? name == "command" || name == "textconv" : name == "external";
    if (section == "merge") return sub && name == "driver";
    if (section == "filter") {
        if (sub && name == "required") return *none = "false", true;
        return sub && (name == "clean" || name == "smudge" || name == "process");
    }
    if (section == "credential") return name == "helper";
    if (section == "gpg") return name == "program" || name == "defaultkeycommand";
    // (remote.NAME.vcs: git-remote-VCS is run in place of git's own way there. With
    // none git has no helper to run, and the fetch fails: nothing takes the setting back.)
    if (section == "remote") return sub && (name == "uploadpack" || name == "receivepack" || name == "vcs");
    // (sendemail.IDENTITY.* too. A server's name may be a program's path; with
    // none, or with a program that fails, no mail goes.)
    if (section == "sendemail") {
        if (name == "sendmailcmd") return *none = "false", true;
        if (name == "tocmd" || name == "cccmd" || name == "headercmd") return *none = "true", true;
        return name == "smtpserver";
    }
    if (section == "submodule" && sub && name == "update") return *none = "checkout", true;
    if (section == "lfs") return sub && (name == "path" || name == "args");  // (lfs.customtransfer.<name>.path: git-lfs runs it)
    if (section == "interactive" && !sub && name == "difffilter") return true;
    if (section == "pager" || section == "alias") return false;  // (no pager is ever started; blit runs no aliases)
    if (section == "difftool" || section == "mergetool" || section == "man" || section == "browser") return sub && (name == "cmd" || name == "path");
    if (section == "web" && !sub && name == "browser") return true;
    return false;
}

}  // namespace

void git_trust_check(std::function<bool(const std::string& root)> held_back) {
    std::lock_guard l(g_trust_mu);
    g_held_back = std::move(held_back);
}

bool git_held_back(const std::string& root) {
    std::function<bool(const std::string&)> held;
    {
        std::lock_guard l(g_trust_mu);
        held = g_held_back;
    }
    return held && !root.empty() && held(root);
}

std::vector<GitSetting> git_guard_settings(std::string_view config_z) {
    // Always: fsmonitor and hooks off, and no ext:: transport (a URL that
    // runs a command).
    std::vector<GitSetting> out = {{"core.fsmonitor", "false"}, {"core.hooksPath", "/dev/null"}, {"protocol.ext.allow", "never"}};
    std::vector<std::string> own;                              // (the folder's settings that run a program, each once, in order)
    std::unordered_map<std::string, std::vector<std::string>> users;  // (the user's own values of them)
    std::vector<std::pair<std::string, std::pair<std::string, std::string>>> entries;
    for (size_t at = 0; at < config_z.size();) {
        size_t z = config_z.find('\0', at);
        if (z == std::string_view::npos) break;
        const std::string scope(config_z.substr(at, z - at));
        at = z + 1;
        z = config_z.find('\0', at);
        if (z == std::string_view::npos) z = config_z.size();
        const std::string_view entry = config_z.substr(at, z - at);
        at = z + 1;
        const size_t nl = entry.find('\n');
        entries.push_back({scope, {std::string(entry.substr(0, nl)), nl == std::string_view::npos ? std::string() : std::string(entry.substr(nl + 1))}});
    }
    for (const auto& [scope, kv] : entries) {
        std::string none;
        if (!runs_a_program(kv.first, &none)) continue;
        if (scope == "local" || scope == "worktree") {
            if (std::ranges::find(own, kv.first) == own.end()) own.push_back(kv.first);
        } else if (scope == "global" || scope == "system") {
            users[kv.first].push_back(kv.second);
        }
    }
    for (const std::string& key : own) {
        std::string none;
        runs_a_program(key, &none);
        const auto u = users.find(key);
        const bool listed = key.starts_with("credential.");  // (a list: emptied, then the user's own again)
        if (listed) {
            out.push_back({key, {}});
            if (u != users.end())
                for (const std::string& v : u->second) out.push_back({key, v});
        } else {
            out.push_back({key, u != users.end() ? u->second.back() : none});
        }
    }
    return out;
}

std::vector<std::string> git_guard_words(std::span<const GitSetting> settings, std::vector<std::string>* env) {
    std::vector<std::string> out;
    size_t n = 0;
    for (const GitSetting& s : settings) {
        if (s.key.find('=') == std::string::npos) {
            out.insert(out.end(), {"-c", s.key + "=" + s.value});
            continue;
        }
        const std::string var = "BLIT_GUARD_" + std::to_string(n++);
        out.push_back("--config-env=" + s.key + "=" + var);
        if (env) env->push_back(var + "=" + s.value);
    }
    return out;
}

// ---------------------------------------------------------------- running git

#if !defined(_WIN32)
namespace {

struct Ran {
    int code = -1;
    std::string out, err;
};

// The git running now, to stop it: a process here, or one on another
// machine (its number there, negated, and the connection to that machine).
// A stop asked for while it is still starting is carried out once it has.
// A stop sends its signal holding the lock under which the process is
// reaped and forgotten: never to another that has since been given its
// number.
struct Child {
    std::atomic<int> pid{0};
    std::atomic<bool> stopping{false};
    std::mutex mu;
    std::shared_ptr<Remote> conn;
    void stop() {
        stopping = true;
        kill_now();
    }
    void started(int p) {
        pid = p;
        if (stopping) kill_now();
    }
    void kill_now() {
        std::lock_guard lock(mu);
        const int p = pid;
        if (p > 0) ::kill(p, SIGTERM);
        else if (p < 0 && conn) conn->kill(static_cast<u32>(-p), SIGTERM);  // (sent, not waited for)
    }
};

// Feeds a program its input and collects its output and complaints, until
// it has closed both (the descriptors are non-blocking, and closed here).
void pump(int in, int out, int err, std::string_view input, Ran& r) {
    size_t sent = 0;
    bool in_open = true, out_open = true, err_open = true;
    if (input.empty()) close(in), in_open = false;
    char buf[65536];
    while (out_open || err_open) {
        pollfd fds[3] = {{in_open ? in : -1, POLLOUT, 0}, {out_open ? out : -1, POLLIN, 0}, {err_open ? err : -1, POLLIN, 0}};
        if (::poll(fds, 3, -1) < 0 && errno != EINTR) break;
        if (in_open && (fds[0].revents & (POLLOUT | POLLERR | POLLHUP))) {
            const ssize_t n = write(in, input.data() + sent, input.size() - sent);
            if (n > 0) sent += static_cast<size_t>(n);
            if (sent >= input.size() || (n < 0 && errno != EAGAIN && errno != EINTR)) close(in), in_open = false;
        }
        auto drain = [&](int fd, std::string& into, bool& open) {
            for (;;) {
                const ssize_t n = read(fd, buf, sizeof buf);
                if (n > 0) {
                    into.append(buf, static_cast<size_t>(n));
                } else if (n == 0 || (errno != EAGAIN && errno != EINTR)) {
                    close(fd);
                    open = false;
                    return;
                } else {
                    return;
                }
            }
        };
        if (out_open && (fds[1].revents & (POLLIN | POLLERR | POLLHUP))) drain(out, r.out, out_open);
        if (err_open && (fds[2].revents & (POLLIN | POLLERR | POLLHUP))) drain(err, r.err, err_open);
    }
    if (in_open) close(in);
    if (out_open) close(out);
    if (err_open) close(err);
}

std::vector<GitSetting> guard_settings_for(const std::string& program, const std::string& root);

// The words of every git blit runs, here or on another machine: the
// program, the options all of them get, in a folder not trusted what keeps
// its own settings from running anything (guard: git_guard_words), the
// repository (-C), then its own arguments. (One place for what every git
// is given.)
std::vector<std::string> git_words(const std::string& program, const std::string& root, const std::vector<std::string>& args, std::vector<std::string> guard = {}) {
    std::vector<std::string> words = {program, "--no-pager", "-c", "core.quotepath=off", "-c", "color.ui=false"};
    for (std::string& w : guard) words.push_back(std::move(w));
    if (!root.empty()) {
        words.push_back("-C");
        words.push_back(root);
    }
    words.insert(words.end(), args.begin(), args.end());
    return words;
}

// And what it has in its environment besides the editor's own: never stop
// to ask at a terminal that is not there, never start an editor or a pager,
// and leave the index's lock alone when only looking (a refresh asked for
// by hand refreshes the index, on the thread of actions: Git::refresh).
// What it says in its own English, whatever the person's language: a push
// turned down, a merge with changes in its way are known by their words
// (GitPanel::take_action). LANGUAGE alone: the locale still says how the
// bytes of a name or a message are read.
std::vector<std::string> git_env() { return {"GIT_TERMINAL_PROMPT=0", "GIT_OPTIONAL_LOCKS=0", "GIT_EDITOR=true", "GIT_PAGER=cat", "LANGUAGE=C"}; }

// A program run on another machine (root is "ssh://host/path"), by blit's
// agent there, in that folder.
Ran run_words_remote(Child& child, const std::shared_ptr<Remote>& conn, const std::string& root, const std::string& there, const std::vector<std::string>& words,
                     const std::vector<std::string>& ours, std::string_view input) {
    Ran r;
    RemoteProc p;
    if (!conn->spawn(words, there, ours, &p, &r.err)) return r;
    {
        std::lock_guard lock(child.mu);
        child.conn = conn;
    }
    child.started(-static_cast<int>(p.id));
    for (const int fd : {p.in, p.out, p.err}) fcntl(fd, F_SETFL, fcntl(fd, F_GETFL) | O_NONBLOCK);
    pump(p.in, p.out, p.err, input, r);
    r.code = conn->wait(p.id);
    {
        std::lock_guard lock(child.mu);
        child.pid = 0;
    }
    if (r.code < 0) {
        r.code = 128;
        if (r.err.empty()) r.err = remote_error(root);
    }
    return r;
}

// Runs a program here (its words, and what it has in its environment
// besides blit's own) and waits for it. Its output and its complaints are
// collected together as they come (one at a time would let the other's
// pipe fill up).
Ran run_words(Child& child, std::vector<std::string> words, const std::string& cwd, const std::vector<std::string>& ours, std::string_view input) {
    Ran r;
    const std::string name = words[0].substr(words[0].rfind('/') + 1);
    std::vector<std::string> env;
    for (char** e = environ; e && *e; ++e) {
        const std::string_view var(*e);
        bool replaced = false;
        for (const std::string& o : ours) replaced |= var.starts_with(std::string_view(o).substr(0, o.find('=') + 1));
        if (!replaced) env.emplace_back(var);
    }
    for (const std::string& o : ours) env.push_back(o);
    // A password or passphrase git (or the ssh it runs) wants is asked in
    // blit's box, there being no terminal for it: blit as the askpass
    // (remote.askpass), where none of the user's own is set.
    for (std::string& v : askpass_env()) {
        const std::string_view var = std::string_view(v).substr(0, v.find('=') + 1);
        if (var != "BLIT_ASKPASS_SOCKET=" && std::ranges::any_of(env, [&](const std::string& e) { return e.starts_with(var); })) continue;
        env.push_back(std::move(v));
    }
    // (Nothing else this process has open goes into git: not the pipes of
    // another program being started at the same time on another thread,
    // whose reader would then wait for git to end, and git for it.)
    ProcessSpec spec;
    spec.argv = std::move(words);
    spec.cwd = cwd;
    spec.env = &env;
    spec.in = spec.out = spec.err = Stdio::kPipe;
    Process p;
    if (std::string why; !process_start(spec, &p, &why)) {
        r.err = "cannot run " + name + ": " + why;
        return r;
    }
    for (const int fd : {p.in, p.out, p.err}) fcntl(fd, F_SETFL, fcntl(fd, F_GETFL) | O_NONBLOCK);
    const pid_t pid = p.pid;
    child.started(pid);
    pump(p.in, p.out, p.err, input, r);
    int status = 0;
    // Waited for without letting go of it, so that a stop can still signal
    // it; then reaped, and forgotten, under the lock a stop takes.
    siginfo_t info{};
    while (waitid(P_PID, static_cast<id_t>(pid), &info, WEXITED | WNOWAIT) < 0 && errno == EINTR) {}
    {
        std::lock_guard lock(child.mu);
        while (waitpid(pid, &status, 0) < 0 && errno == EINTR) {}
        child.pid = 0;
    }
    r.code = WIFEXITED(status) ? WEXITSTATUS(status) : 128;
    return r;
}

// Runs git and waits for it: here, or on the machine the repository is on
// (guarded: with git_guard's words where the folder is not trusted; more: in
// its environment besides git_env's).
Ran run_git(Child& child, const std::string& program, const std::string& root, const std::vector<std::string>& args,
            std::string_view input, bool guarded = true, const std::vector<std::string>& more = {}) {
    std::vector<std::string> env = git_env();
    env.insert(env.end(), more.begin(), more.end());
    std::vector<std::string> guard;
    if (guarded && !root.empty()) guard = git_guard_words(guard_settings_for(is_remote(root) ? "git" : program, root), &env);
    if (is_remote(root)) {
        std::string there;
        const std::shared_ptr<Remote> conn = remote_for(root, &there, kRemoteWaitMs);
        if (!conn) {
            Ran r;
            r.err = remote_error(root);
            return r;
        }
        return run_words_remote(child, conn, root, there, git_words("git", there, args, std::move(guard)), env, input);
    }
    return run_words(child, git_words(program, root, args, std::move(guard)), {}, env, input);
}

// Those settings as git's environment (GIT_CONFIG_COUNT, git 2.31 and
// later), for the git a program runs; numbered from `first`, after settings
// it is given so already.
std::vector<std::string> guard_env(std::span<const GitSetting> guard, size_t first = 0) {
    std::vector<std::string> env;
    size_t n = first;
    for (const GitSetting& s : guard) {
        env.push_back("GIT_CONFIG_KEY_" + std::to_string(n) + "=" + s.key);
        env.push_back("GIT_CONFIG_VALUE_" + std::to_string(n) + "=" + s.value);
        ++n;
    }
    if (n > first) env.push_back("GIT_CONFIG_COUNT=" + std::to_string(n));
    return env;
}

// Runs jj (jj.hpp) in the repository `root` and waits for it, likewise. The
// git it runs itself for a server is kept to the same rules as blit's own:
// git's environment, and in a folder not trusted git_guard's settings (by
// GIT_CONFIG_COUNT, there being no words of git's to put them in).
// (`gitdir`: the git repository jj keeps its commits in.)
Ran run_jj(Child& child, const std::string& program, const std::string& root, const std::string& gitdir, const std::vector<std::string>& args, std::string_view input = {}) {
    const bool held_back = git_held_back(root);
    std::vector<std::string> env = git_env();
    env.insert(env.end(), {"JJ_EDITOR=true", "PAGER=cat"});
    if (held_back) {
        const std::string git = is_remote(root) ? std::string() : Lsp::find_program("git");
        const std::vector<GitSetting> guard = git.empty() ? git_guard_settings({}) : guard_settings_for(git, gitdir.empty() ? root : gitdir);
        for (std::string& v : guard_env(guard)) env.push_back(std::move(v));
    }
    if (is_remote(root)) {
        std::string there;
        const std::shared_ptr<Remote> conn = remote_for(root, &there, kRemoteWaitMs);
        if (!conn) {
            Ran r;
            r.err = remote_error(root);
            return r;
        }
        return run_words_remote(child, conn, root, there, jj_words("jj", args, held_back), env, input);
    }
    return run_words(child, jj_words(program, args, held_back), root, env, input);
}

// The folder's settings as git there gives them, each with its scope:
// asked of git 2.26 and later's --show-scope, else (an older git) of the
// repository's own file alone, its entries taken as the folder's. Kept a
// little while, and for a folder here until its .git or .git/config changes.
std::vector<GitSetting> guard_settings_for(const std::string& program, const std::string& root) {
    if (!git_held_back(root)) return {};
    struct Kept {
        std::chrono::steady_clock::time_point at;
        std::string stamp;
        std::vector<GitSetting> settings;
    };
    static std::mutex mu;
    static std::unordered_map<std::string, Kept> kept;
    std::string stamp;
    if (!is_remote(root))
        for (const std::string& f : {root + "/.git", root + "/.git/config"}) {
            struct stat st;
            if (::stat(f.c_str(), &st) == 0) stamp += std::to_string(mtime_ns(st)) + ":" + std::to_string(static_cast<long long>(st.st_size)) + ";";
        }
    const auto now = std::chrono::steady_clock::now();
    {
        std::lock_guard l(mu);
        if (const auto it = kept.find(root); it != kept.end() && it->second.stamp == stamp && now - it->second.at < std::chrono::seconds(30)) return it->second.settings;
    }
    Child child;
    Ran r = run_git(child, program, root, {"config", "--list", "--show-scope", "-z"}, {}, false);
    std::string listed = r.code == 0 ? r.out : std::string();
    if (r.code != 0) {
        Child old;
        const Ran o = run_git(old, program, root, {"config", "--local", "--includes", "--list", "-z"}, {}, false);
        for (size_t at = 0; o.code == 0 && at < o.out.size();) {
            size_t z = o.out.find('\0', at);
            if (z == std::string::npos) z = o.out.size();
            listed += std::string("local") + '\0' + o.out.substr(at, z - at) + '\0';
            at = z + 1;
        }
    }
    std::vector<GitSetting> settings = git_guard_settings(listed);
    std::lock_guard l(mu);
    if (kept.size() > 64) kept.clear();
    kept[root] = {now, stamp, settings};
    return settings;
}

// The log a status lists: how many commits at first (History asks for more
// as it is scrolled to its end: Git::log_more), and each one's fields
// (parse_log).
constexpr u32 kLogFirst = 100;
const char* const kLogFormat = "--format=%h%x1f%an%x1f%ar%x1f%s%x1f%H%x1f%P%x1f%D%x1f%ct";

// A small file's text (here, or on the machine the repository is on).
bool read_small(const std::string& path, std::string* out) {
    out->clear();
    if (is_remote(path)) {
        std::string there;
        const std::shared_ptr<Remote> r = remote_for(path, &there, kRemoteWaitMs);
        return r && r->read(there, 1u << 20, out) == 0;
    }
    FILE* f = std::fopen(path.c_str(), "rb");
    if (!f) return false;
    char buf[8192];
    size_t n;
    while ((n = std::fread(buf, 1, sizeof buf, f)) > 0 && out->size() < (1u << 20)) out->append(buf, n);
    std::fclose(f);
    return true;
}

bool exists(const std::string& path) {
    if (is_remote(path)) {
        std::string there;
        RemoteStat st;
        const std::shared_ptr<Remote> r = remote_for(path, &there, kRemoteWaitMs);
        return r && r->stat(there, &st) && st.kind != 0;
    }
    struct stat sb;
    return ::stat(path.c_str(), &sb) == 0;
}

// What says a file or folder has changed since it was last looked at: its
// size and time ("-" when it is not there; "?" when that cannot be told).
std::string stamp(const std::string& path) {
    if (is_remote(path)) {
        std::string there;
        RemoteStat st;
        const std::shared_ptr<Remote> r = remote_for(path, &there, kRemoteWaitMs);
        if (!r || !r->stat(there, &st)) return "?";
        return st.kind == 0 ? std::string("-") : std::to_string(st.size) + "." + std::to_string(st.modified_ns);
    }
    struct stat sb;
    if (::stat(path.c_str(), &sb) != 0) return "-";
    const i64 ns = mtime_ns(sb);
    return std::to_string(sb.st_size) + "." + std::to_string(ns) + "." + std::to_string(sb.st_ino);
}

std::string trimmed(std::string s) { return std::string(str_trim_right(s, " \r\n")); }

// The git repository a Jujutsu one keeps its commits in: .jj/repo is the
// repository's folder, or in a second workspace a file that names it;
// store/git_target there names git's, from the store ("": none found).
std::string jj_git_dir(const std::string& root) {
    std::string repo = root + "/.jj/repo", text, host, there;
    const bool remote = split_remote(root, &host, &there);
    const auto from = [&](const std::string& folder, const std::string& path) {
        return path.starts_with('/') ? (remote ? remote_path(host, path) : path) : folder + "/" + path;
    };
    if (!exists(repo + "/store") && read_small(repo, &text) && !text.empty()) repo = from(root + "/.jj", trimmed(text));
    return read_small(repo + "/store/git_target", &text) && !text.empty() ? from(repo + "/store", trimmed(text)) : std::string();
}

std::string joined(std::span<const Piece> pieces) {
    std::string s;
    size_t total = 0;
    for (const Piece& p : pieces) total += p.len;
    s.reserve(total);
    for (const Piece& p : pieces) s.append(p.p, p.len);
    return s;
}

std::string parent_dir(const std::string& path) { return std::string(path.rfind('/') == 0 ? std::string_view() : path_dir(path)); }

// The records of a status (porcelain v2, -z) about submodules: when they
// change, the submodules' own status is worth reading again.
std::string submodule_records(std::string_view z) {
    std::string out;
    while (!z.empty()) {
        const size_t nul = z.find('\0');
        const std::string_view rec = z.substr(0, nul);
        z = nul == std::string_view::npos ? std::string_view{} : z.substr(nul + 1);
        // ("1 XY sub ...": the third field starts with S for a submodule.)
        if ((rec.starts_with("1 ") || rec.starts_with("2 ") || rec.starts_with("u ")) && rec.size() > 5 && rec[5] == 'S') out.append(rec).push_back('\n');
    }
    return out;
}

// Git's commands that go to a server (and may wait on it, or on a
// password): run on the thread of actions, not the one that reads.
bool goes_out(const std::vector<std::string>& args) {
    for (const std::string& a : args) {
        if (a.starts_with("-c") || a.find('=') != std::string::npos) continue;  // (an option before the command, or its value)
        return a == "fetch" || a == "pull" || a == "push" || a == "clone" || a == "ls-remote" || a == "remote" || a == "submodule" || a == "send-email";
    }
    return false;
}

}  // namespace
#endif

GitRan git_ran(const std::string& root, const std::vector<std::string>& args, std::string_view input, std::stop_token stop) {
#if !defined(_WIN32)
    Child child;
    const std::stop_callback ends(stop, [&] { child.stop(); });
    const std::string git = is_remote(root) ? std::string("git") : Lsp::find_program("git");
    if (git.empty()) return {127, {}, not_installed("git", {})};
    // (A Jujutsu repository with no .git of its own: the one it keeps its commits in.)
    std::string in = root;
    if (!exists(root + "/.git"))
        if (std::string kept = jj_git_dir(root); !kept.empty()) in = std::move(kept);
    Ran r = run_git(child, git, in, args, input);
    return {r.code, std::move(r.out), std::move(r.err)};
#else
    return (void)root, (void)args, (void)input, (void)stop, GitRan{};
#endif
}

namespace {

// What keeps a folder's own settings from running anything (none where it is trusted).
std::vector<GitSetting> guard_of(const std::string& program, const std::string& root) {
#if !defined(_WIN32)
    if (!git_held_back(root)) return {};
    if (is_remote(root)) return git_guard_settings({});
    const std::string git = program.find('/') != std::string::npos ? program : Lsp::find_program(program.empty() ? "git" : program);
    return git.empty() ? git_guard_settings({}) : guard_settings_for(git, root);
#else
    return (void)program, (void)root, std::vector<GitSetting>{};
#endif
}

}  // namespace

std::string git_guard_sh(const std::string& root) {
    std::string env;
    int n = 0;
    for (const GitSetting& s : guard_of("git", root)) {
        env += " GIT_CONFIG_KEY_" + std::to_string(n) + "=" + sh_quote(s.key) + " GIT_CONFIG_VALUE_" + std::to_string(n) + "=" + sh_quote(s.value);
        ++n;
    }
    return n ? "export GIT_CONFIG_COUNT=" + std::to_string(n) + env + "; " : std::string();
}

std::vector<std::string> git_guard(const std::string& program, const std::string& root) { return git_guard_words(guard_of(program, root)); }

std::string path_for_repo(const std::string& root, const std::string& path) {
    std::string rh, rt, ph, pt;
    const bool rr = split_remote(root, &rh, &rt), pr = split_remote(path, &ph, &pt);
    if (rr != pr || (rr && rh != ph)) return {};
    return rr ? pt : path;
}

std::string path_in_repo(const std::string& root, std::string full) {
    char real[PATH_MAX];
    if (!is_remote(full) && ::realpath(full.c_str(), real)) full = real;
    if (root.empty() || !full.starts_with(root + "/")) return {};
    return full.substr(root.size() + 1);
}

bool merge_file_read(const std::string& path, std::string* text, std::string* why) {
    text->clear();
    if (is_remote(path)) {  // (not there by that machine's own word: one that does not answer is not taken so)
        std::string there;
        RemoteStat st;
        if (const std::shared_ptr<Remote> r = remote_for(path, &there); r && r->stat(there, &st) && st.kind == 0) return true;
    } else {
        struct stat st;
        if (path.starts_with("/dev/") || (::stat(path.c_str(), &st) != 0 && (errno == ENOENT || errno == ENOTDIR))) return true;
    }
    return fs_read_whole(path, text, why, 256u << 20, {});
}

u8 merge_as_text(std::string* file, std::initializer_list<std::string*> versions) {
    Encoding e = encoding_of(*file);
    if (e == Encoding::kUtf8 && std::ranges::none_of(*file, [](char c) { return static_cast<unsigned char>(c) >= 0x80; }))
        for (const std::string* v : versions)
            if (e == Encoding::kUtf8) e = encoding_of(*v);
    // (Latin-1, and a version has a curly quote: Windows-1252, the same but for those.)
    if (e == Encoding::kLatin1 && std::ranges::any_of(versions, [](const std::string* v) { return encoding_of(*v) == Encoding::kWindows1252; }) &&
        std::ranges::none_of(*file, [](char c) { return static_cast<unsigned char>(c) - 0x80u < 32; }))
        e = Encoding::kWindows1252;
    if (std::string text; e != Encoding::kUtf8) {
        if (!encoding_decode(*file, e, &text)) return static_cast<u8>(Encoding::kUtf8);  // (not that after all: all as their bytes are)
        *file = std::move(text);
    }
    for (std::string* v : versions) *v = encoding_text(*v, e);
    return static_cast<u8>(e);
}

std::string git_pathspec(const std::string& path) {
    return path.starts_with(':') || path.find_first_of("*?[\\") != std::string::npos ? ":(literal)" + path : path;
}

std::string git_folder(const std::vector<std::string>& argv, const std::string& folder) {
    std::string at = folder;
    for (size_t i = 1; i + 1 < argv.size() && argv[i].starts_with('-'); ++i) {
        if (argv[i] == "-C") {
            const std::string& to = argv[++i];
            if (to.empty()) continue;
            std::string host, there;
            if (!split_remote(at, &host, &there)) there = at;
            there = to[0] == '/' ? to : there + "/" + to;
            at = (host.empty() ? std::string() : remote_prefix(host)) + there;
        } else if (argv[i] == "-c" || argv[i] == "--git-dir" || argv[i] == "--work-tree" || argv[i] == "--namespace" || argv[i] == "--config-env") {
            ++i;  // (its value)
        }
    }
    return at;
}

void git_guard_program(std::vector<std::string>* argv, std::vector<std::string>* env, const std::string& folder) {
#if !defined(_WIN32)
    if (argv->empty()) return;
    if (const std::string& program = argv->front(); program == "git" || program.ends_with("/git")) {
        const std::vector<std::string> guard = git_guard_words(guard_of(program, git_folder(*argv, folder)), env);
        argv->insert(argv->begin() + 1, guard.begin(), guard.end());
        return;
    }
    // (Not git itself: whatever git it runs, by git's environment, after
    // what settings the caller gave so.)
    size_t first = 0;
    constexpr std::string_view kCount = "GIT_CONFIG_COUNT=";
    for (const std::string& v : *env)
        if (v.starts_with(kCount)) std::from_chars(v.data() + kCount.size(), v.data() + v.size(), first);
    const std::vector<std::string> more = guard_env(guard_of("git", folder), first);
    if (more.empty()) return;
    std::erase_if(*env, [&](const std::string& v) { return v.starts_with(kCount); });
    env->insert(env->end(), more.begin(), more.end());
#else
    (void)argv, (void)env, (void)folder;
#endif
}

struct Git::Worker {
    struct Job {
        u32 kind = 0;
        std::vector<std::string> args;
        std::string label, input, path;             // (input: kStage, the document's text)
        u64 doc = 0, revision = 0;
        u64 generation = 0;  // (kHunks, kBlame: the snapshot's the pieces are)
        std::vector<Piece> pieces;
        std::shared_ptr<const std::string> source;  // kView: a diff to lay out again
        u32 cols = 0, tab = 4;                      // kView: how
        u32 line0 = 0, line1 = 0;                   // kStage: the lines
        bool stage = true;
        u8 encoding = 0;  // kHunks, kBlame, kStage: the encoding the document's file is in (encoding.hpp; its text is UTF-8)
        GitSteps steps;   // kSteps (stage: they change the repository)
        u32 how = 0;      // kStatus, kIndex: what else is read (Git::kRefreshIgnored, kRefreshAll)
        // The repository a command was asked of: the one the last status said
        // (`root`), or before there is one, that of the folder opened (`dir`).
        std::string root, dir;
    };
    // (kStage: staging lines of a document is an action, but its own job.
    // kIndex: the index's record of the files' sizes and times brought up
    // to date, before a status asked for by hand. kSteps: a feature's own
    // commands, one after another.)
    static constexpr u32 kStage = 100, kIndex = 101, kSteps = 102;

    // A Jujutsu repository found (jj.hpp): the jj that reads it, and the
    // git repository it keeps its commits in (whose own folder and commands
    // work beside it where it is colocated).
    struct Jujutsu {
        std::string program, gitdir;
        JjRepo repo;
    };

    // Two lanes of the job queue (jobqueue.hpp), each with its own queue of
    // git's jobs: one reads (statuses, changed lines, blame, diffs), the
    // other runs what changes the repository and what goes to a server (a
    // push, a pull, a commit and its hooks, staging lines). A push waiting
    // on a slow network or on a password in the askpass box leaves the
    // marks beside the lines, blame and the Git tab to go on; what writes
    // the index is still done one at a time. A job of the queue is posted
    // for each of git's pushed (pump), and takes the first there is.
    struct Lane {
        std::deque<Job> jobs;
        JobLane lane;
        Child child;
        std::atomic<bool> child_is_action{false};
        bool working = false;  // a job is being done
        u64 working_doc = 0;   // and it is about this document
        // While a job is about a document: the git it runs for it (the
        // committed text, the blame), which forget() stops; when its text is
        // being read, which forget() waits for (a moment: it is read into
        // memory, not waited on); and whether forget() has let go of it.
        u64 git_doc = 0, reading_doc = 0;
        bool dropped = false;
        std::string busy;  // the action under way's label
        // The repository, as found (by the reading thread), taken as each job starts.
        std::string program, root, gitdir;
        std::shared_ptr<const Jujutsu> jj;  // (null: git's)
        // The top of the repository each folder's files are in (repo_of): a
        // submodule's or a repository's nested in this one, else this one's.
        std::unordered_map<std::string, std::string> tops;
    };
    Lane reads, acts;
    std::mutex mu;
    std::condition_variable cv_idle;
    std::vector<Result> done;
    std::function<void()> notify;
    std::string dir;       // where to look for a repository; changed by open()
    bool look = false;     // dir has changed since the repository was last looked for
    bool looking = false;  // and it is being looked for now (the actions wait for it)
    std::string log_ref;   // whose commits a status lists (empty: the branch checked out)
    std::string log_text;  // and what they are searched for (empty: none)
    u32 log_most = kLogFirst;  // how many (more as History is scrolled to its end)
    std::string found_program, found_root, found_gitdir;  // the repository the reading thread found
    std::string told_root;  // the one the last status given out is of ("": none yet), which is what the user sees
    std::shared_ptr<const Jujutsu> found_jj;
    // Held while an action changes a Jujutsu repository, and while a status
    // has jj take the files into the change: of two at once each would
    // rewrite that change, and leave two of it.
    std::mutex jj_mu;
    bool stop = false;
    std::atomic<bool> stale{false};       // an action has changed the repository: the committed and staged texts kept are read again
    std::atomic<bool> ignore_revs{true};  // blame passes over the commits .git-blame-ignore-revs names (git.blame_ignore_revs)

    // The reading thread's own.
    std::string program, head, head_message;
    std::string origin;     // where origin is (its URL), read as the repository is found
    std::string commondir;  // the repository's own folder (a linked working tree's gitdir is one of its)
    std::string missing;    // (git is not installed where the folder is: said)
    std::string notice;     // (a Jujutsu repository shown as git sees it: why)
    JjRead jj_last;         // what a Jujutsu repository was last read as, and what was asked
    JjAsk jj_asked;
    // The committed text of files compared so far, as line hashes (and the
    // text itself); a null entry is a file with no committed version. And
    // the same of what is staged of them (read again whenever the status is).
    // By the repository they are in, the file's path there and the encoding
    // it was read in.
    struct Base {
        std::vector<u64> hashes;
        std::shared_ptr<const std::string> text;
    };
    std::unordered_map<std::string, std::shared_ptr<Base>> bases;
    std::unordered_map<std::string, std::shared_ptr<std::vector<u64>>> staged;
    // What a status read beside the status itself, kept and given again
    // while what it comes from has not changed: the history (while the refs
    // and HEAD are as they were), the stashes (the stash's reflog), the
    // submodules (their records in the status, .gitmodules) and what
    // .gitignore leaves out (it, and the branch). Most statuses (a save, a
    // file a build wrote) then run two programs, not seven.
    struct Kept {
        std::string key;
        bool have = false;
        Ran ran;
        std::vector<GitCommit> found;  // (the history searched)
        bool more = false;
    };
    Kept log_kept, stash_kept, subs_kept;
    std::string ignored_key;
    bool ignored_have = false;
    static constexpr std::chrono::seconds kIgnoredEvery{5};
    std::chrono::steady_clock::time_point ignored_at{};  // (when it was last listed)
    bool ignored_due = false;  // (under mu) a listing put off, to be read by then
    bool ignored_posted = false;  // (under mu) and a job posted for then
    std::chrono::steady_clock::time_point ignored_due_at{};
    std::string remotes_key, push_default;  // (the config's stamp they were read at)
    std::vector<std::string> remotes;
    std::vector<std::string> ignored;

#if !defined(_WIN32)
    // A command of the repository's: git's words, or jj's (whose first is
    // "jj"), in a Jujutsu repository. Git's words there work where git's own
    // folder is beside jj's.
    // (env: in git's environment besides git_env's.)
    Ran command(Lane& L, const std::vector<std::string>& args, std::string_view input, const std::string& top, const std::vector<std::string>& env = {}) {
        if (!args.empty() && args[0] == "jj") {
            if (L.jj) return run_jj(L.child, L.jj->program, L.root, L.jj->gitdir, std::vector<std::string>(args.begin() + 1, args.end()), input);
        } else if (!L.jj || L.jj->repo.colocated || (!top.empty() && top != L.root)) {
            if (L.program.empty() && !is_remote(L.root)) return {127, {}, not_installed("git", {})};
            return run_git(L.child, L.program, top.empty() ? L.root : top, args, input, true, env);
        }
        Ran r;
        r.code = 128;
        r.err = L.jj ? "This is git's own, and this Jujutsu repository has no git folder beside it (jj git colocation enable makes one)" : "This is not a Jujutsu repository";
        return r;
    }
    Ran git(Lane& L, const std::vector<std::string>& args, std::string_view input = {}, bool action = false, const std::string& top = {}, const std::vector<std::string>& env = {}) {
        L.child.stopping = false;
        L.child_is_action = action;
        Ran r = command(L, args, input, top, env);
        L.child_is_action = false;
        return r;
    }

    // Git run for a document's job, which forget() stops if the document goes.
    Ran git_for(Lane& L, u64 doc, const std::vector<std::string>& args, std::string_view input = {}, const std::string& top = {}) {
        {
            std::lock_guard lock(mu);
            if (L.dropped) return {};
            L.git_doc = doc;
            L.child.stopping = false;
        }
        Ran r = command(L, args, input, top);
        std::lock_guard lock(mu);
        L.git_doc = 0;
        return r;
    }
    // What jj.hpp's readers run jj with: for a document's job (doc), an
    // action (which cancel() stops), or neither (several at once, each a
    // child of its own).
    static JjRan jj_ran(Ran r) { return {r.code, std::move(r.out), std::move(r.err)}; }
    JjRun jj_for(Lane& L, u64 doc, bool action = false) {
        return [this, &L, doc, action](const std::vector<std::string>& args) {
            std::vector<std::string> words = {"jj"};
            words.insert(words.end(), args.begin(), args.end());
            return jj_ran(doc ? git_for(L, doc, words) : git(L, words, {}, action));
        };
    }
    static JjRun jj_beside(std::shared_ptr<const Jujutsu> jj) {
        return [jj](const std::vector<std::string>& args) {
            Child child;
            return jj_ran(run_jj(child, jj->program, jj->repo.root, jj->gitdir, args));
        };
    }
    // Whether a file's repository is the Jujutsu one, not one of git's nested in it.
    static bool in_jj(const Lane& L, const std::string& top) { return L.jj && (top.empty() || top == L.root); }
    bool let_go(Lane& L) {
        std::lock_guard lock(mu);
        return L.dropped;
    }
    // The job's document's text is about to be read: false if it has gone.
    bool reading(Lane& L, u64 doc) {
        std::lock_guard lock(mu);
        if (L.dropped) return false;
        L.reading_doc = doc;
        return true;
    }
    void done_reading(Lane& L) {
        {
            std::lock_guard lock(mu);
            L.reading_doc = 0;
        }
        cv_idle.notify_all();
    }

    // The repository a file is in, and its path there: the top of a
    // submodule, or of a repository nested in this one, when it is in one
    // (its changed lines, blame and staging are that repository's), else
    // this one's. False if it is not in this one at all.
    bool repo_of(Lane& L, const std::string& path, std::string* top, std::string* rel) {
        char real[PATH_MAX];
        const std::string full = !is_remote(path) && realpath(path.c_str(), real) ? std::string(real) : path;
        if (L.root.empty() || !full.starts_with(L.root + "/")) return false;
        const std::string folder = parent_dir(full);
        auto it = L.tops.find(folder);
        if (it == L.tops.end()) {
            std::string t = L.root;
            for (std::string d = folder; d.size() > L.root.size(); d = parent_dir(d))
                if (exists(d + "/.git")) {  // (a submodule's .git is a file, a nested repository's a folder)
                    t = d;
                    break;
                }
            it = L.tops.emplace(folder, std::move(t)).first;
        }
        *top = it->second;
        *rel = full.substr(top->size() + 1);
        return !rel->empty();
    }

    bool program_ok() const { return !program.empty(); }

    // The top of the Jujutsu repository a folder is in, by its .jj ("": in none).
    static std::string jj_top(const std::string& where) {
        char real[PATH_MAX];
        std::string d = !is_remote(where) && realpath(where.c_str(), real) ? std::string(real) : where;
        std::string host, there;
        while (d.size() > 1 && d.back() == '/') d.pop_back();
        for (; !d.empty() && (!split_remote(d, &host, &there) || there.size() > 1); d = parent_dir(d))
            if (exists(d + "/.jj/repo")) return d;
        return {};
    }
    // That repository, if there is a jj there new enough to read it (else
    // null, and why not).
    std::shared_ptr<const Jujutsu> jujutsu_at(const std::string& root, bool remote, const std::string& host, std::string* why) {
        auto jj = std::make_shared<Jujutsu>();
        jj->program = remote ? std::string("jj") : Lsp::find_program("jj");
        jj->repo.root = root;
        const JjRun run = [&](const std::vector<std::string>& args) { return jj_ran(run_jj(reads.child, jj->program, root, jj->gitdir, args)); };
        const JjRan v = jj->program.empty() ? JjRan{127, {}, {}} : run({"--version"});
        jj->repo.version = parse_jj_version(v.out);
        if (v.code == 127 || (!remote && v.code < 0)) return *why = not_installed("jj", remote ? host : std::string()), nullptr;
        if (!jj->repo.version.read) return *why = "jj does not say its version: " + trimmed(v.err.empty() ? v.out : v.err), nullptr;
        if (!jj->repo.version.enough())
            return *why = trimmed(v.out) + " is too old for blit, which needs 0." + std::to_string(kJjLeast) + " or newer", nullptr;
        jj->gitdir = jj_git_dir(root);
        jj->repo.colocated = exists(root + "/.git");
        jj->repo.auto_track = trimmed(run({"config", "get", "snapshot.auto-track"}).out);
        jj->repo.crlf = trimmed(run({"config", "get", "working-copy.eol-conversion"}).out) == "input-output";
        return jj;
    }

    // The status of a Jujutsu repository, and all the tab shows of it.
    void read_jj(Lane& L, Result& res, u32 how) {
        JjAsk ask;
        {
            std::lock_guard lock(mu);
            ask.log_of = log_ref;
            ask.log_find = log_text;
            ask.log_most = log_most;
        }
        ask.find_file = !ask.log_find.empty() && ask.log_find.find("..") == std::string::npos && ask.log_find[0] != '/' && exists(L.root + "/" + ask.log_find);
        if (how & kRefreshAll) {
            jj_last = {};
            L.tops.clear();
        }
        JjRead r;
        {
            std::unique_lock alone(jj_mu, std::try_to_lock);
            ask.snapshot = alone.owns_lock();
            r = jj_read(jj_beside(L.jj), L.jj->repo, ask, &jj_last, &jj_asked);
        }
        if (!r.ok) {
            res.ok = false;
            res.text = r.error;
            return;
        }
        if (r.log_of != ask.log_of) {  // (the bookmark has gone)
            std::lock_guard lock(mu);
            if (log_ref == ask.log_of) log_ref.clear(), log_most = kLogFirst;
        }
        if (r.status.change.parents != jj_last.status.change.parents) bases.clear();
        std::erase_if(bases, [&](const auto& b) { return !b.first.starts_with(L.root + "\x1f"); });
        staged.clear();
        list_ignored(L, how);
        res.status = r.status;
        res.status.ignored = ignored;
        res.branches = r.branches;
        res.log = r.log;
        res.log_of = r.log_of;
        res.log_find = ask.log_find;
        res.log_more = r.log_more;
        res.tags = r.tags;
        jj_last = std::move(r);
        jj_asked = ask;
    }

    // What .gitignore leaves out of a Jujutsu repository (jj goes by it,
    // and lists none of it), as git reads it, where there is a git: for the
    // file tree, as often as git's own status lists it.
    void list_ignored(Lane& L, u32 how) {
        if (L.jj->gitdir.empty() || (!is_remote(L.root) && L.program.empty())) return;
        const std::string key = stamp(L.root + "/.gitignore") + "\x1f" + stamp(L.jj->gitdir + "/info/exclude");
        const auto now = std::chrono::steady_clock::now();
        if (ignored_have && key == ignored_key && !(how & kRefreshAll)) {
            if (!(how & kRefreshIgnored)) return;
            if (now - ignored_at < kIgnoredEvery) {
                std::lock_guard lock(mu);
                ignored_due = true;
                ignored_due_at = ignored_at + kIgnoredEvery;
                return;
            }
        }
        ignored_at = now;
        {
            std::lock_guard lock(mu);
            ignored_due = false;
        }
        std::string host, tree = L.root, git = L.jj->gitdir;
        if (is_remote(L.root)) split_remote(L.root, &host, &tree), split_remote(L.jj->gitdir, &host, &git);
        Child child;
        const Ran r = run_git(child, L.program, L.root, {"--git-dir=" + git, "--work-tree=" + tree, "ls-files", "-z", "--others", "--ignored", "--exclude-standard", "--directory", "--no-empty-directory"}, {});
        if (r.code != 0) return;
        take_ignored(r.out);
        ignored_key = key;
    }
    void take_ignored(std::string_view z) {
        ignored.clear();
        while (!z.empty() && ignored.size() < 5000) {  // (as many as the file tree is given; a folder all of it is, once, with its slash)
            const size_t nul = z.find('\0');
            if (nul) ignored.emplace_back(z.substr(0, nul));
            z = nul == std::string_view::npos ? std::string_view{} : z.substr(nul + 1);
        }
        ignored_have = true;
    }
    void find_repository(const std::string& where) {
        std::string root, gitdir;
        head.clear();
        origin.clear();
        commondir.clear();
        bases.clear();
        staged.clear();
        log_kept = stash_kept = subs_kept = Kept{};
        ignored_have = false;
        ignored.clear();
        remotes_key.clear();
        reads.tops.clear();
        jj_last = {};
        notice.clear();
        std::shared_ptr<const Jujutsu> jj;
        std::string host, there;
        const bool remote = split_remote(where, &host, &there);  // (another machine's: its own git, found there)
        missing.clear();
        auto found = [&] {
            std::lock_guard lock(mu);
            found_program = program;
            found_root = root;
            found_gitdir = gitdir;
            found_jj = jj;
        };
        if (where.empty()) return found();
        if (!remote && program.empty()) program = Lsp::find_program("git");
        const std::string jj_root = jj_top(where);
        Ran r;
        if (remote || !program.empty()) r = run_git(reads.child, program, where, {"rev-parse", "--show-toplevel", "--absolute-git-dir"}, {});
        else if (jj_root.empty()) missing = not_installed("git", {});
        if (remote && r.code == 127 && jj_root.empty()) missing = not_installed("git", host);  // (the shell the agent runs it through could not find it)
        const size_t nl = r.out.find('\n');
        if (r.code == 0 && nl != std::string::npos) {
            root = r.out.substr(0, nl);
            gitdir = trimmed(r.out.substr(nl + 1));
            if (remote) root = remote_path(host, root), gitdir = remote_path(host, gitdir);
        }
        // A Jujutsu repository is read with jj, one git sees too (the usual
        // kind) as well: unless git's is nested in it, and nearer.
        if (!jj_root.empty() && jj_root.size() >= root.size()) {
            std::string why;
            if ((jj = jujutsu_at(jj_root, remote, host, &why))) {
                root = jj_root;
                gitdir = jj_root + "/.jj";
                return found();
            }
            if (root.empty()) missing = why;
            else notice = why + ": git's view of this Jujutsu repository is shown";
        }
        if (root.empty()) return found();
        origin = trimmed(run_git(reads.child, program, root, {"config", "--get", "remote.origin.url"}, {}).out);
        // (A linked working tree's gitdir is .git/worktrees/NAME: its
        // "commondir" names the repository's, where the stash and the
        // other working trees are.)
        commondir = gitdir;
        if (std::string text; read_small(gitdir + "/commondir", &text) && !trimmed(text).empty()) {
            const std::string c = trimmed(text);
            if (c.starts_with('/') || windows_folder("/" + c)) commondir = remote ? remote_path(host, c) : c;
            else commondir = gitdir + "/" + c;
        }
        found();
    }

    void read_status(Lane& L, Result& res, u32 how) {
        res.kind = kStatus;
        res.ok = true;
        res.status.missing = missing;
        res.status.notice = notice;
        if (L.root.empty()) return;
        if (L.jj) return read_jj(L, res, how);
        const bool all = how & kRefreshAll;  // (asked for by hand: everything read afresh)
        if (all) {
            log_kept = stash_kept = subs_kept = Kept{};
            L.tops.clear();
        }
        std::string of, find;
        u32 most = kLogFirst;
        {
            std::lock_guard lock(mu);
            of = log_ref;
            find = log_text;
            most = log_most;
        }
        const std::string most_s = std::to_string(most);
        // (A bisect under way: History is the bad commit's, where every
        // commit it is between is, and the one checked out.)
        const bool bisecting = exists(L.gitdir + "/BISECT_START");
        std::string head_file;
        read_small(L.gitdir + "/HEAD", &head_file);
        const std::string stash_stamp = stamp(commondir + "/logs/refs/stash");
        const bool trees = stamp(commondir + "/worktrees") != "-";  // (only this one: no need to ask)
        const std::string modules_stamp = stamp(L.root + "/.gitmodules");
        const bool modules = modules_stamp != "-";
        // What .gitignore leaves out (for the file tree, which dims it):
        // listed when asked (a folder's files changed, the folder opened, a
        // refresh by hand), the first time, and when .gitignore, the
        // repository's info/exclude or the branch changed; not with every
        // status, which then has git's untracked cache and fsmonitor to
        // itself (git status --ignored passes over them).
        const std::string ign_key = stamp(L.root + "/.gitignore") + "\x1f" + stamp(commondir + "/info/exclude") + "\x1f" + head_file;
        // (Asked for by the watcher, as files come and go: once in five
        // seconds at most, the rest put off to then, when a status is read
        // for it if none has been.)
        const auto now = std::chrono::steady_clock::now();
        bool list_ignored = all || !ignored_have || ign_key != ignored_key || ign_key.find('?') != std::string::npos;
        if (!list_ignored && (how & kRefreshIgnored)) {
            list_ignored = now - ignored_at >= kIgnoredEvery;
            if (!list_ignored) {
                std::lock_guard lock(mu);
                ignored_due = true;
                ignored_due_at = ignored_at + kIgnoredEvery;
            }
        }
        if (list_ignored) {
            ignored_at = now;
            std::lock_guard lock(mu);
            ignored_due = false;
        }
        // The branches and tags, the latest commits and the stashes are
        // asked for at the same time as the status, by programs of their
        // own (the status is the slow one in a big repository); the
        // commits and the stashes only when they can have changed.
        Child refs_child, log_child, stash_child, tree_child, ign_child;
        Ran refs, log, stashes, worktrees, ign;
        std::vector<GitCommit> found;
        bool more = false;
        std::jthread refs_thread = jthread_start([&] {
            refs = run_git(refs_child, L.program, L.root,
                           {"for-each-ref", "--format=%(HEAD)%09%(refname)%09%(objectname)", "refs/heads", "refs/remotes", "refs/tags", "refs/stash", "refs/bisect"}, {});
            const std::string key = refs.out + "\x1f" + head_file + "\x1f" + of + "\x1f" + find + "\x1f" + most_s + (bisecting ? "\x1f" "bisect" : "");
            if (refs.code == 0 && log_kept.have && log_kept.key == key) {
                log = log_kept.ran;
                found = log_kept.found;
                more = log_kept.more;
                return;
            }
            if (!find.empty()) {  // (searched: by message, by author, and a path that is there; newest first, each once)
                const std::string rev = of.empty() ? std::string("HEAD") : of;
                std::vector<std::vector<std::string>> asks = {{"log", "-n", most_s, "-i", "--fixed-strings", "--grep=" + find, kLogFormat, rev, "--"},
                                                              {"log", "-n", most_s, "-i", "--fixed-strings", "--author=" + find, kLogFormat, rev, "--"}};
                if (exists(L.root + "/" + find)) asks.push_back({"log", "-n", most_s, kLogFormat, rev, "--", git_pathspec(find)});
                std::vector<GitCommit> every;
                bool cut = false;  // (one that gave as many as it was asked for may have more, whatever the others gave)
                log.code = 1;
                for (const std::vector<std::string>& a : asks) {
                    const Ran r = run_git(log_child, L.program, L.root, a, {});
                    if (r.code != 0) continue;
                    log.code = 0;
                    std::vector<GitCommit> some = parse_log(r.out);
                    cut |= some.size() >= most;
                    for (GitCommit& c : some)
                        if (std::ranges::none_of(every, [&](const GitCommit& x) { return x.full == c.full; })) every.push_back(std::move(c));
                }
                std::ranges::stable_sort(every, [](const GitCommit& x, const GitCommit& y) { return x.time > y.time; });
                more = cut || every.size() > most;
                if (every.size() > most) every.resize(most);
                found = std::move(every);
            } else {
                // (--date-order: no commit is listed below its parents, as
                // with git log --graph, and the rest go by the time they
                // were made, not by the second they claim, which a rebase's
                // and cherry-picks' share.)
                std::vector<std::string> args = {"log", "-n", most_s, "--date-order", kLogFormat};
                if (of == "--all") args.insert(args.end(), {"--exclude=refs/stash", "--all", "--"});  // (the stashes are listed under Stashes, not drawn as commits with their index commit)
                else if (!of.empty()) args.insert(args.end(), {of, "--"});
                else if (bisecting) args.insert(args.end(), {"--glob=refs/bisect/ba[d]", "HEAD", "--"});  // ([d]: a pattern, which --glob takes as one name)
                log = run_git(log_child, L.program, L.root, args, {});
            }
            if (refs.code == 0 && log.code == 0) log_kept = Kept{key, true, log, found, more};
        });
        std::jthread stash_thread = jthread_start([&] {
            if (stash_stamp == "-") return;  // (no stash)
            if (stash_kept.have && stash_kept.key == stash_stamp && stash_stamp != "?") {
                stashes = stash_kept.ran;
                return;
            }
            stashes = run_git(stash_child, L.program, L.root, {"stash", "list", "--format=%gd%x1f%cr%x1f%gs"}, {});
            if (stashes.code == 0) stash_kept = Kept{stash_stamp, true, stashes, {}, false};
        });
        // (The working trees, where there is more than this one; and what is ignored, when it is to be listed.)
        std::jthread tree_thread = jthread_start([&] {
            if (trees) worktrees = run_git(tree_child, L.program, L.root, {"worktree", "list", "--porcelain"}, {});
        });
        std::jthread ign_thread = jthread_start([&] {
            if (list_ignored) ign = run_git(ign_child, L.program, L.root, {"ls-files", "-z", "--others", "--ignored", "--exclude-standard", "--directory", "--no-empty-directory"}, {});
        });
        const Ran st = git(L, {"status", "--porcelain=v2", "--branch", "-z"});
        refs_thread.join();
        stash_thread.join();
        tree_thread.join();
        ign_thread.join();
        staged.clear();  // (the index may have changed)
        // (And a nested repository's committed texts: it may have had a commit of its own.)
        std::erase_if(bases, [&](const auto& b) { return !b.first.starts_with(L.root + "\x1f"); });
        if (st.code != 0) {
            res.ok = false;
            res.text = trimmed(st.err);
            return;
        }
        res.status = parse_status(st.out);
        res.status.root = L.root;
        res.status.notice = notice;
        if (list_ignored && ign.code == 0) {
            take_ignored(ign.out);
            ignored_key = ign_key;
        }
        res.status.ignored = ignored;
        res.status.merging = exists(L.gitdir + "/MERGE_HEAD");
        res.status.picking = exists(L.gitdir + "/CHERRY_PICK_HEAD");
        res.status.reverting = exists(L.gitdir + "/REVERT_HEAD");
        // (A rebase that has stopped has no branch checked out.)
        res.status.rebasing = res.status.branch.empty() && (exists(L.gitdir + "/rebase-merge") || exists(L.gitdir + "/rebase-apply"));
        // (Stopped at a commit that did not go on: not after one it was told
        // to stop at, which is made already, nor between two.)
        res.status.skips = res.status.rebasing ? exists(L.gitdir + "/rebase-apply") || (exists(L.gitdir + "/REBASE_HEAD") && !exists(L.gitdir + "/rebase-merge/amend"))
                                               : res.status.picking || res.status.reverting;
        // (The message the commit they will make has: for the message field.)
        std::string msg;
        if ((res.status.merging || res.status.picking || res.status.reverting) && read_small(L.gitdir + "/MERGE_MSG", &msg)) res.status.merge_msg = message_without_comments(msg);
        else if (res.status.rebasing && (read_small(L.gitdir + "/rebase-merge/message", &msg) || read_small(L.gitdir + "/MERGE_MSG", &msg))) res.status.merge_msg = message_without_comments(msg);
        if (res.status.head != head) {  // another commit is checked out: what files are compared with has changed
            head = res.status.head;
            bases.clear();
            head_message = res.status.head.empty() ? std::string() : trimmed(git(L, {"log", "-1", "--format=%B"}).out);
        }
        res.status.head_message = head_message;
        res.status.origin = origin;
        // (The remotes, for a push of a branch that follows none yet: read
        // again when the repository's config has changed.)
        if (const std::string cs = stamp(commondir + "/config"); all || cs != remotes_key || cs == "?") {
            const Ran rc = git(L, {"config", "--get-regexp", "^remote\\."});
            parse_remotes(rc.out, &remotes, &push_default);
            remotes_key = cs;
        }
        res.status.remotes = remotes;
        res.status.push_default = push_default;
        if (bisecting) read_bisect(L, res.status.bisect);
        res.branches = parse_branches(refs.out, &res.tags);
        if (!of.empty() && log.code != 0) {  // (the branch has gone: the one checked out, then)
            {
                std::lock_guard lock(mu);
                if (log_ref == of) log_ref.clear(), log_most = kLogFirst;
            }
            of.clear();
            log = git(L, {"log", "-n", std::to_string(kLogFirst), "--date-order", kLogFormat});
        }
        res.log_of = of;
        res.log_find = find;
        if (!find.empty()) {
            res.log = std::move(found);
            res.log_more = more;
        } else if ((!res.status.head.empty() || !of.empty()) && log.code == 0) {
            res.log = parse_log(log.out);
            res.log_more = res.log.size() >= most;  // (as many as were asked for: there may be more)
        }
        if (stashes.code == 0) res.stashes = parse_stashes(stashes.out);
        if (trees && worktrees.code == 0) {
            res.worktrees = parse_worktrees(worktrees.out);
            // (This one first.)
            const auto here = std::ranges::find_if(res.worktrees, [&](const GitWorktree& w) { return w.path == L.root; });
            if (here != res.worktrees.end()) std::rotate(res.worktrees.begin(), here, here + 1);
        }
        if (modules) {  // (the submodules' status: when their records in this one, .gitmodules or the refs have changed)
            // (And each one's .git, which a submodule deinit takes away and an update puts back, in a terminal too.)
            std::string key = submodule_records(st.out) + "\x1f" + modules_stamp + "\x1f" + refs.out + "\x1f" + head_file;
            if (subs_kept.have)
                for (const GitSubmodule& m : parse_submodules(subs_kept.ran.out)) key += "\x1f" + stamp(L.root + "/" + m.path + "/.git");
            if (!subs_kept.have || subs_kept.key != key || modules_stamp == "?") {
                const Ran subs = git(L, {"submodule", "status"});
                subs_kept = Kept{key, subs.code == 0, subs, {}, false};
            }
            if (subs_kept.have) res.submodules = parse_submodules(subs_kept.ran.out);
        }
    }

    // The marks of a bisect under way (refs/bisect/bad, good-HASH,
    // skip-HASH), and how many commits are left between them.
    void read_bisect(Lane& L, GitStatus::Bisect& b) {
        b.on = true;
        const Ran refs = git(L, {"for-each-ref", "--format=%(objectname) %(refname)", "refs/bisect"});
        size_t at = 0;
        while (at < refs.out.size()) {
            size_t nl = refs.out.find('\n', at);
            if (nl == std::string::npos) nl = refs.out.size();
            const std::string_view line = std::string_view(refs.out).substr(at, nl - at);
            at = nl + 1;
            const size_t sp = line.find(' ');
            if (sp == std::string_view::npos) continue;
            const std::string hash(line.substr(0, sp));
            const std::string_view ref = line.substr(sp + 1);
            if (ref == "refs/bisect/bad") b.bad = hash;
            else if (ref.starts_with("refs/bisect/good-")) b.good.push_back(hash);
            else if (ref.starts_with("refs/bisect/skip-")) b.skip.push_back(hash);
        }
        if (b.bad.empty() || b.good.empty()) return;
        std::vector<std::string> args = {"rev-list", "--count", b.bad, "--not"};
        args.insert(args.end(), b.good.begin(), b.good.end());
        const Ran n = git(L, args);
        if (n.code == 0) b.left = static_cast<u32>(std::strtoul(n.out.c_str(), nullptr, 10));
    }

    // The text of a file in the index (":path") or a commit ("HEAD:path"),
    // as it would be in the working tree: through the repository's filters
    // (the line ends .gitattributes and core.autocrlf give it, Git LFS's
    // file rather than its pointer, its working-tree-encoding). False if it
    // has none. (`top`: a nested repository's, else this one's.)
    bool blob(Lane& L, u64 doc, const std::string& spec, std::string* out, const std::string& top = {}) {
        Ran r = doc ? git_for(L, doc, {"cat-file", "--filters", spec}, {}, top) : git(L, {"cat-file", "--filters", spec}, {}, false, top);
        if (r.code != 0) return false;
        *out = std::move(r.out);
        return true;
    }
    // And then as the editor has the file's text: in UTF-8, from the
    // encoding its document was read in.
    static void as_editor_has(std::string& text, u8 encoding) {
        if (!encoding) return;
        std::string utf8;
        if (encoding_decode(text, static_cast<Encoding>(encoding), &utf8)) text = std::move(utf8);
    }

    // Which commits a merge's sides are, where a rebase has stopped at it.
    // Git's "ours" is then what the branch is rebased onto, and "theirs"
    // your own commit being made again: the other way around from a merge,
    // so the columns say so.
    void rebase_sides(Lane& L, const std::string& top, GitMerge& m) {
        std::string at_dir = L.gitdir;
        if (!top.empty() && top != L.root) {  // (a submodule's, or a repository's nested in this one)
            at_dir = trimmed(git(L, {"rev-parse", "--absolute-git-dir"}, {}, false, top).out);
            if (std::string host, there; split_remote(top, &host, &there)) at_dir = remote_path(host, at_dir);
        }
        // (rebase-apply is git am's folder too, which has no head-name in it.)
        std::string branch, onto;
        for (const char* kind : {"/rebase-merge", "/rebase-apply"})
            if (branch.empty() && read_small(at_dir + kind + "/head-name", &branch)) (void)read_small(at_dir + kind + "/onto", &onto);
        branch = trimmed(branch), onto = trimmed(onto);
        if (branch.empty()) return;
        std::string name;  // (the branch rebased onto: one here before a server's; else its commit)
        if (!onto.empty()) {
            const std::string refs = git(L, {"for-each-ref", "--points-at=" + onto, "--format=%(refname:lstrip=2)", "refs/heads", "refs/remotes"}, {}, false, top).out;
            for (size_t at = 0; at < refs.size() && name.empty();) {
                const size_t nl = std::min(refs.find('\n', at), refs.size());
                if (const std::string ref = refs.substr(at, nl - at); !ref.ends_with("/HEAD") && "refs/heads/" + ref != branch) name = ref;
                at = nl + 1;
            }
            if (name.empty()) name = onto.substr(0, 10);
        }
        const Ran mine = git(L, {"log", "-1", "--format=%h %s", "REBASE_HEAD", "--"}, {}, false, top);
        m.yours_is = name.empty() ? std::string("what you rebase onto") : name + ", which you rebase onto";
        m.theirs_is = "your commit" + (mine.code == 0 && !trimmed(mine.out).empty() ? " " + trimmed(mine.out) : std::string());
    }

    // Lines of a document staged, or put back as they were committed.
    void stage_job(Lane& L, Job& job, Result& res) {
        res.kind = kAction;
        std::string top, rel;
        if (L.root.empty() || !repo_of(L, job.path, &top, &rel)) {
            res.text = L.root.empty() ? "not in a git repository" : "not in the repository";
            return;
        }
        if (in_jj(L, top)) {
            res.text = "Jujutsu stages nothing: the change being worked on has every edit as it is saved";
            return;
        }
        const std::string& now = job.input;
        const Ran ls = git(L, {"ls-files", "-s", "--", git_pathspec(rel)}, {}, false, top);
        std::string mode = "100644";
        if (ls.code == 0 && !ls.out.empty()) {
            mode = ls.out.substr(0, ls.out.find(' '));
            const size_t tab = ls.out.find('\t');
            if (tab != std::string::npos && tab >= 2 && ls.out[tab - 1] != '0') {
                res.text = rel + " is in conflict";
                return;
            }
        }
        // (All three as the editor has them: the index's and the commit's
        // through the filters and from the file's encoding; what goes into
        // the index back in that encoding, which hash-object's --path
        // filters as git add would.)
        std::string index, committed;
        blob(L, 0, ":" + rel, &index, top);
        as_editor_has(index, job.encoding);
        if (!job.stage) {
            blob(L, 0, "HEAD:" + rel, &committed, top);
            as_editor_has(committed, job.encoding);
        }
        const std::string next = stage_lines(committed, index, now, job.line0, job.line1, job.stage);
        if (next == index) {
            res.text = job.stage ? "nothing there to stage" : "nothing there to unstage";
            return;
        }
        size_t lost = 0;
        const std::string bytes = job.encoding ? encoding_encode(next, static_cast<Encoding>(job.encoding), &lost) : next;
        if (lost) {  // (as a save is refused)
            res.text = rel + " has characters that cannot be written in " + encoding_name(static_cast<Encoding>(job.encoding));
            return;
        }
        const Ran h = git(L, {"hash-object", "-w", "--stdin", "--path=" + rel}, bytes, true, top);
        const std::string sha = trimmed(h.out);
        if (h.code != 0 || sha.empty()) {
            res.text = trimmed(h.err);
            return;
        }
        const Ran u = git(L, {"update-index", "--add", "--cacheinfo", mode + "," + sha + "," + rel}, {}, true, top);
        res.ok = u.code == 0;
        if (!res.ok) res.text = trimmed(u.err);
    }

    // Does a job; true when the status is to be read again after it (on the
    // reading thread).
    bool work(Lane& L, Job& job, std::vector<Result>& out) {
        Result res;
        res.kind = job.kind;
        res.doc = job.doc;
        res.revision = job.revision;
        res.generation = job.generation;
        res.label = job.label;
        switch (job.kind) {
            case kStatus: read_status(L, res, job.how); break;
            case kIndex:  // (the files' sizes and times the index keeps brought up to date, for the status after it; nothing to say)
                if (!L.root.empty() && !L.jj) git(L, {"update-index", "-q", "--refresh"});
                return true;
            case kAction: {
                if (L.root.empty()) {
                    res.text = "not in a git repository";
                    break;
                }
                if (L.jj) {
                    std::lock_guard alone(jj_mu);
                    // (Undo and Redo are several of jj's commands: jj.hpp.)
                    if (job.args.size() == 2 && job.args[0] == "jj" && (job.args[1] == "@undo" || job.args[1] == "@redo")) {
                        res.ok = jj_undo(jj_for(L, 0, true), L.jj->repo.version, job.args[1] == "@redo", &res.text);
                        stale = true;
                        out.push_back(std::move(res));
                        return true;
                    }
                    const Ran r = git(L, job.args, job.input, true);
                    res.ok = r.code == 0;
                    res.text = trimmed(r.out.empty() ? r.err : r.err.empty() ? r.out : r.out + "\n" + r.err);
                    stale = true;
                    out.push_back(std::move(res));
                    return true;
                }
                const Ran r = git(L, job.args, job.input, true);
                res.ok = r.code == 0;
                // Git says what it did, and what went wrong, on either stream.
                res.text = trimmed(res.ok ? (r.out.empty() ? r.err : r.out) : (r.err.empty() ? r.out : r.err));
                stale = true;
                out.push_back(std::move(res));
                return true;
            }
            case kHunks: {
                std::string top, rel;
                if (!repo_of(L, job.path, &top, &rel)) break;
                const std::string key = top + "\x1f" + rel + "\x1f" + std::to_string(job.encoding);
                auto it = bases.find(key);
                if (it == bases.end()) {
                    // The committed text as the file in the working tree
                    // would have it (blob: CRLF line ends, an LFS file's
                    // contents), in the editor's UTF-8: what the text is
                    // compared with line by line, and what Revert puts back.
                    std::string text;
                    const bool known = in_jj(L, top) ? jj_base(jj_for(L, job.doc), rel, L.jj->repo.crlf, &text) : blob(L, job.doc, "HEAD:" + rel, &text, top);
                    if (let_go(L)) return false;  // (the document went, and its git was stopped: what it gave is not kept)
                    std::shared_ptr<Base> b;
                    if (known) {
                        as_editor_has(text, job.encoding);
                        b = std::make_shared<Base>();
                        b->hashes = line_hashes(std::string_view(text));
                        b->text = std::make_shared<const std::string>(std::move(text));
                    }
                    it = bases.emplace(key, std::move(b)).first;
                }
                res.ok = true;
                res.tracked = it->second != nullptr;
                if (res.tracked) {
                    // And what of it is staged: a run of changed lines is,
                    // when the index has those lines as they are now.
                    auto in = staged.find(key);
                    if (in == staged.end()) {
                        std::string text;
                        const bool known = !in_jj(L, top) && blob(L, job.doc, ":" + rel, &text, top);  // (nothing is ever staged with jj)
                        if (let_go(L)) return false;
                        as_editor_has(text, job.encoding);
                        in = staged.emplace(key, known ? std::make_shared<std::vector<u64>>(line_hashes(std::string_view(text))) : nullptr).first;
                    }
                    if (!reading(L, job.doc)) return false;
                    const std::vector<u64> now = line_hashes(std::span<const Piece>(job.pieces));
                    done_reading(L);
                    res.hunks = diff_lines(it->second->hashes, now);
                    res.base = it->second->text;
                    if (in->second) {
                        const std::vector<GitHunk> unstaged = diff_lines(*in->second, now);
                        for (GitHunk& h : res.hunks) {
                            h.staged = true;
                            for (const GitHunk& u : unstaged) h.staged = h.staged && !touches(h.line, h.line + h.count, u.line, u.line + u.count);
                        }
                    }
                }
                break;
            }
            case kBlame: {
                const bool at = !job.args.empty();  // (a commit's version: blame_at)
                std::string top, rel;
                if (at) rel = job.path;
                else if (!repo_of(L, job.path, &top, &rel)) break;
                if (rel.empty() || (at && L.root.empty())) break;
                if (top.empty()) top = L.root;
                std::string text;
                if (!at) {
                    if (!reading(L, job.doc)) return false;
                    text = joined(job.pieces);
                    done_reading(L);
                    // (Given to git as the file's bytes would be: in its encoding.)
                    if (job.encoding) text = encoding_encode(text, static_cast<Encoding>(job.encoding));
                }
                if (in_jj(L, top)) {
                    auto blame = std::make_shared<GitBlame>();
                    res.ok = jj_blame(jj_for(L, job.doc), at ? jj_rev(job.args[0]) : std::string("@"), rel, at ? nullptr : &text, blame.get(), &res.text);
                    if (let_go(L)) return false;
                    if (res.ok) res.blame = std::move(blame);
                    break;
                }
                // The commits the repository's .git-blame-ignore-revs names
                // (a reformatting, a rename) passed over, the lines blamed on
                // what came before them, as GitHub's blame does. Here the file
                // is looked for; on another machine it is tried, and blame is
                // run again without it when git cannot open it.
                std::vector<std::string> args = {"blame", "--porcelain"};
                const bool on = ignore_revs;
                const bool named = is_remote(top) || access((top + "/.git-blame-ignore-revs").c_str(), R_OK) == 0;
                if (named && on) args.insert(args.end(), {"--ignore-revs-file", ".git-blame-ignore-revs"});
                // (With the setting off: git 2.98 reads that file unasked. An
                // empty name clears its list, and with it the files of the
                // user's own blame.ignoreRevsFile, so those are named again.)
                if (named && !on) {
                    args.push_back("--ignore-revs-file=");
                    const Ran own = git_for(L, job.doc, {"config", "--path", "-z", "--get-all", "blame.ignoreRevsFile"}, {}, top);
                    if (let_go(L)) return false;
                    for (size_t i = 0, end; own.code == 0 && (end = own.out.find('\0', i)) != std::string::npos; i = end + 1)
                        args.push_back("--ignore-revs-file=" + own.out.substr(i, end - i));
                }
                const size_t plain = args.size();
                if (at) args.insert(args.end(), {job.args[0], "--", rel});
                else args.insert(args.end(), {"--contents", "-", "--", rel});
                Ran r = git_for(L, job.doc, args, text, top);
                if (let_go(L)) return false;
                // (Nor has a git before 2.23 the option at all.)
                if (named && r.code != 0 && (!on || is_remote(top)) && r.err.find("ignore") != std::string::npos) {
                    args.erase(args.begin() + 2, args.begin() + static_cast<std::ptrdiff_t>(plain));
                    r = git_for(L, job.doc, args, text, top);
                    if (let_go(L)) return false;
                }
                auto blame = std::make_shared<GitBlame>();
                res.ok = r.code == 0 && parse_blame(r.out, blame.get());
                if (res.ok) res.blame = std::move(blame);
                else res.text = trimmed(r.err);
                break;
            }
            case kText: {
                if (L.root.empty()) {
                    res.text = "not in a git repository";
                    break;
                }
                const Ran r = git(L, job.args, {}, goes_out(job.args));  // (one that waits on a server: cancel() stops it)
                res.ok = r.code == 0;
                res.text = res.ok ? r.out : trimmed(r.err);
                break;
            }
            case kMerge: {
                std::string top, rel;
                if (L.root.empty() || !repo_of(L, job.path, &top, &rel)) {
                    res.text = L.root.empty() ? "not in a git repository" : "not in the repository";
                    break;
                }
                std::string base, yours, theirs;
                if (in_jj(L, top)) {
                    if (!jj_conflict(jj_for(L, 0), rel, L.jj->repo.crlf, &base, &yours, &theirs, &res.text)) break;
                    if (let_go(L)) return false;
                    std::string file;
                    if (!merge_file_read(job.path, &file, &res.text)) break;
                    res.base = std::make_shared<const std::string>(file);
                    const u8 encoding = merge_as_text(&file, {&yours, &theirs, &base});
                    res.merge = std::make_shared<GitMerge>(merge3(base, yours, theirs));
                    res.merge->encoding = encoding;
                    res.ok = true;
                    break;
                }
                const bool has_yours = blob(L, 0, ":2:" + rel, &yours, top), has_theirs = blob(L, 0, ":3:" + rel, &theirs, top);
                // (The file as it is: edited since git wrote its markers, what was
                // done there is kept; and markers git has no conflict for are read alone.)
                std::string file;
                if (!merge_file_read(job.path, &file, &res.text)) break;
                const auto disk = std::make_shared<const std::string>(file);  // (its bytes, which a save looks for)
                if (!has_yours && !has_theirs) {
                    const u8 encoding = merge_as_text(&file, {});
                    auto alone = std::make_shared<GitMerge>(read_conflicts(file));
                    if (!alone->open()) {
                        res.text = rel + " has no conflict";
                        break;
                    }
                    alone->encoding = encoding;
                    res.merge = std::move(alone);
                    res.base = disk;
                    res.text = "markers";
                    res.ok = true;
                    break;
                }
                blob(L, 0, ":1:" + rel, &base, top);  // (none where both sides added it)
                if (let_go(L)) return false;
                const u8 encoding = merge_as_text(&file, {&yours, &theirs, &base});
                res.merge = std::make_shared<GitMerge>(merge_with_file(base, yours, theirs, file));
                res.merge->encoding = encoding;
                if (merge_leaves_out(*res.merge, yours, theirs, file)) res.text = "afresh";
                rebase_sides(L, top, *res.merge);
                res.base = disk;
                res.ok = true;
                break;
            }
            case kView: {
                std::shared_ptr<const std::string> source = job.source;
                if (!source) {
                    if (L.root.empty()) {
                        res.text = "not in a git repository";
                        break;
                    }
                    Ran r = git(L, job.args);
                    if (r.code != 0) {
                        res.text = trimmed(r.err);
                        break;
                    }
                    if (r.out.starts_with('\n')) r.out.erase(0, 1);  // (the empty line before each change of jj's log: jj_heading)
                    source = std::make_shared<const std::string>(std::move(r.out));
                }
                auto diff = std::make_shared<GitDiff>(parse_diff(*source));
                auto view = std::make_shared<GitDiffView>();
                diff_view(*source, *diff, job.cols, job.tab, view.get());
                res.ok = true;
                res.source = std::move(source);
                res.diff = std::move(diff);
                res.view = std::move(view);
                break;
            }
            case kSteps: {
                res.kind = kText;
                if (L.root.empty()) res.text = "not in a git repository";
                else
                    res.ok = job.steps(
                        [&](const std::vector<std::string>& args, std::string_view input, const std::vector<std::string>& env) {
                            Ran r = git(L, args, input, job.stage, {}, env);
                            return GitRan{r.code, std::move(r.out), std::move(r.err)};
                        },
                        &res.text);
                if (!job.stage) break;
                stale = true;
                out.push_back(std::move(res));
                return true;
            }
            case kStage: {
                stage_job(L, job, res);
                stale = true;
                out.push_back(std::move(res));
                return true;
            }
            default: break;
        }
        out.push_back(std::move(res));
        return false;
    }

    // Whether a job is a command whose words say nothing of the repository
    // they are for: one asked of the repository that was, and done in the one
    // that is, would act on what has the same names there.
    static bool names_no_file(const Job& job) { return job.kind == kAction || job.kind == kStage || job.kind == kSteps || job.kind == kText; }

    // What is said of a job the repository was changed under.
    static Result not_there(const Job& job) {
        Result res;
        res.kind = job.kind == kAction || job.kind == kStage ? kAction : kText;
        res.doc = job.doc;
        res.label = job.label;
        res.elsewhere = true;
        res.text = "not run: another repository was opened before its turn came";
        return res;
    }

    // The first of a lane's jobs, done. (Posted, not superseding, for each
    // job pushed, and again after a while for an action that waits.)
    void pump(Lane& L) {
        const bool reader = &L == &reads;
        bool elsewhere = false;  // (the folder worked in changed since the job was asked for, to another repository)
        Job job;
        {
            std::unique_lock lock(mu);
            if (stop || L.jobs.empty()) return;
            // (An action waits for the repository of a folder just opened
            // to be found: looked at again in a moment, not waited for on a
            // thread of the queue, which the reading that finds it may need.)
            if (!reader && (look || looking)) {
                post(L, 5);
                return;
            }
            job = std::move(L.jobs.front());
            L.jobs.pop_front();
            L.working = true;
            L.dropped = false;
            if (job.kind == kHunks || job.kind == kBlame) L.working_doc = job.doc;
            if (job.kind == kAction || job.kind == kStage || (job.kind == kSteps && job.stage) || (job.kind == kText && goes_out(job.args))) L.busy = job.label;
            if (reader) {
                // (A status asked for where no repository was found, or
                // whose .git has gone: looked for again, as a git init or
                // rm -rf .git in a terminal makes or takes it away.)
                if (job.kind == kStatus && !is_remote(dir) &&
                    (found_root.empty() ? !dir.empty() && (program_ok() || exists(dir + "/.jj")) : !found_gitdir.empty() && ::access(found_gitdir.c_str(), F_OK) != 0))
                    look = true;
                // (And where jj has been started in a git repository, or its .jj taken away.)
                if (job.kind == kStatus && !is_remote(dir) && !found_root.empty() && !found_jj && (notice.empty() || (job.how & kRefreshAll)) && exists(found_root + "/.jj/repo")) look = true;
                if (look) {
                    look = false;
                    looking = true;
                    const std::string where = dir;
                    lock.unlock();
                    find_repository(where);
                    lock.lock();
                    looking = false;
                    cv_idle.notify_all();
                }
            }
            if (L.root != found_root) L.tops.clear();
            L.program = found_program;
            L.root = found_root;
            L.gitdir = found_gitdir;
            L.jj = found_jj;
            elsewhere = !L.root.empty() && names_no_file(job) && (job.root.empty() ? job.dir != dir : job.root != L.root);
        }
        if (reader && stale.exchange(false)) {  // (an action changed what is committed or staged, or the submodules)
            bases.clear();
            staged.clear();
            subs_kept = Kept{};
        }
        std::vector<Result> results;
        const bool then_status = !elsewhere && work(L, job, results);
        if (elsewhere) results.push_back(not_there(job));
        {
            std::lock_guard lock(mu);
            for (Result& r : results) done.push_back(std::move(r));
        }
        if (then_status && !let_go(L)) {
            Job status;
            status.kind = kStatus;
            status.how = job.how;
            push(std::move(status));
        }
        if (notify) notify();
        std::lock_guard lock(mu);
        L.busy.clear();
        L.working = false;
        L.working_doc = 0;
        cv_idle.notify_all();
        // (What is ignored, a listing put off: read with a status of its
        // own once it is due, if no status has listed it by then.)
        if (reader && ignored_due && !ignored_posted) {
            ignored_posted = true;
            const auto left = std::chrono::duration_cast<std::chrono::milliseconds>(ignored_due_at - std::chrono::steady_clock::now()).count();
            reads.lane.post([this](const CancelToken&) { ignored_status(); },
                            {.priority = Priority::kBackground, .supersede = false, .delay_ms = static_cast<u64>(std::max<long long>(left, 0))});
        }
    }

    void ignored_status() {
        {
            std::lock_guard lock(mu);
            ignored_posted = false;
            if (stop || !ignored_due) return;
            if (std::chrono::steady_clock::now() < ignored_due_at) {  // (put off again meanwhile)
                ignored_posted = true;
                const auto left = std::chrono::duration_cast<std::chrono::milliseconds>(ignored_due_at - std::chrono::steady_clock::now()).count();
                reads.lane.post([this](const CancelToken&) { ignored_status(); }, {.priority = Priority::kBackground, .supersede = false, .delay_ms = static_cast<u64>(left + 1)});
                return;
            }
            ignored_due = false;
        }
        Job status;
        status.kind = kStatus;
        status.how = kRefreshIgnored;
        push(std::move(status));
    }

    void post(Lane& L, u64 delay_ms = 0) {
        L.lane.post([this, &L](const CancelToken&) { pump(L); }, {.priority = &L == &acts ? Priority::kNormal : Priority::kBackground, .supersede = false, .delay_ms = delay_ms});
    }
#endif

    void push(Job job) {
        // (What changes the repository, and what goes to a server: the
        // thread of actions. The rest, the one that reads.)
        const bool act = job.kind == kAction || job.kind == kStage || job.kind == kIndex || (job.kind == kSteps && job.stage) || (job.kind == kText && goes_out(job.args));
        Lane& L = act ? acts : reads;
        {
            std::lock_guard lock(mu);
            job.root = told_root;
            job.dir = dir;
            // One status is as good as two (it reads what both asked for),
            // and only the latest look at a document matters.
            for (Job& queued : L.jobs) {
                if (queued.kind != job.kind) continue;
                if (job.kind == kStatus || job.kind == kIndex) {
                    queued.how |= job.how;
                    return;
                }
                if ((job.kind == kHunks || job.kind == kBlame || job.kind == kView) && queued.doc == job.doc) {
                    queued = std::move(job);
                    return;
                }
            }
            L.jobs.push_back(std::move(job));
#if !defined(_WIN32)
            post(L);
#endif
        }
    }
};

Git::Git() : w_(std::make_shared<Worker>()) {
#if !defined(_WIN32)
    signal(SIGPIPE, SIG_IGN);  // a git that stops reading what it is fed must not take the editor with it
    w_->reads.lane = JobLane("git:reads");
    w_->acts.lane = JobLane("git:acts");
#endif
}

Git::~Git() {
    {
        std::lock_guard lock(w_->mu);
        w_->stop = true;
        w_->reads.jobs.clear();
        w_->acts.jobs.clear();
    }
    w_->cv_idle.notify_all();
#if !defined(_WIN32)
    w_->reads.child.stop();
    w_->acts.child.stop();  // do not wait for a push to finish
#endif
    w_->reads.lane.close();
    w_->acts.lane.close();
}

void Git::set_notify(std::function<void()> fn) {
    std::lock_guard lock(w_->mu);
    w_->notify = std::move(fn);
}

void Git::open(const std::string& dir) {
    {
        std::lock_guard lock(w_->mu);
        if (w_->dir == dir) return;
        w_->dir = dir;
        w_->look = true;
        w_->log_most = kLogFirst;
    }
    refresh(kRefreshIgnored);
}

void Git::refresh(u32 how) {
    Worker::Job job;
    // (By hand: the index's record of the files brought up to date first,
    // on the thread of actions, as git status in a terminal would; the
    // status then reads it.)
    job.kind = (how & kRefreshAll) ? Worker::kIndex : kStatus;
    job.how = how;
    w_->push(std::move(job));
#if !defined(_WIN32)
    // (That thread waits for the action under way, a push or a commit's
    // hooks, however long it takes: the status is read meanwhile too.)
    bool acting = false;
    if (how & kRefreshAll) {
        std::lock_guard lock(w_->mu);
        acting = w_->acts.working || w_->acts.jobs.size() > 1;
    }
    if (acting) {
        Worker::Job now;
        now.kind = kStatus;
        now.how = how;
        w_->push(std::move(now));
    }
#endif
}

void Git::run(std::vector<std::string> args, std::string label, std::string input) {
    Worker::Job job;
    job.kind = kAction;
    job.args = std::move(args);
    job.label = std::move(label);
    job.input = std::move(input);
    w_->push(std::move(job));
}

void Git::cancel() {
#if !defined(_WIN32)
    if (w_->acts.child_is_action) w_->acts.child.stop();
#endif
}

void Git::hunks(u64 doc, u64 revision, const std::string& path, BufferSnapshot snap, u8 encoding) {
    Worker::Job job;
    job.kind = kHunks;
    job.doc = doc;
    job.revision = revision;
    job.path = path;
    job.generation = snap.generation;
    job.pieces = std::move(snap.pieces);
    job.encoding = encoding;
    w_->push(std::move(job));
}

void Git::blame(u64 doc, u64 revision, const std::string& path, BufferSnapshot snap, u8 encoding) {
    Worker::Job job;
    job.kind = kBlame;
    job.doc = doc;
    job.revision = revision;
    job.path = path;
    job.generation = snap.generation;
    job.pieces = std::move(snap.pieces);
    job.encoding = encoding;
    w_->push(std::move(job));
}

void Git::blame_at(u64 doc, u64 revision, const std::string& rev, const std::string& rel) {
    Worker::Job job;
    job.kind = kBlame;
    job.doc = doc;
    job.revision = revision;
    job.path = rel;
    job.args = {rev};
    w_->push(std::move(job));
}

void Git::text(u64 doc, std::vector<std::string> args, std::string label) {
    Worker::Job job;
    job.kind = kText;
    job.doc = doc;
    job.args = std::move(args);
    job.label = std::move(label);
    w_->push(std::move(job));
}

void Git::steps(u64 doc, GitSteps fn, std::string label, bool changes) {
    Worker::Job job;
    job.kind = Worker::kSteps;
    job.doc = doc;
    job.steps = std::move(fn);
    job.stage = changes;
    job.label = std::move(label);
    w_->push(std::move(job));
}

void Git::merge(u64 doc, const std::string& path) {
    Worker::Job job;
    job.kind = kMerge;
    job.doc = doc;
    job.path = path;
    w_->push(std::move(job));
}

void Git::view(u64 doc, std::vector<std::string> args, std::shared_ptr<const std::string> source, u32 cols, u32 tab_width) {
    Worker::Job job;
    job.kind = kView;
    job.doc = doc;
    job.args = std::move(args);
    job.source = std::move(source);
    job.cols = cols;
    job.tab = tab_width;
    w_->push(std::move(job));
}

void Git::stage(u64 doc, const std::string& path, std::span<const Piece> pieces, u32 line0, u32 line1, bool stage, std::string label, u8 encoding) {
    Worker::Job job;
    job.kind = Worker::kStage;
    job.doc = doc;
    job.path = path;
    // (Its own copy of the text: the file may be read again, or its tab
    // closed, before the lane of actions comes to it.)
    job.input = joined(pieces);
    job.line0 = line0;
    job.line1 = line1;
    job.stage = stage;
    job.label = std::move(label);
    job.encoding = encoding;
    w_->push(std::move(job));
}

void Git::set_blame_ignore_revs(bool on) { w_->ignore_revs = on; }

void Git::log_of(const std::string& branch) {
    {
        std::lock_guard lock(w_->mu);
        if (w_->log_ref == branch) return;
        w_->log_ref = branch;
        w_->log_most = kLogFirst;
    }
    refresh();
}

void Git::log_find(const std::string& text) {
    {
        std::lock_guard lock(w_->mu);
        if (w_->log_text == text) return;
        w_->log_text = text;
        w_->log_most = kLogFirst;
    }
    refresh();
}

void Git::log_more() {
    {
        std::lock_guard lock(w_->mu);
        w_->log_most = std::min<u32>(w_->log_most + kLogFirst, 1u << 20);
    }
    refresh();
}

void Git::forget(u64 doc) {
    std::unique_lock lock(w_->mu);
    bool waits = false;
    for (Worker::Lane* L : {&w_->reads, &w_->acts}) {
        std::erase_if(L->jobs, [doc](const Worker::Job& j) {
            return (j.kind == kHunks || j.kind == kBlame || j.kind == kView) && j.doc == doc;
        });
        if (L->working_doc != doc) continue;
        // The job under way for it: its git is stopped rather than waited for
        // (a blame of a long file, or one on a slow connection, can take a
        // while), and the text is not read after this returns. Only a read of
        // the text going on now is waited for.
        L->dropped = true;
        waits = true;
#if !defined(_WIN32)
        if (L->git_doc == doc) L->child.stop();
#endif
    }
    if (waits) w_->cv_idle.wait(lock, [&] { return w_->reads.reading_doc != doc && w_->acts.reading_doc != doc; });
}

bool Git::working_on(u64 doc) const {
    std::lock_guard lock(w_->mu);
    return w_->reads.git_doc == doc || w_->acts.git_doc == doc;
}

bool Git::idle() const {
    std::lock_guard lock(w_->mu);
    return w_->reads.jobs.empty() && !w_->reads.working && w_->acts.jobs.empty() && !w_->acts.working;
}

std::vector<Git::Result> Git::poll() {
    std::lock_guard lock(w_->mu);
    for (const Result& r : w_->done)
        if (r.kind == kStatus && r.ok) w_->told_root = r.status.root;
    return std::exchange(w_->done, {});
}

std::string Git::busy() const {
    std::lock_guard lock(w_->mu);
    return w_->acts.busy;
}

std::vector<GitReflog> parse_reflog(std::string_view text) {
    std::vector<GitReflog> out;
    while (!text.empty()) {
        const size_t nl = text.find('\n');
        std::string_view l = text.substr(0, nl);
        text = nl == std::string_view::npos ? std::string_view{} : text.substr(nl + 1);
        GitReflog e;
        std::string* const fields[] = {&e.full, &e.hash, &e.when, &e.what};
        for (std::string* f : fields) {
            const size_t sep = l.find('\x1f');
            *f = l.substr(0, sep);
            l = sep == std::string_view::npos ? std::string_view{} : l.substr(sep + 1);
        }
        if (e.when.starts_with("HEAD@{") && e.when.ends_with('}')) e.when = e.when.substr(6, e.when.size() - 7);
        if (!e.full.empty()) out.push_back(std::move(e));
    }
    return out;
}

std::string some_commits(std::string_view text, size_t* count) {
    std::vector<std::string_view> lines;
    while (!text.empty()) {
        const size_t nl = text.find('\n');
        if (nl) lines.push_back(text.substr(0, nl));
        text = nl == std::string_view::npos ? std::string_view{} : text.substr(nl + 1);
    }
    *count = lines.size();
    std::string out;
    for (size_t i = 0; i < lines.size() && i < 3; ++i) out += (i ? ", " : "") + std::string(lines[i]);
    if (lines.size() > 3) out += " and " + std::to_string(lines.size() - 3) + " more";
    return out;
}

std::vector<GitRef> refs_of(std::string_view s) {
    std::vector<GitRef> out;
    while (!s.empty()) {
        const size_t comma = s.find(", ");
        std::string_view r = s.substr(0, comma);
        s = comma == std::string_view::npos ? std::string_view{} : s.substr(comma + 2);
        GitRef ref;
        if (r.starts_with("HEAD -> ")) r.remove_prefix(8), ref.head = true;
        else if (r.starts_with("tag: ")) r.remove_prefix(5), ref.tag = true;
        else if (r.starts_with("bookmark: ")) r.remove_prefix(10);  // (jj.cpp says which are here and which a server's)
        else if (r.starts_with("remote: ")) r.remove_prefix(8), ref.remote = true;
        else if (r.ends_with("/HEAD")) continue;
        else if (r == "HEAD") ref.head = true;  // (no branch checked out)
        else ref.remote = r.find('/') != std::string_view::npos;  // (a branch may have a / in its name: then it shows as the server's, quietly)
        ref.name = r;
        out.push_back(std::move(ref));
    }
    return out;
}

}  // namespace blit
