#include "finder.hpp"

#include <dirent.h>
#include <fcntl.h>
#include <sys/stat.h>
#include <unistd.h>

#include <algorithm>
#include <cctype>
#include <chrono>
#include <cstring>
#include <thread>
#include <unordered_map>
#include <unordered_set>

#include "maythread.hpp"
#include "qos.hpp"
#include "utf16.hpp"

namespace blit {

namespace {

// One line of a .gitignore.
struct Rule {
    std::string pat;
    bool negate = false;    // "!pattern": what matches is wanted after all
    bool dir_only = false;  // "pattern/": folders only
    bool anchored = false;  // has a slash in it: matched against the path from the .gitignore's folder, not the name
    // What most patterns are, told apart so that they need no pattern matching: a plain name, or "*" and a plain ending.
    enum : u8 { kGlob, kLiteral, kEnding } kind = kGlob;
};

// The rules of one .gitignore, and how much of a path (from the root) is
// the folder it is in.
struct RuleSet {
    std::vector<Rule> rules;
    size_t base = 0;
};

void parse_rule(std::string_view line, std::vector<Rule>* out) {
    while (!line.empty() && (line.back() == '\r' || line.back() == ' ' || line.back() == '\t')) line.remove_suffix(1);
    if (line.empty() || line[0] == '#') return;
    Rule r;
    if (line[0] == '!') {
        r.negate = true;
        line.remove_prefix(1);
    } else if (line[0] == '\\' && line.size() > 1 && (line[1] == '#' || line[1] == '!')) {
        line.remove_prefix(1);
    }
    if (!line.empty() && line.back() == '/') {
        r.dir_only = true;
        line.remove_suffix(1);
    }
    if (line.empty()) return;
    if (line[0] == '/') {
        r.anchored = true;
        line.remove_prefix(1);
    } else if (line.find('/') != std::string_view::npos) {
        r.anchored = true;
    }
    // (Only a whole part of the path that is ** goes through folders here: in "a**b" it is a *.)
    for (size_t i = 0; i < line.size();) {
        const size_t e = line[i] == '*' ? std::min(line.find_first_not_of('*', i), line.size()) : i + 1;
        const bool whole = e - i > 1 && (i == 0 || line[i - 1] == '/') && (e == line.size() || line[e] == '/');
        r.pat += line[i] == '*' ? std::string_view(whole ? "**" : "*") : line.substr(i, 1);
        i = e;
    }
    const bool marks = r.pat.find_first_of("*?[\\") != std::string::npos;
    if (!marks) r.kind = Rule::kLiteral;
    else if (r.pat[0] == '*' && r.pat.find_first_of("*?[\\/", 1) == std::string::npos) r.kind = Rule::kEnding;
    out->push_back(std::move(r));
}

void parse_rules(std::string_view text, std::vector<Rule>* out) {
    while (!text.empty()) {
        const size_t nl = text.find('\n');
        parse_rule(text.substr(0, nl), out);
        text = nl == std::string_view::npos ? std::string_view{} : text.substr(nl + 1);
    }
}

// Left out whatever a .gitignore says: version control's own folders, what
// package managers and build systems make, and compiled things.
constexpr const char* kAlwaysOut =
    ".git/\n.hg/\n.svn/\n.DS_Store\nnode_modules/\n__pycache__/\n.venv/\nvenv/\ntarget/\nbuild/\nbuild-*/\ncmake-build-*/\n.cache/\n.blit/\n"
    "*.o\n*.obj\n*.a\n*.so\n*.dylib\n*.dll\n*.exe\n*.class\n*.pyc\n*.pdb\n*.blit-tmp\n.*.blit-??????\n";

// Is this path (from the root; `name` is its last part) left out? The last
// rule that matches decides, as in git.
bool left_out(std::string_view rel, std::string_view name, bool dir, std::span<const RuleSet* const> sets) {
    bool out = false;
    for (const RuleSet* set : sets)
        for (const RuleSet& s = *set; const Rule& r : s.rules) {
            if (r.dir_only && !dir) continue;
            const std::string_view subject = r.anchored ? rel.substr(std::min(s.base, rel.size())) : name;
            const bool hit = r.kind == Rule::kLiteral  ? subject == r.pat
                             : r.kind == Rule::kEnding ? subject.size() >= r.pat.size() - 1 && subject.ends_with(std::string_view(r.pat).substr(1)) &&
                                                             subject.find('/') == std::string_view::npos
                                                       : Finder::glob(r.pat, subject);
            if (hit) out = !r.negate;
        }
    return out;
}

// Reads a file whole, if it is no bigger than max_bytes. With text_only, a
// file with a zero byte in its first 8 KB is taken for one that is not text
// (but UTF-16 with a BOM), and left there unread past that (false).
bool read_file(const std::string& path, u64 max_bytes, std::string* into, bool text_only = false) {
    const int fd = ::open(path.c_str(), O_RDONLY | O_CLOEXEC | O_NONBLOCK);
    if (fd < 0) return false;
    struct stat st;
    bool ok = ::fstat(fd, &st) == 0 && S_ISREG(st.st_mode) && st.st_size > 0 && static_cast<u64>(st.st_size) <= max_bytes;
    if (ok) {
        const size_t size = static_cast<size_t>(st.st_size);
        size_t got = 0;
        into->resize_and_overwrite(size, [&](char* p, size_t n) {
            constexpr size_t kFirst = 8192;
            while (got < n) {
                const ssize_t k = ::read(fd, p + got, (text_only && got < kFirst ? std::min(n, kFirst) : n) - got);
                if (k <= 0) break;
                got += static_cast<size_t>(k);
                if (text_only && got <= kFirst && (got == n || got == kFirst) && std::memchr(p, 0, got) && !utf16_bom({p, got})) {
                    got = 0;  // not text
                    break;
                }
            }
            return got;
        });
        ok = got > 0;
    }
    ::close(fd);
    return ok;
}

// The places in a list of the files with these paths, in the order of the
// list, and with each the boost given for its path (0 if none was). (One
// pass over the list, comparing only the paths as long as one of these.)
std::vector<u32> files_named(const FileIndex& ix, const std::vector<std::string>& paths, const std::vector<int>& boosts, std::vector<int>* boost_out) {
    std::vector<u32> out;
    boost_out->clear();
    u64 lengths = 0;
    for (const std::string& p : paths) lengths |= 1ull << (p.size() & 63);
    for (size_t i = 0; i < ix.size() && out.size() < paths.size(); ++i) {
        const std::string_view p = ix.path(i);
        if (!((lengths >> (p.size() & 63)) & 1)) continue;
        if (const auto it = std::ranges::find(paths, p); it != paths.end()) {
            out.push_back(static_cast<u32>(i));
            const size_t k = static_cast<size_t>(it - paths.begin());
            boost_out->push_back(k < boosts.size() ? boosts[k] : 0);
        }
    }
    return out;
}

}  // namespace

// ---------------------------------------------------------------- patterns

namespace {

// "[a-z]", "[!abc]" at p[0]: whether c is of it, and its length (0: no set, only a bracket).
size_t set_match(std::string_view p, char c, bool* in) {
    if (p.find(']', 2) == std::string_view::npos) return 0;
    const bool negate = p[1] == '!' || p[1] == '^';
    size_t k = negate ? 2 : 1;
    bool hit = false;
    for (bool first = true; k < p.size() && (first || p[k] != ']'); first = false) {
        const char lo = p[k];
        char hi = lo;
        if (k + 2 < p.size() && p[k + 1] == '-' && p[k + 2] != ']') hi = p[k + 2], k += 2;
        hit = hit || (c >= lo && c <= hi);
        ++k;
    }
    *in = hit != negate;
    return std::min(k + 1, p.size());
}

}  // namespace

// Goes back only to the last "*", and past that to the last "**": what an
// earlier one could take instead, the later one can too. So a pattern of
// nothing but stars over a long path is done at once.
// (Two stars are folders only as a whole part of the path, as git has it:
// in "**.log" and "a**" they are one.)
bool Finder::glob(std::string_view p, std::string_view t) {
    constexpr size_t kNone = std::string_view::npos;
    size_t pi = 0, ti = 0;
    size_t star = kNone, star_at = 0;  // what follows the last "*", and where in t it was tried
    size_t deep = kNone, deep_at = 0;  // the same for the last "**"
    bool folders = false;              // (that was a "**/": it takes whole folders)
    for (;;) {
        if (pi < p.size() && p[pi] == '*') {
            size_t e = pi;
            while (e < p.size() && p[e] == '*') ++e;
            if (e - pi == 1 || (pi > 0 && p[pi - 1] != '/') || (e < p.size() && p[e] != '/')) {
                star = pi = e, star_at = ti;
                continue;
            }
            folders = e < p.size();
            deep = pi = e + folders, deep_at = ti;
            star = kNone;
            if (pi == p.size() && !folders) return true;
            continue;
        }
        if (pi == p.size() && ti == t.size()) return true;
        if (pi < p.size() && ti < t.size()) {
            size_t n = 1;
            bool same = false;
            if (p[pi] == '?') same = t[ti] != '/';
            else if (const size_t set = p[pi] == '[' ? set_match(p.substr(pi), t[ti], &same) : 0; set) n = set, same = same && t[ti] != '/';
            else if (p[pi] == '\\' && pi + 1 < p.size()) n = 2, same = p[pi + 1] == t[ti];
            else same = p[pi] == t[ti];
            if (same) {
                pi += n, ++ti;
                continue;
            }
        }
        if (star != kNone && star_at < t.size() && t[star_at] != '/') {
            pi = star, ti = ++star_at;
            continue;
        }
        if (deep == kNone) return false;
        if (folders) deep_at = t.find('/', deep_at);
        if (deep_at >= t.size()) return false;
        pi = deep, ti = ++deep_at;
        star = kNone;
    }
}

// ---------------------------------------------------------------- what a search looks in

bool FindScope::matches(std::string_view g, std::string_view rel) {
    if (g.empty()) return false;
    if (g.back() == '/') {  // a folder: what is in it
        const std::string_view dir = g.substr(0, g.size() - 1);
        if (dir.find('/') == std::string_view::npos) {  // (one with that name anywhere)
            for (size_t at = 0; at < rel.size();) {
                const size_t slash = rel.find('/', at);
                if (slash == std::string_view::npos) return false;
                if (Finder::glob(dir, rel.substr(at, slash - at))) return true;
                at = slash + 1;
            }
            return false;
        }
        for (size_t slash = rel.find('/'); slash != std::string_view::npos; slash = rel.find('/', slash + 1))
            if (Finder::glob(dir[0] == '/' ? dir.substr(1) : dir, rel.substr(0, slash))) return true;
        return false;
    }
    if (g.find('/') != std::string_view::npos) return Finder::glob(g[0] == '/' ? g.substr(1) : g, rel);
    // A name: the file's, or any folder's on its way.
    for (size_t at = 0;;) {
        const size_t slash = rel.find('/', at);
        if (Finder::glob(g, rel.substr(at, slash == std::string_view::npos ? std::string_view::npos : slash - at))) return true;
        if (slash == std::string_view::npos) return false;
        at = slash + 1;
    }
}

void FindScope::parse(std::string_view typed, std::vector<std::string>* include, std::vector<std::string>* exclude) {
    include->clear();
    exclude->clear();
    size_t at = 0;
    while (at < typed.size()) {
        while (at < typed.size() && (typed[at] == ' ' || typed[at] == ',' || typed[at] == '\t')) ++at;
        size_t end = at;
        while (end < typed.size() && typed[end] != ' ' && typed[end] != ',' && typed[end] != '\t') ++end;
        std::string_view g = typed.substr(at, end - at);
        at = end;
        if (g.empty()) continue;
        const bool out = g[0] == '!' || g[0] == '-';
        if (out) g.remove_prefix(1);
        if (g.starts_with("./")) g.remove_prefix(2);
        if (!g.empty()) (out ? exclude : include)->emplace_back(g);
    }
}

void FindScope::leave_out(const std::vector<std::string>& rules) {
    for (const std::string& rule : rules)
        if (!rule.empty() && rule[0] != '#' && rule[0] != '!') exclude.push_back(rule);
}

bool FindScope::lets_in(std::string_view rel) const {
    if (!folder.empty() && !rel.starts_with(folder)) return false;
    if (!filters.empty() && fuzzy_path_score(filters, rel) < 0) return false;
    for (const std::string& g : exclude)
        if (matches(g, rel)) return false;
    if (include.empty()) return true;
    for (const std::string& g : include)
        if (matches(g, rel)) return true;
    return false;
}

std::vector<u32> FindScope::only_of(const FileIndex& ix) const {
    std::vector<u32> out;
    if (!only) return out;
    const std::unordered_set<std::string_view> wanted(only->begin(), only->end());
    const bool all = wanted.contains(""), folders = std::ranges::any_of(*only, [](const std::string& p) { return p.ends_with('/'); });
    auto in = [&](std::string_view rel) {
        if (all || wanted.contains(rel)) return true;
        for (size_t slash = folders ? rel.find('/') : std::string_view::npos; slash != std::string_view::npos; slash = rel.find('/', slash + 1))
            if (wanted.contains(rel.substr(0, slash + 1))) return true;
        return false;
    };
    for (size_t i = 0; i < ix.sources(); ++i)
        if (in(ix.path(i))) out.push_back(static_cast<u32>(i));
    return out;
}

std::string FindScope::key() const {
    std::string k = folder + "\x01";
    for (const std::string& g : include) k += g + "\x02";
    k += "\x01";
    for (const std::string& g : exclude) k += g + "\x02";
    k += only ? "\x01only" + std::to_string(reinterpret_cast<uintptr_t>(only.get())) : std::string("\x01");
    k += texts ? "\x01texts" + std::to_string(reinterpret_cast<uintptr_t>(texts.get())) : std::string("\x01");
    if (skip_generated) k += "\x01gen";
    for (const FuzzyTerm& t : filters) k += "\x01" + std::to_string(t.kind) + t.text;
    return k;
}

bool generated_marker(std::string_view head) {
    head = head.substr(0, 1024);
    static constexpr std::string_view kMarks[] = {"@generated", "DO NOT EDIT", "Do not edit", "do not edit", "automatically generated", "Automatically generated",
                                                  "auto-generated", "Auto-generated", "autogenerated", "Generated by", "generated by"};
    // (In the first five lines: a marker further in is about something else.)
    size_t lines = 0, end = 0;
    while (end < head.size() && lines < 5) {
        if (head[end] == '\n') ++lines;
        ++end;
    }
    head = head.substr(0, end);
    for (const std::string_view m : kMarks)
        if (head.find(m) != std::string_view::npos) return true;
    return false;
}

bool Finder::too_big(const std::string& path, u64 max_bytes, bool no_generated) {
    const int fd = ::open(path.c_str(), O_RDONLY | O_CLOEXEC | O_NONBLOCK);
    if (fd < 0) return false;
    struct stat st;
    char head[8192];
    const bool larger = ::fstat(fd, &st) == 0 && S_ISREG(st.st_mode) && st.st_size > 0 && static_cast<u64>(st.st_size) > max_bytes;
    const ssize_t n = larger ? ::read(fd, head, sizeof head) : 0;
    ::close(fd);
    if (n <= 0) return false;
    const std::string_view first(head, static_cast<size_t>(n));
    return (first.find('\0') == std::string_view::npos || utf16_bom(first)) && !(no_generated && generated_marker(first));
}

// ---------------------------------------------------------------- the list of files

namespace {

// Where the repository whose top folder this is (it has a .git) keeps the
// patterns it leaves out on this machine alone: info/exclude in its .git; for
// a linked working tree or a submodule, whose .git is a file that says where
// its own folder is ("gitdir: PATH"), in the one that folder shares with the
// others (its commondir).
std::string exclude_file(const std::string& top) {
    const auto said = [](const std::string& from, std::string_view path) {
        while (!path.empty() && std::isspace(static_cast<unsigned char>(path.back()))) path.remove_suffix(1);
        while (path.starts_with(' ')) path.remove_prefix(1);
        if (path.size() > 2 && std::isalpha(static_cast<unsigned char>(path[0])) && path[1] == ':' && path[2] == '/') return "/" + std::string(path);  // (on a Windows machine: its drive first)
        return path.starts_with('/') ? std::string(path) : from + "/" + std::string(path);
    };
    std::string dir = top + ".git", text;
    if (read_file(dir, 4096, &text)) {
        constexpr std::string_view kSays = "gitdir:";
        if (!text.starts_with(kSays)) return {};
        dir = said(top, std::string_view(text).substr(kSays.size()));
        if (read_file(dir + "/commondir", 4096, &text)) dir = said(dir, text);
    }
    return dir + "/info/exclude";
}

}  // namespace

// The folders are read on several threads at once, each taking the next
// folder waiting to be read; what each holds is kept in its own place in a
// tree of them, which is gone through in order at the end. (The list is the
// same as a reading of one folder after another would make.)
std::shared_ptr<FileIndex> Finder::walk(const std::string& root, const FinderOptions& o, const std::atomic<u64>* epoch, u64 mine, const FinderHooks* hooks) {
    if (hooks && hooks->elsewhere && hooks->walk_elsewhere && hooks->elsewhere(root)) {  // another machine's: its agent walks it (and keeps the list, to search it)
        auto ix = std::make_shared<FileIndex>();
        hooks->walk_elsewhere(root, o, ix.get());
        return ix;
    }
    auto ix = std::make_shared<FileIndex>();
    ix->root = root;
    while (ix->root.size() > 1 && ix->root.back() == '/') ix->root.pop_back();
    // The rules in force in a folder: those of its own .gitignore (after its
    // repository's info/exclude, where it is one's top), and up from there
    // those of the folders it is in.
    struct Rules {
        RuleSet set;
        std::shared_ptr<const Rules> up;
    };
    auto top = std::make_shared<Rules>();
    parse_rules(kAlwaysOut, &top->set.rules);
    for (const std::string& line : o.ignore) parse_rule(line, &top->set.rules);

    struct Folder {
        std::string rel;  // from the root, with its slash ("" for the root itself)
        std::shared_ptr<const Rules> rules;
        int depth = 0;
        // What is in it, in order: a file (its path is names[ends[i-1], ends[i])) or, with kFolder, a folder of kids.
        std::vector<u32> order;
        std::string names;
        std::vector<u32> ends;
        std::vector<std::unique_ptr<Folder>> kids;
    };
    constexpr u32 kFolder = 1u << 31;
    std::mutex m;
    std::condition_variable cv;
    std::vector<Folder*> waiting;
    size_t pending = 1;  // folders waiting or being read
    std::atomic<u64> found{0};
    std::atomic<bool> too_many{false};
    Folder top_folder;
    top_folder.rules = top;
    waiting.push_back(&top_folder);

    struct Entry {
        std::string name;
        bool dir;
    };
    auto read_folder = [&](Folder& f, std::string& scratch, std::vector<Entry>& entries, std::vector<const RuleSet*>& chain) {
        if ((epoch && epoch->load(std::memory_order_relaxed) != mine) || too_many.load(std::memory_order_relaxed)) return;
        const std::string here = ix->root + "/" + f.rel;
        DIR* d = ::opendir(here.c_str());
        if (!d) return;
        entries.clear();
        bool has_rules = false, has_git = false;
        while (const dirent* e = ::readdir(d)) {
            const char* name = e->d_name;
            if (name[0] == '.' && (name[1] == 0 || (name[1] == '.' && name[2] == 0))) continue;
            if (o.gitignore && std::strcmp(name, ".gitignore") == 0) has_rules = true;
            if (o.gitignore && std::strcmp(name, ".git") == 0) has_git = true;
            if (!o.hidden && name[0] == '.') continue;
            bool dir = e->d_type == DT_DIR, link = e->d_type == DT_LNK;
            if (e->d_type == DT_UNKNOWN || link) {
                struct stat st;
                const std::string full = here + name;
                if (!link) {  // (a file system that does not say what an entry is)
                    if (::lstat(full.c_str(), &st) != 0) continue;
                    link = S_ISLNK(st.st_mode);
                }
                if (link && ::stat(full.c_str(), &st) != 0) continue;
                if (S_ISDIR(st.st_mode)) {
                    if (link) continue;  // a link to a folder is not followed: it may lead round in a circle
                    dir = true;
                } else if (!S_ISREG(st.st_mode)) {
                    continue;
                }
            } else if (!dir && e->d_type != DT_REG) {
                continue;
            }
            entries.push_back({name, dir});
        }
        ::closedir(d);
        std::shared_ptr<const Rules> rules = f.rules;
        if (has_rules || has_git) {
            auto mine_too = std::make_shared<Rules>();
            mine_too->set.base = f.rel.size();
            if (has_git && read_file(exclude_file(here), 1 << 20, &scratch)) parse_rules(scratch, &mine_too->set.rules);
            if (has_rules && read_file(here + ".gitignore", 1 << 20, &scratch)) parse_rules(scratch, &mine_too->set.rules);  // (last: it decides, as in git)
            if (!mine_too->set.rules.empty()) {
                mine_too->up = rules;
                rules = std::move(mine_too);
            }
        }
        chain.clear();
        for (const Rules* r = rules.get(); r; r = r->up.get()) chain.push_back(&r->set);
        std::reverse(chain.begin(), chain.end());  // (the top folder's first: the last rule that matches decides)
        std::sort(entries.begin(), entries.end(), [](const Entry& a, const Entry& b) { return a.name < b.name; });
        std::string rel = f.rel;
        for (const Entry& e : entries) {
            rel.resize(f.rel.size());
            rel += e.name;
            if (left_out(rel, e.name, e.dir, chain)) continue;
            if (e.dir) {
                if (f.depth >= 64) continue;
                auto kid = std::make_unique<Folder>();
                kid->rel = rel + '/';
                kid->rules = rules;
                kid->depth = f.depth + 1;
                f.order.push_back(kFolder | static_cast<u32>(f.kids.size()));
                f.kids.push_back(std::move(kid));
            } else {
                if (found.fetch_add(1, std::memory_order_relaxed) >= o.max_files) {
                    too_many.store(true);
                    break;
                }
                f.names += rel;
                f.order.push_back(static_cast<u32>(f.ends.size()));
                f.ends.push_back(static_cast<u32>(f.names.size()));
            }
        }
        if (f.kids.empty()) return;
        {
            std::lock_guard lock(m);
            // (Last in, first out: the reading goes down before it goes across, and fewer folders wait at once.)
            for (size_t k = f.kids.size(); k-- > 0;) waiting.push_back(f.kids[k].get());
            pending += f.kids.size();
        }
        cv.notify_all();
    };
    auto work = [&] {
        thread_soon(Soon::kWaitedFor);
        std::string scratch;
        std::vector<Entry> entries;
        std::vector<const RuleSet*> chain;
        std::unique_lock lock(m);
        for (;;) {
            cv.wait(lock, [&] { return !waiting.empty() || pending == 0; });
            if (waiting.empty()) return;
            Folder* f = waiting.back();
            waiting.pop_back();
            lock.unlock();
            read_folder(*f, scratch, entries, chain);
            lock.lock();
            if (--pending == 0) cv.notify_all();
        }
    };
    {
        std::vector<MayThread> helpers;
        const unsigned threads = std::clamp(std::thread::hardware_concurrency(), 1u, 16u);
        threads_add(helpers, threads - 1, work);
        work();
    }
    ix->truncated = too_many.load();
    auto flatten = [&](auto&& self, const Folder& f) -> bool {
        for (const u32 item : f.order) {
            if (item & kFolder) {
                if (!self(self, *f.kids[item & ~kFolder])) return false;
                continue;
            }
            if (ix->offs.size() >= o.max_files) {
                ix->truncated = true;
                return false;
            }
            const u32 a = item == 0 ? 0 : f.ends[item - 1];
            ix->offs.push_back(static_cast<u32>(ix->names.size()));
            ix->names.append(f.names, a, f.ends[item] - a);
        }
        return true;
    };
    flatten(flatten, top_folder);
    // (blit's: the session's other folders, what the build made.)
    if (hooks && hooks->walk_more) hooks->walk_more(ix.get(), o, epoch, mine, *hooks);
    ix->offs.push_back(static_cast<u32>(ix->names.size()));
    return ix;
}

std::string relative_to(const std::string& from, const std::string& to) {
    auto parts = [](std::string_view p) {
        std::vector<std::string_view> out;
        while (!p.empty()) {
            const size_t slash = p.find('/');
            if (const std::string_view part = p.substr(0, slash); !part.empty() && part != ".") out.push_back(part);
            if (slash == std::string_view::npos) break;
            p.remove_prefix(slash + 1);
        }
        return out;
    };
    const std::vector<std::string_view> a = parts(from), b = parts(to);
    size_t common = 0;
    while (common < a.size() && common < b.size() && a[common] == b[common]) ++common;
    std::string out;
    for (size_t i = common; i < a.size(); ++i) out += out.empty() ? ".." : "/..";
    for (size_t i = common; i < b.size(); ++i) (out += out.empty() ? "" : "/") += b[i];
    return out.empty() ? std::string(".") : out;
}

std::string index_path(const FileIndex& ix, std::string_view rel) {
    std::string top = ix.root;
    while (rel.starts_with("../")) {
        const size_t slash = top.find_last_of('/');
        top = slash == std::string::npos || slash == 0 ? std::string("/") : top.substr(0, slash);
        rel.remove_prefix(3);
    }
    return (top == "/" ? std::string() : top) + "/" + std::string(rel);
}

// ---------------------------------------------------------------- searching

void Finder::rank_names(const FileIndex& ix, std::span<const FuzzyTerm> terms, FindResults* out, const std::atomic<u64>* epoch, u64 mine, const std::vector<u32>* among,
                        std::vector<u32>* matched, std::span<const u32> preferred, std::span<const int> boost) {
    out->hits.clear();
    out->matched = 0;
    if (matched) matched->clear();
    const size_t n = ix.size();
    if (terms.empty()) {  // nothing typed: the files as they come
        for (size_t i = 0; i < n && i < kMaxNames; ++i) out->hits.push_back(FindHit{static_cast<u32>(i), 0, 0, 0, {}});
        out->matched = n;
        return;
    }
    struct Scored {
        u32 file;
        int score;
    };
    std::vector<Scored> all;
    const size_t looked = among ? among->size() : n;
    // (A preferred file's boost, if it has one, is added to its score: how
    // much it has been used lately, so that a file used often comes before
    // one that matches a little better.)
    const bool boosted = !boost.empty() && boost.size() == preferred.size();
    for (size_t k = 0; k < looked; ++k) {
        if ((k & 4095) == 0 && epoch && epoch->load(std::memory_order_relaxed) != mine) return;
        const u32 i = among ? (*among)[k] : static_cast<u32>(k);
        int s = fuzzy_path_score(terms, ix.path(i));
        if (s >= 0 && boosted)
            if (const auto it = std::ranges::lower_bound(preferred, i); it != preferred.end() && *it == i) s += boost[static_cast<size_t>(it - preferred.begin())];
        if (s >= 0) all.push_back({i, s});
    }
    out->matched = all.size();
    if (matched)
        for (const Scored& x : all) matched->push_back(x.file);
    // The best first; of equals, one of the preferred, then the one earlier in the list.
    const size_t keep = std::min(all.size(), kMaxNames);
    // (What the build made comes after the folder's own files, whatever its score.)
    std::partial_sort(all.begin(), all.begin() + static_cast<std::ptrdiff_t>(keep), all.end(), [&](const Scored& a, const Scored& b) {
        if (const bool oa = ix.output(a.file), ob = ix.output(b.file); oa != ob) return ob;
        if (a.score != b.score) return a.score > b.score;
        if (!preferred.empty()) {
            const bool pa = std::ranges::binary_search(preferred, a.file), pb = std::ranges::binary_search(preferred, b.file);
            if (pa != pb) return pa;
        }
        return a.file < b.file;
    });
    for (size_t i = 0; i < keep; ++i) out->hits.push_back(FindHit{all[i].file, 0, 0, all[i].score, {}});
}

bool Finder::grep(std::string_view text, std::span<const FuzzyTerm> terms, u32 file, size_t room, std::vector<FindHit>* out) {
    if (terms.empty()) return true;
    if (std::memchr(text.data(), 0, std::min<size_t>(text.size(), 8192))) return false;  // not text
    // The longest word leads: it is the rarest, as a rule, and the others
    // are only looked for on the lines it is on.
    size_t lead = 0;
    for (size_t i = 1; i < terms.size(); ++i)
        if (terms[i].text.size() > terms[lead].text.size()) lead = i;
    size_t pos = 0, counted_to = 0;
    u32 line_no = 0;
    while (room > 0) {
        const size_t hit = find_term(text, terms[lead], pos);
        if (hit == std::string_view::npos) break;
        size_t ls = text.rfind('\n', hit);
        ls = ls == std::string_view::npos ? 0 : ls + 1;
        size_t le = text.find('\n', hit);
        if (le == std::string_view::npos) le = text.size();
        line_no += static_cast<u32>(std::count(text.begin() + static_cast<std::ptrdiff_t>(counted_to), text.begin() + static_cast<std::ptrdiff_t>(ls), '\n'));
        counted_to = ls;
        std::string_view line = text.substr(ls, le - ls);
        if (!line.empty() && line.back() == '\r') line.remove_suffix(1);
        size_t col = hit - ls;
        bool all = true;
        for (size_t i = 0; i < terms.size() && all; ++i) {
            if (i == lead) continue;
            const size_t at = find_term(line, terms[i]);
            all = at != std::string_view::npos;
            if (all) col = std::min(col, at);
        }
        if (all) {
            FindHit h;
            h.file = file;
            h.line = line_no;
            h.col = static_cast<u32>(col);
            // (A very long line is kept from a little before the match on.)
            size_t from = col > 200 ? col - 80 : 0;
            while (from > 0 && (static_cast<u8>(line[from]) & 0xC0) == 0x80) --from;
            h.text = std::string(line.substr(from, 600));
            out->push_back(std::move(h));
            --room;
        }
        pos = le + 1;
        if (pos >= text.size()) break;
    }
    return true;
}


const Finder::Base* Finder::Bases::under(std::string_view typed, const std::shared_ptr<const FileIndex>& ix, u64 now, u64 max_age_ns, const std::vector<FuzzyTerm>* names) const {
    for (size_t i = kept.size(); i-- > 0;) {
        const Base& b = kept[i];
        if (b.index == ix && typed.starts_with(b.typed) && now - b.when_ns < max_age_ns && (!names || fuzzy_narrows(fuzzy_terms(b.typed), *names))) return &b;
    }
    return nullptr;
}

void Finder::Bases::add(Base b) {
    constexpr size_t kMost = 16;
    std::erase_if(kept, [&](const Base& k) { return k.index != b.index || !b.typed.starts_with(k.typed) || k.typed == b.typed; });
    kept.push_back(std::move(b));
    if (kept.size() > kMost) kept.erase(kept.begin());  // (the shortest)
}

void Finder::search_names(u64 serial, const std::string& typed, std::shared_ptr<const FileIndex> ix, const CancelToken& job) {
    auto r = std::make_shared<FindResults>();
    r->index = ix;
    r->serial = serial;
    const std::vector<FuzzyTerm> terms = fuzzy_terms(typed);
    // (The files open from outside the folder, on the list's end by their
    // paths from it, "../../.config/blit/init.lua": a list made again when
    // they or the folder's list change.)
    if (ix && ix->error.empty() && !ix->remote_walk && !terms.empty()) {
        std::vector<std::string> outside;
        bool again = false;
        {
            std::lock_guard lock(mu_);
            again = outside_done_ != outside_gen_ || outside_of_ != ix;
            if (again) outside = outside_, outside_done_ = outside_gen_;
        }
        if (again) {
            outside_of_ = ix;
            outside_ix_ = nullptr;
            if (!outside.empty()) {
                auto more = std::make_shared<FileIndex>(*ix);
                more->offs.pop_back();
                for (const std::string& full : outside) {
                    if (full.starts_with(ix->root + "/") || elsewhere(full) || !full.starts_with('/')) continue;
                    more->offs.push_back(static_cast<u32>(more->names.size()));
                    more->names += relative_to(ix->root, full);
                }
                more->offs.push_back(static_cast<u32>(more->names.size()));
                outside_ix_ = std::move(more);
            }
        }
        if (outside_ix_) ix = outside_ix_;
    }
    r->index = ix;
    const Base* b = terms.empty() ? nullptr : names_bases_.under(typed, ix, 0, ~0ull, &terms);
    // The files to put first among equals, found in this list once (again
    // when they or the list change).
    if (ix && !terms.empty()) {
        std::vector<std::string> paths;
        std::vector<int> boosts;
        bool again = false;
        {
            std::lock_guard lock(mu_);
            again = pref_done_ != pref_gen_ || pref_ix_ != ix;
            if (again) {
                paths = pref_;
                boosts = pref_boosts_;
                pref_done_ = pref_gen_;
            }
        }
        if (again) {
            pref_ix_ = ix;
            pref_files_ = files_named(*ix, paths, boosts, &pref_file_boosts_);
        }
    }
    if (ix && !ix->error.empty()) {  // (another machine's that could not be listed: why)
        r->note = ix->error;
        if (job.current()) publish(std::move(r));
        return;
    }
    std::vector<u32> matched;
    const bool pref = pref_ix_ == ix;
    if (ix) rank_names(*ix, terms, r.get(), job.epoch(), job.generation(), b ? &b->files : nullptr, &matched, pref ? std::span<const u32>(pref_files_) : std::span<const u32>(),
                       pref ? std::span<const int>(pref_file_boosts_) : std::span<const int>());
    if (job.cancelled()) return;  // overtaken: its answer is no longer wanted
    if (ix && !terms.empty()) names_bases_.add({typed, ix, std::move(matched), 0, 0});
    publish(std::move(r));
}

void Finder::search_text(u64 serial, const std::string& typed, TextQuery how, const FindScope& scope, std::shared_ptr<const FileIndex> ix, const CancelToken& job) {
    // Words (each anywhere on the line), or a phrase or a pattern.
    const bool words = !how.regex && !how.phrase;
    std::vector<FuzzyTerm> terms;
    size_t longest = 0;
    if (words) {
        terms = plain_terms(typed);
        for (FuzzyTerm& t : terms) {
            t.exact_case = t.exact_case || how.exact;
            t.word = how.word;
            longest = std::max(longest, t.text.size());
        }
    }
    // (A phrase or a pattern: blit's, finder_hooks(). The agent is asked for words.)
    std::unique_ptr<TextPattern> pat;
    if (!words && hooks_ && hooks_->pattern) {
        pat = hooks_->pattern(typed, how);
        longest = pat ? pat->length() : 0;
    }
    // What a search made to the end is kept by: what was typed, read how.
    // (And where it looked: the same words in other files are another search.)
    const std::string key = scope.key() + '\0' + std::string(1, words ? 'w' : how.phrase ? 'p' : 'r') + (how.exact ? 'x' : 's') + (how.word ? 'b' : '-') + typed;
    auto fresh = [&] {
        auto r = std::make_shared<FindResults>();
        r->index = ix;
        r->serial = serial;
        r->text = true;
        return r;
    };
    if (!ix || longest < 2) {  // (one letter is on every line)
        publish(fresh());
        return;
    }
    if (!ix->error.empty()) {  // (another machine's that could not be listed: why)
        auto r = fresh();
        r->note = ix->error;
        publish(std::move(r));
        return;
    }
    u64 max_bytes;
    {
        std::lock_guard lock(mu_);
        max_bytes = opt_.max_file_bytes;
    }
    // Typed onto the end of a search made to the end a moment ago: only the
    // files that had something then are read. (Not for long: the other
    // files may have been changed since.)
    constexpr u64 kBaseFor = 10'000'000'000ull;
    const u64 started = now_ns();
    // (Not a pattern: "a" finds fewer files than "a\|b".)
    // (Nor whole words: "foobar" is in files that have no "foo" on its own.)
    const bool narrows = !how.regex && !how.word;
    const Base* base = narrows ? text_bases_.under(key, ix, started, kBaseFor) : nullptr;
    const bool narrow = base != nullptr;
    const u64 looked_ns = narrow ? base->when_ns : started;  // when every file was last looked through
    // The files the scope lets in (made once for each search: a pass over
    // the paths only), unless a search typed onto has them already.
    std::vector<u32> scoped;
    std::unordered_map<std::string_view, const std::string*> instead;  // (open files' texts, by path from the root)
    if (scope.texts)
        for (const auto& [rel, text] : *scope.texts) instead.emplace(rel, &text);
    if (!narrow && scope.any()) {
        if (scope.only) {
            scoped = scope.only_of(*ix);
            std::erase_if(scoped, [&](u32 i) { return !scope.lets_in(ix->path(i)); });
        } else {
            for (size_t i = 0; i < ix->sources(); ++i) {
                if ((i & 4095) == 0 && job.cancelled()) return;
                if (scope.lets_in(ix->path(i))) scoped.push_back(static_cast<u32>(i));
            }
        }
    }
    const std::vector<u32>* among = narrow ? &base->files : scope.any() ? &scoped : nullptr;
    const size_t count = among ? among->size() : ix->sources();  // (not what the build made: an ELF, a map)
    // Several threads read the files, each taking the next one not yet
    // taken; this one reports what they have found so far, now and then,
    // and at the end.
    std::mutex m;
    std::condition_variable done;
    std::vector<FindHit> hits;
    std::vector<u32> hit_files;
    u64 files_hit = 0;
    unsigned active = 0;
    std::atomic<size_t> next{0};
    std::atomic<bool> full{false};
    std::atomic<u64> too_big{narrow ? base->too_big : 0};  // (narrowed: those passed over then, which are not among its files)
    auto read = [&] {
        thread_soon(Soon::kWaitedFor);
        std::string text, path;
        std::vector<FindHit> found;
        for (;;) {
            if (full.load(std::memory_order_relaxed) || job.cancelled()) break;
            const size_t k = next.fetch_add(1);
            if (k >= count) break;
            const u32 i = among ? (*among)[k] : static_cast<u32>(k);
            if (const auto it = instead.find(ix->path(i)); it != instead.end()) {
                text = *it->second;
            } else {
                path.assign(ix->root).append("/").append(ix->path(i));
                if (!read_file(path, max_bytes, &text, true)) {
                    if (Finder::too_big(path, max_bytes, scope.skip_generated)) ++too_big;
                    continue;
                }
                (void)utf16_to_utf8(&text);
            }
            if (scope.skip_generated && generated_marker(text)) continue;
            found.clear();
            if (!(words ? grep(text, terms, i, kMaxLines, &found) : pat->lines(text, i, kMaxLines, &found)) || found.empty()) continue;
            std::lock_guard lock(m);
            ++files_hit;
            hit_files.push_back(i);
            for (FindHit& h : found) hits.push_back(std::move(h));
            if (hits.size() >= kMaxLines) full.store(true);
        }
        std::lock_guard lock(m);
        --active;
        done.notify_one();
    };
    bool capped = false;  // (another machine's agent stopped at kMaxLines: some of those may not be hits)
    auto report = [&](std::vector<FindHit> some, u64 files, bool searching) {
        std::sort(some.begin(), some.end(), [](const FindHit& a, const FindHit& b) { return a.file != b.file ? a.file < b.file : a.line < b.line; });
        auto r = fresh();
        r->capped = capped || some.size() >= kMaxLines;
        if (some.size() > kMaxLines) some.resize(kMaxLines);
        r->matched = some.size();
        r->files_hit = files;
        r->searching = searching;
        if (!searching) r->too_big = too_big.load();
        r->hits = std::move(some);
        // (Back-references and look-around are tried one way at a time,
        // with a budget for each file: one that ran out found what it had.)
        if (pat && pat->overran()) r->note = "The pattern took too long in some files and was stopped there";
        publish(std::move(r));
    };
    if (ix->remote_walk && hooks_ && hooks_->grep_elsewhere) {  // the files are on another machine: searched there, by its agent
        // A phrase or a pattern: its agent is asked for the lines with the
        // plain text every match has (in either case), and they are looked
        // through here.
        std::string asked = typed;
        if (!words) {
            asked = pat->required();
            asked = small_letters(asked);
            if (asked.size() < 2) {
                auto r = fresh();
                r->note = "On another machine a pattern needs two letters or more of plain text in it";
                publish(std::move(r));
                return;
            }
        }
        std::string why;
        // (A search typed past meanwhile is not waited for, and is stopped there.)
        u64 passed = 0;
        if (!hooks_->grep_elsewhere(*ix, among, asked, max_bytes, kMaxLines, scope.skip_generated, &hits, &hit_files, &capped, &passed, [&] { return job.cancelled(); }, &why)) {
            if (job.cancelled()) return;
            auto none = fresh();  // (no answer: why, not that no line has it)
            none->note = std::move(why);
            if (!none->note.empty()) none->note[0] = static_cast<char>(std::toupper(static_cast<unsigned char>(none->note[0])));
            publish(std::move(none));
            return;
        }
        if (job.cancelled()) return;
        too_big += passed;
        if (!words) {
            std::erase_if(hits, [&](FindHit& h) {
                size_t first = std::string_view::npos;
                const u32 n = pat->count(h.text, &first);
                h.count = n;
                if (n && h.col <= 200) h.col = static_cast<u32>(first);  // (the line is all there: where the match is)
                return n == 0;
            });
            hit_files.clear();
            for (const FindHit& h : hits)
                if (hit_files.empty() || hit_files.back() != h.file) hit_files.push_back(h.file);
        } else if (how.word || how.exact) {  // (its agent finds the words anywhere, small letters in either case: only those asked for kept)
            std::erase_if(hits, [&](FindHit& h) {
                size_t first = std::string_view::npos;
                for (const FuzzyTerm& t : terms) {
                    const size_t at = find_term(h.text, t);
                    if (at == std::string_view::npos) return true;
                    first = std::min(first, at);
                }
                if (h.col <= 200) h.col = static_cast<u32>(first);  // (the line is all there: where the match is)
                return false;
            });
            hit_files.clear();
            for (const FindHit& h : hits)
                if (hit_files.empty() || hit_files.back() != h.file) hit_files.push_back(h.file);
        }
        if (!capped && narrows) {
            std::sort(hit_files.begin(), hit_files.end());
            hit_files.erase(std::unique(hit_files.begin(), hit_files.end()), hit_files.end());
            text_bases_.add({key, ix, hit_files, looked_ns, too_big.load()});
        }
        const u64 files = hit_files.size();
        report(std::move(hits), files, false);
        return;
    }
    {
        std::vector<std::jthread> readers;
        std::unique_lock lock(m);
        active = std::clamp(std::thread::hardware_concurrency(), 1u, 16u);
        for (unsigned k = 0; k < active; ++k) readers.emplace_back(read);
        size_t shown = 0;
        u64 last_ns = 0;
        while (active > 0) {
            done.wait_for(lock, std::chrono::milliseconds(40));
            // (What is found so far is copied and sorted for each report: the
            // more there is, the less often, so that a search with a great
            // many hits spends its time finding them.)
            const u64 gap_ns = hits.size() < 5000 ? 0 : hits.size() < 50000 ? 200'000'000ull : 600'000'000ull;
            if (active > 0 && hits.size() != shown && job.current() && now_ns() - last_ns >= gap_ns) {
                last_ns = now_ns();
                shown = hits.size();
                std::vector<FindHit> some = hits;
                const u64 files = files_hit;
                lock.unlock();
                report(std::move(some), files, true);
                lock.lock();
            }
        }
    }
    if (job.cancelled()) return;
    if (!full.load() && narrows) {
        std::sort(hit_files.begin(), hit_files.end());
        text_bases_.add({key, ix, std::move(hit_files), looked_ns, too_big.load()});
    }
    report(std::move(hits), files_hit, false);
}

// ---------------------------------------------------------------- the jobs

// Two lanes of the job queue: one for the searches, one for the reading of
// the folder (a search never waits behind that). (hooks: kept, not copied.)
Finder::Finder(const FinderHooks* hooks) : hooks_(hooks), search_("find"), walk_("index") {}

Finder::~Finder() {
    walk_.close();
    search_.close();
}

void Finder::set_notify(std::function<void()> fn) {
    std::lock_guard lock(mu_);
    notify_ = std::move(fn);
}

void Finder::set_options(FinderOptions o) {
    std::lock_guard lock(mu_);
    opt_ = std::move(o);
}

void Finder::set_preferred(std::vector<std::string> paths, std::vector<int> boosts) {
    std::lock_guard lock(mu_);
    if (paths == pref_ && boosts == pref_boosts_) return;  // (nothing to look for again)
    pref_ = std::move(paths);
    pref_boosts_ = std::move(boosts);
    ++pref_gen_;
}

void Finder::set_outside(std::vector<std::string> paths) {
    std::lock_guard lock(mu_);
    if (paths == outside_) return;
    outside_ = std::move(paths);
    ++outside_gen_;
}

void Finder::index(const std::string& root) {
    {
        std::lock_guard lock(mu_);
        std::string trimmed = root;
        while (trimmed.size() > 1 && trimmed.back() == '/') trimmed.pop_back();
        if (index_ && index_->root != trimmed) index_ = nullptr;  // the list of another folder answers nothing here
        want_root_ = root;
        want_index_ = true;
        // (Posted under the lock, so that a reading under way, overtaken,
        // can no longer put its list in place of the one asked for.)
        walk_.post([this](const CancelToken& t) { walk_job(t); }, {.priority = Priority::kNormal});
    }
}

u64 Finder::find_names(std::string_view typed) {
    u64 serial;
    {
        std::lock_guard lock(mu_);
        want_typed_ = std::string(typed);
        want_text_ = false;
        live_ = true;
        serial = ++want_serial_;
        post_search(true);
    }
    return serial;
}

u64 Finder::find_text(std::string_view typed, TextQuery how, FindScope scope) {
    u64 serial;
    {
        std::lock_guard lock(mu_);
        want_typed_ = std::string(typed);
        want_text_ = true;
        want_how_ = how;
        want_scope_ = std::move(scope);
        live_ = true;
        serial = ++want_serial_;
        post_search(true);
    }
    return serial;
}

void Finder::cancel() {
    std::lock_guard lock(mu_);
    search_.cancel();
    done_serial_ = want_serial_;
    live_ = false;
}

std::shared_ptr<const FindResults> Finder::results() const {
    std::lock_guard lock(mu_);
    return results_;
}

std::shared_ptr<const FileIndex> Finder::files() const {
    std::lock_guard lock(mu_);
    return index_;
}

bool Finder::idle() const {
    std::lock_guard lock(mu_);
    return !busy_ && !want_index_ && !indexing_ && want_serial_ == done_serial_;
}

void Finder::wait_idle() const {
    std::unique_lock lock(mu_);
    settled_.wait(lock, [&] { return !busy_ && !want_index_ && !indexing_ && want_serial_ == done_serial_; });
}

bool Finder::wait_idle_for(int ms) const {
    std::unique_lock lock(mu_);
    // The search; and the reading of the folder too while there is no list
    // of it to search yet (a search of nothing is no answer). A folder
    // already listed is searched as it was while it is read again.
    return settled_.wait_for(lock, std::chrono::milliseconds(ms), [&] {
        const bool listed = index_ && index_->root == want_root_ && index_->size() > 0;
        return !busy_ && want_serial_ == done_serial_ && (listed || (!want_index_ && !indexing_));
    });
}

void Finder::publish(std::shared_ptr<FindResults> r) {
    std::function<void()> tell;
    {
        std::lock_guard lock(mu_);
        r->indexing = indexing_ || want_index_;
        results_ = std::move(r);
        tell = notify_;
    }
    if (tell) tell();
}

// Searches are answered at once from the list there is. Reading the folder
// again goes on in the background, on a lane of its own (a search never
// waits behind it), and when it is done what was searched for is searched
// for again in the new list.
//
// (Under mu_, so that a serial and the generation of the search for it
// go together: a search started after it overtakes this one.)
void Finder::post_search(bool supersede) {
    search_.post([this](const CancelToken& t) { search_job(t); }, {.priority = Priority::kInteractive, .supersede = supersede});
}

void Finder::search_job(const CancelToken& t) {
    std::unique_lock lock(mu_);
    while (want_serial_ != done_serial_ && !t.cancelled()) {
        busy_ = true;
        const u64 serial = want_serial_;
        const bool text = want_text_;
        const TextQuery how = want_how_;
        const FindScope scope = want_scope_;
        const std::string typed = want_typed_;
        const std::shared_ptr<const FileIndex> ix = index_;
        lock.unlock();
        if (text) search_text(serial, typed, how, scope, ix, t);
        else search_names(serial, typed, ix, t);
        lock.lock();
        if (want_serial_ == serial && index_ == ix) done_serial_ = serial;  // (a new list came meanwhile: it is searched again)
    }
    busy_ = false;
    if (want_serial_ == done_serial_) settled_.notify_all();
}

void Finder::walk_job(const CancelToken& t) {
    std::unique_lock lock(mu_);
    if (!want_index_ || t.cancelled()) return;
    want_index_ = false;
    indexing_ = true;
    const std::string root = want_root_;
    const FinderOptions o = opt_;
    lock.unlock();
    std::shared_ptr<FileIndex> ix = walk(root, o, t.epoch(), t.generation(), hooks_);
    lock.lock();
    indexing_ = false;
    if (t.current()) {
        index_ = std::move(ix);
        if (live_) {  // what was searched for is searched for again, in the new list (after the search under way, if one is)
            done_serial_ = 0;
            post_search(false);
        }
        const std::function<void()> tell = notify_;
        lock.unlock();
        if (tell) tell();
        lock.lock();
    }
    if (!busy_ && !want_index_ && !indexing_ && want_serial_ == done_serial_) settled_.notify_all();
}

}  // namespace blit
