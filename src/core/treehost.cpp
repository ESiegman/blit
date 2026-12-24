#include "treehost.hpp"

#include <sys/stat.h>
#include <unistd.h>

#include <algorithm>
#include <cstdlib>
#include <climits>
#include <format>
#include <mutex>
#include <set>

#include "finder.hpp"
#include "fuzzy.hpp"
#include "remote.hpp"
#include "vfs.hpp"

namespace blit {

// ---------------------------------------------------------------- addresses

namespace {

constexpr std::string_view kGit = "git://", kFw = "fw://";

// One part of an address: what is no letter, digit or one of "-._~" as %XX.
std::string part_written(std::string_view s) {
    std::string out;
    for (const char ch : s) {
        const u8 c = static_cast<u8>(ch);
        if ((c >= '0' && c <= '9') || (c >= 'A' && c <= 'Z') || (c >= 'a' && c <= 'z') || c == '-' || c == '.' || c == '_' || c == '~') out += ch;
        else out += std::format("%{:02X}", c);
    }
    return out;
}

std::string part_read(std::string_view s) {
    const auto digit = [](char c) { return c >= '0' && c <= '9' ? c - '0' : c >= 'A' && c <= 'F' ? c - 'A' + 10 : c >= 'a' && c <= 'f' ? c - 'a' + 10 : -1; };
    std::string out;
    for (size_t i = 0; i < s.size(); ++i) {
        if (s[i] == '%' && i + 2 < s.size() && digit(s[i + 1]) >= 0 && digit(s[i + 2]) >= 0) {
            out += static_cast<char>(digit(s[i + 1]) * 16 + digit(s[i + 2]));
            i += 2;
        } else {
            out += s[i];
        }
    }
    return out;
}

// What an address may be of: a whole path, here or on another machine.
bool whole_path(std::string_view p) { return p.starts_with('/') || p.find("://") != std::string_view::npos; }

std::string_view leaf(std::string_view p) {
    while (p.size() > 1 && p.back() == '/') p.remove_suffix(1);
    return p.substr(p.rfind('/') + 1);
}

int kind_here(const std::string& path) {
    struct stat st;
    return ::stat(path.c_str(), &st) != 0 ? 0 : S_ISDIR(st.st_mode) ? 2 : S_ISREG(st.st_mode) ? 1 : 3;
}

std::string current_folder() {
    char buf[PATH_MAX];
    return ::getcwd(buf, sizeof buf) ? buf : "/";
}

// (As typed: from the home folder, or the current one.)
std::string from_here(std::string_view p) {
    if (p == "~" || p.starts_with("~/")) {
        const char* home = std::getenv("HOME");
        return std::string(home ? home : "") + std::string(p.substr(1));
    }
    while (p.starts_with("./")) p.remove_prefix(2);
    return p.starts_with('/') ? std::string(p) : current_folder() + "/" + std::string(p);
}

}  // namespace

bool tree_address(std::string_view path) { return path.starts_with(kGit) || path.starts_with(kFw); }

bool tree_address_read(std::string_view address, TreeAddress* out) {
    if (!tree_address(address)) return false;
    const size_t colon = address.find("://");
    TreeAddress a;
    a.scheme = std::string(address.substr(0, colon));
    address.remove_prefix(colon + 3);
    const size_t slash = address.find('/');
    std::string_view host = address.substr(0, slash);
    a.path = slash == std::string_view::npos ? std::string("/") : std::string(address.substr(slash));
    if (a.scheme == "git") {
        const size_t at = host.rfind('@');
        if (at == std::string_view::npos || at == 0) return false;
        a.rev = part_read(host.substr(0, at));
        host.remove_prefix(at + 1);
    }
    a.of = part_read(host);
    if (!whole_path(a.of)) return false;
    *out = std::move(a);
    return true;
}

bool tree_here(std::string_view path) {
    TreeAddress a;
    if (!tree_address_read(path, &a)) return false;
    return a.of.starts_with('/') || tree_here(a.of);
}

std::string git_address(std::string_view repo, std::string_view rev, std::string_view path) {
    return std::format("{}{}@{}{}{}", kGit, part_written(rev), part_written(repo), path.starts_with('/') ? "" : "/", path);
}

std::string fw_address(std::string_view image, std::string_view path) {
    return std::format("{}{}{}{}", kFw, part_written(image), path.starts_with('/') ? "" : "/", path);
}

std::string tree_address_whole(const std::string& typed) {
    TreeAddress a;
    if (!tree_address(typed) || tree_address_read(typed, &a)) return typed;
    if (typed.starts_with(kFw)) {
        const std::string_view rest = std::string_view(typed).substr(kFw.size());
        if (rest.empty()) return typed;
        if (rest.find("://") != std::string_view::npos) return fw_address(rest);  // (an image elsewhere: not looked for)
        const std::string full = from_here(rest);
        // (The shortest start of it that is a file.)
        for (size_t slash = full.find('/', 1);; slash = full.find('/', slash + 1)) {
            const std::string head = full.substr(0, slash);
            const int kind = kind_here(head);
            if (kind == 1) return fw_address(head, slash == std::string::npos ? "/" : std::string_view(full).substr(slash));
            if (slash == std::string::npos || kind == 0) return fw_address(full);
        }
    }
    const std::string_view rest = std::string_view(typed).substr(kGit.size());
    const auto split = [](std::string_view after, std::string* rev) {  // "REV/path"
        const size_t slash = after.find('/');
        *rev = part_read(after.substr(0, slash));
        return slash == std::string_view::npos ? std::string("/") : std::string(after.substr(slash));
    };
    std::string rev, path;
    for (size_t at = rest.find('@'); at != std::string_view::npos; at = rest.find('@', at + 1)) {
        if (at == 0) continue;
        const std::string repo = rest.substr(0, at).find("://") != std::string_view::npos ? std::string(rest.substr(0, at)) : from_here(rest.substr(0, at));
        if (repo.find("://") == std::string::npos && kind_here(repo) != 2) continue;
        path = split(rest.substr(at + 1), &rev);
        return rev.empty() ? typed : git_address(repo, rev, path);
    }
    // (The revision first, as an address made whole has it: REV@/repo/path,
    // the repository the nearest one above the path.)
    if (const size_t at = std::min(rest.find("@/"), rest.find("@~/")); at != std::string_view::npos && at > 0) {
        const std::string full = from_here(rest.substr(at + 1));
        for (std::string dir = full; dir != "/" && dir != "."; dir = dir_of(dir))
            if (kind_here(dir + "/.git") || kind_here(dir + "/.jj")) return git_address(dir, part_read(rest.substr(0, at)), std::string_view(full).substr(dir.size()));
    }
    path = split(rest, &rev);
    if (rev.empty()) return typed;
    for (std::string dir = current_folder();; dir = dir_of(dir))
        if (kind_here(dir + "/.git") || kind_here(dir + "/.jj")) return git_address(dir, rev, path);
        else if (dir == "/" || dir == ".") return git_address(current_folder(), rev, path);
}

std::string tree_label(std::string_view address) {
    TreeAddress a;
    if (!tree_address_read(address, &a)) return std::string(address);
    const std::string of = std::string(leaf(tree_address(a.of) ? std::string_view(tree_shown(a.of)) : std::string_view(a.of)));
    if (a.scheme != "git") return of;
    const bool hash = a.rev.size() >= 40 && a.rev.find_first_not_of("0123456789abcdef") == std::string::npos;
    return of + " at " + (hash ? a.rev.substr(0, 10) : a.rev);
}

std::string tree_shown(std::string_view path) {
    TreeAddress a;
    if (!tree_address_read(path, &a)) return std::string(path);
    return tree_label(path) + (a.path == "/" ? std::string() : a.path);
}

// ---------------------------------------------------------------- a tree

namespace {

// Paths in order, each folder just before what is in it ('/' before any other letter).
bool path_before(std::string_view a, std::string_view b) {
    const auto [x, y] = std::ranges::mismatch(a, b);
    if (x == a.end() || y == b.end()) return x == a.end() && y != b.end();
    if (*x == '/' || *y == '/') return *x == '/' && *y != '/';
    return static_cast<u8>(*x) < static_cast<u8>(*y);
}

std::string_view bare(std::string_view path) {
    while (path.starts_with('/')) path.remove_prefix(1);
    while (path.ends_with('/')) path.remove_suffix(1);
    return path;
}

}  // namespace

void TreeHost::ready() {
    std::set<std::string, std::less<>> folders;
    for (const Entry& e : entries_)
        if (e.kind == kFolder) folders.insert(e.path);
    std::vector<Entry> more;
    for (const Entry& e : entries_)
        for (size_t slash = e.path.rfind('/'); slash != std::string::npos && slash > 0; slash = e.path.rfind('/', slash - 1)) {
            const std::string_view up = std::string_view(e.path).substr(0, slash);
            if (folders.contains(up)) break;
            folders.emplace(up);
            Entry f;
            f.path = std::string(up), f.kind = kFolder;
            more.push_back(std::move(f));
        }
    std::ranges::move(more, std::back_inserter(entries_));
    std::ranges::stable_sort(entries_, [](const Entry& a, const Entry& b) { return path_before(a.path, b.path); });
    // (One name twice: the first of them.)
    const auto twice = std::ranges::unique(entries_, [](const Entry& a, const Entry& b) { return a.path == b.path; });
    entries_.erase(twice.begin(), twice.end());
}

const TreeHost::Entry* TreeHost::exact(std::string_view path) const {
    const auto it = std::ranges::lower_bound(entries_, path, path_before, [](const Entry& e) { return std::string_view(e.path); });
    return it != entries_.end() && it->path == path ? &*it : nullptr;
}

std::pair<size_t, size_t> TreeHost::range(std::string_view folder) const {
    if (folder.empty()) return {0, entries_.size()};
    const auto first = std::ranges::upper_bound(entries_, folder, path_before, [](const Entry& e) { return std::string_view(e.path); });
    const auto last = std::partition_point(first, entries_.end(), [&](const Entry& e) { return e.path.size() > folder.size() && e.path.starts_with(folder) && e.path[folder.size()] == '/'; });
    return {static_cast<size_t>(first - entries_.begin()), static_cast<size_t>(last - entries_.begin())};
}

const TreeHost::Entry* TreeHost::find(std::string_view path, int* links) const {
    // (Counted over all of the path, those of a link's own too: an image nobody vouches for may lead them in circles.)
    int most = 40;
    if (!links) links = &most;
    static const Entry top{.path = {}, .kind = kFolder, .top = 0, .id = 0, .link = {}};
    const Entry* at = &top;
    std::string_view rest = bare(path);
    while (!rest.empty()) {
        const size_t slash = rest.find('/');
        const std::string_view name = rest.substr(0, slash);
        rest = slash == std::string_view::npos ? std::string_view() : rest.substr(slash + 1);
        if (name.empty() || name == ".") continue;
        if (name == "..") {
            const size_t up = at->path.rfind('/');
            at = up == std::string::npos ? &top : exact(std::string_view(at->path).substr(0, up));
            if (!at) return nullptr;
            continue;
        }
        const Entry* next = exact(at->path.empty() ? std::string(name) : at->path + "/" + std::string(name));
        if (!next) return nullptr;
        if (next->kind == kLink) {
            if (--*links < 0) return nullptr;
            const std::string from = next->link.starts_with('/') ? next->path.substr(0, next->top) : at->path;
            next = find(from + "/" + next->link, links);
            if (!next) return nullptr;
        }
        if (!rest.empty() && next->kind != kFolder) return nullptr;
        at = next;
    }
    return at;
}

bool TreeHost::stat(const std::string& path, RemoteStat* out) {
    *out = {};
    const Entry* e = find(path);
    if (!e) {  // (a link that leads out of the tree: a file, of where it leads)
        if (const Entry* l = exact(bare(path)); l && l->kind == kLink) out->kind = 1, out->size = l->link.size(), out->modified_ns = modified_ns_;
        return true;
    }
    out->kind = e->kind == kFolder ? 2 : 1;
    out->size = e->kind == kFolder ? 0 : size(*e);
    out->modified_ns = modified_ns_;
    return true;
}

int TreeHost::read(const std::string& path, u64 offset, u64 length, u64 most, std::string* out, std::stop_token stop) {
    out->clear();
    const Entry* e = find(path);
    std::string bytes, why;
    if (!e) {
        const Entry* l = exact(bare(path));
        if (!l || l->kind != kLink) return kReadNone;
        bytes = l->link;
    } else if (e->kind == kFolder) {
        return kReadNotFile;
    } else {
        const u64 all = size(*e);
        if (std::min(length, all - std::min(offset, all)) > most) return kReadTooBig;
        if (!take(*e, &bytes, &why, stop)) return stop.stop_requested() ? kFetchStopped : static_cast<int>(kReadFailed);
    }
    const u64 from = std::min<u64>(offset, bytes.size()), n = std::min<u64>(length, bytes.size() - from);
    if (n > most) return kReadTooBig;
    if (from == 0 && n == bytes.size()) *out = std::move(bytes);
    else out->assign(bytes, static_cast<size_t>(from), static_cast<size_t>(n));
    return kReadOk;
}

std::string TreeHost::realpath(const std::string& path) const {
    const Entry* e = find(path);
    return e ? "/" + e->path : path;
}

bool TreeHost::list(const std::string& path, std::vector<RemoteEntry>* out) const {
    out->clear();
    const Entry* dir = find(path);
    if (!dir || dir->kind != kFolder) return false;
    const auto [first, last] = range(dir->path);
    for (size_t i = first; i < last;) {
        const Entry& e = entries_[i];
        const Entry* to = e.kind == kLink ? find(e.path) : &e;
        out->push_back({e.path.substr(e.path.rfind('/') + 1), to && to->kind == kFolder});
        i = e.kind == kFolder ? range(e.path).second : i + 1;
    }
    return true;
}

std::vector<const TreeHost::Entry*> TreeHost::under(const std::string& folder) const {
    std::vector<const Entry*> out;
    const Entry* dir = find(folder);
    if (!dir || dir->kind != kFolder) return out;
    const auto [first, last] = range(dir->path);
    for (size_t i = first; i < last; ++i)
        if (entries_[i].kind != kFolder) out.push_back(&entries_[i]);
    return out;
}

bool TreeHost::walk(const std::string& root, const FinderOptions& o, FileIndex* ix, std::vector<u32>* files) const {
    ix->names.clear(), ix->offs.clear(), files->clear();
    const Entry* dir = find(root);
    if (!dir || dir->kind != kFolder) return false;
    FindScope out;  // (what the settings leave out; no .gitignore: what a commit or an image has is there on purpose)
    for (const std::string& rule : o.ignore)
        if (!rule.empty() && rule[0] != '#' && rule[0] != '!') out.exclude.push_back(rule);
    const size_t cut = dir->path.empty() ? 0 : dir->path.size() + 1;
    const auto [first, last] = range(dir->path);
    for (size_t i = first; i < last; ++i) {
        const Entry& e = entries_[i];
        if (e.kind == kFolder) continue;
        if (e.kind == kLink)
            if (const Entry* to = find(e.path); !to || to->kind == kFolder) continue;
        const std::string_view rel = std::string_view(e.path).substr(cut);
        if (!o.hidden && (rel.starts_with('.') || rel.find("/.") != std::string_view::npos)) continue;
        if (!out.exclude.empty() && !out.lets_in(rel)) continue;
        if (files->size() >= o.max_files) {
            ix->truncated = true;
            break;
        }
        ix->offs.push_back(static_cast<u32>(ix->names.size()));
        ix->names += rel;
        files->push_back(static_cast<u32>(i));
    }
    ix->offs.push_back(static_cast<u32>(ix->names.size()));
    return true;
}

void TreeHost::grep(const std::vector<u32>& files, const std::vector<u32>* only, const std::string& typed, u64 most_bytes, u32 most_lines, std::vector<FindHit>* hits,
                    std::vector<u32>* hit_files, bool* capped, const std::function<bool()>& stopped) {
    hits->clear(), hit_files->clear(), *capped = false;
    const std::vector<FuzzyTerm> terms = plain_terms(typed);
    if (terms.empty()) return;
    std::vector<const Entry*> ask;
    std::vector<std::pair<const Entry*, u32>> number;  // (each file's in the list, in the order of the entries)
    const auto add = [&](u32 f) {
        if (f >= files.size()) return;
        const Entry* e = &entries_[files[f]];
        if (e->kind == kLink) return;  // (its file is looked through under its own name)
        ask.push_back(e), number.emplace_back(e, f);
    };
    if (only)
        for (const u32 f : *only) add(f);
    else
        for (u32 f = 0; f < files.size(); ++f) add(f);
    std::ranges::sort(number);
    std::stop_source halt;
    std::vector<std::string> words;
    for (const FuzzyTerm& t : terms) words.push_back(t.text);
    if (stopped && stopped()) return;
    take_all(with_words(std::move(ask), words, halt.get_token()), most_bytes, [&](const Entry& e, const std::string* bytes) {
        if (stopped && stopped()) return false;
        if (!bytes) return true;
        const size_t before = hits->size();
        const u32 file = std::ranges::lower_bound(number, &e, {}, &std::pair<const Entry*, u32>::first)->second;
        Finder::grep(*bytes, terms, file, most_lines - before, hits);
        if (hits->size() > before) hit_files->push_back(file);
        if (hits->size() >= most_lines) return *capped = true, false;
        return true;
    }, halt.get_token());
    std::ranges::stable_sort(*hits, {}, [](const FindHit& h) { return std::pair(h.file, h.line); });
    std::ranges::sort(*hit_files);
}

void TreeHost::take_all(const std::vector<const Entry*>& files, u64 most, const Got& got, std::stop_token stop) {
    for (const Entry* e : files) {
        if (stop.stop_requested()) return;
        std::string bytes, why;
        const bool ok = e->kind == kLink ? (bytes = e->link, true) : size(*e) <= most && take(*e, &bytes, &why, stop);
        if (!got(*e, ok ? &bytes : nullptr)) return;
    }
}

// ---------------------------------------------------------------- who serves them

namespace {
std::mutex maker_mu;
std::function<std::shared_ptr<TreeHost>(const TreeAddress&)> maker;
}  // namespace

void set_tree_maker(std::function<std::shared_ptr<TreeHost>(const TreeAddress& a)> make) {
    std::lock_guard lock(maker_mu);
    maker = std::move(make);
}

std::shared_ptr<TreeHost> make_tree(const std::string& host) {
    std::function<std::shared_ptr<TreeHost>(const TreeAddress&)> make;
    {
        std::lock_guard lock(maker_mu);
        make = maker;
    }
    TreeAddress a;
    return make && tree_address_read(host, &a) ? make(a) : nullptr;
}

}  // namespace blit
