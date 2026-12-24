#include "gittree.hpp"

#include "remote.hpp"

#include <algorithm>
#include <atomic>
#include <charconv>
#include <chrono>
#include <mutex>
#include <unordered_map>
#include <unordered_set>

namespace blit {

std::vector<GitTreeEntry> git_tree_read(std::string_view z) {
    std::vector<GitTreeEntry> out;
    while (!z.empty()) {
        const size_t nul = z.find('\0');
        const std::string_view rec = z.substr(0, nul);
        z = nul == std::string_view::npos ? std::string_view() : z.substr(nul + 1);
        // ("100644 blob 3f2a...\tsrc/app.cpp")
        const size_t tab = rec.find('\t'), a = rec.find(' '), b = a == std::string_view::npos ? a : rec.find(' ', a + 1);
        if (tab == std::string_view::npos || b == std::string_view::npos || b > tab || tab + 1 >= rec.size()) continue;
        const std::string_view mode = rec.substr(0, a);
        GitTreeEntry e;
        e.kind = mode == "120000" ? GitTreeEntry::kLink : mode == "160000" ? GitTreeEntry::kModule : mode.starts_with("04") ? GitTreeEntry::kFolder : mode == "100755" ? GitTreeEntry::kProgram : GitTreeEntry::kFile;
        e.hash = rec.substr(b + 1, tab - b - 1);
        e.path = rec.substr(tab + 1);
        out.push_back(e);
    }
    return out;
}

bool git_object_next(std::string_view* out, bool bodies, GitObjectAt* o) {
    const size_t nl = out->find('\n');
    if (nl == std::string_view::npos) return false;
    const std::string_view line = out->substr(0, nl);
    *o = {};
    const size_t a = line.find(' '), b = line.rfind(' ');
    if (a == std::string_view::npos) return false;
    o->hash = line.substr(0, a);
    if (a == b) {  // ("HASH missing")
        o->missing = true;
        out->remove_prefix(nl + 1);
        return line.substr(a + 1) == "missing";
    }
    const std::string_view n = line.substr(b + 1);
    if (std::from_chars(n.data(), n.data() + n.size(), o->size).ptr != n.data() + n.size()) return false;
    out->remove_prefix(nl + 1);
    if (!bodies) return true;
    if (out->size() < o->size) return false;
    o->bytes = out->substr(0, static_cast<size_t>(o->size));
    out->remove_prefix(static_cast<size_t>(o->size));
    if (out->starts_with('\n')) out->remove_prefix(1);
    return true;
}

namespace {

constexpr u64 kKeptMost = 64u << 20;    // (the last file read, kept: one is often asked for in parts)
constexpr u64 kBatchMost = 32u << 20;   // (files read by one git, by their bytes)
constexpr size_t kGrepWord = 2;         // (a word shorter than this narrows nothing)

std::string first_line(std::string_view s) { return std::string(s.substr(0, s.find('\n'))); }

class GitTree final : public TreeHost {
public:
    GitTree(std::string repo, std::string rev, GitTreeCaller git) : repo_(std::move(repo)), rev_(std::move(rev)), git_(std::move(git)) {}

    bool open(std::stop_token stop, std::string* why) override {
        if (rev_.empty() || rev_.starts_with('-') || rev_.find('\n') != std::string::npos) return *why = "\"" + rev_ + "\" is no revision", false;
        const std::string name = tree_label(git_address(repo_, rev_));
        // (Its tree, and when it was committed: a tree alone has no such time.)
        GitRan tree = git_({"rev-parse", "--verify", "--quiet", rev_ + "^{tree}"}, {}, stop);
        if (tree.code != 0) {
            const std::string said = first_line(tree.err);
            return *why = said.empty() ? "There is no " + name + ": git knows no such revision there" : name + ": " + said, false;
        }
        tree_ = first_line(tree.out);
        const GitRan when = git_({"show", "-s", "--format=%ct", rev_ + "^{commit}"}, {}, stop);
        i64 s = 0;
        if (when.code == 0) std::from_chars(when.out.data(), when.out.data() + when.out.size(), s);
        modified_ns_ = std::max<i64>(s, 1) * 1'000'000'000;
        GitRan r = git_({"ls-tree", "-r", "-t", "-z", "--full-tree", tree_}, {}, stop);
        if (r.code != 0) return *why = name + ": " + (r.err.empty() ? std::string("git ls-tree failed") : first_line(r.err)), false;
        listed_ = std::move(r.out);
        const std::vector<GitTreeEntry> all = git_tree_read(listed_);
        entries_.reserve(all.size());
        std::string links;
        std::vector<size_t> link_at;
        for (const GitTreeEntry& e : all) {
            Entry x;
            x.path = std::string(e.path);
            // (A submodule: its commit's files are in its own repository. A folder with nothing in it, as a checkout has it.)
            x.kind = e.kind == GitTreeEntry::kFolder || e.kind == GitTreeEntry::kModule ? kFolder : e.kind == GitTreeEntry::kLink ? kLink : kFile;
            x.id = hashes_.size();
            hashes_.push_back(e.hash);
            if (x.kind == kLink) links += std::string(e.hash) + "\n", link_at.push_back(entries_.size());
            entries_.push_back(std::move(x));
        }
        if (!link_at.empty()) {
            const GitRan to = git_({"cat-file", "--batch"}, links, stop);
            std::string_view rest = to.out;
            GitObjectAt o;
            for (const size_t i : link_at) {
                if (!git_object_next(&rest, true, &o)) break;
                entries_[i].link = std::string(o.bytes);
            }
        }
        ready();
        return !stop.stop_requested();
    }

    // A branch or a tag may have moved on since: asked every two seconds at
    // most, and not of a repository on another machine (a round trip each).
    // A hash is always of the same files.
    bool stale() override {
        if ((rev_.size() >= 40 && rev_.find_first_not_of("0123456789abcdef") == std::string::npos) || is_remote(repo_)) return false;
        const auto now = std::chrono::steady_clock::now().time_since_epoch();
        if (now - std::chrono::steady_clock::duration(asked_.exchange(now.count())) < std::chrono::seconds(2)) return false;
        const GitRan r = git_({"rev-parse", "--verify", "--quiet", rev_ + "^{tree}"}, {}, {});
        return r.code == 0 && first_line(r.out) != tree_;
    }

    std::string mark(const Entry& e) const override { return e.kind == kFolder ? std::string() : std::string(hashes_[e.id]); }

    // As git itself would add them: line ends, LFS and the other filters
    // that the repository's own files go through count as no change.
    std::vector<std::string> marks_of(const std::string& folder, const std::vector<std::string>& files, std::stop_token stop) const override {
        std::string host, other, there, dir;
        const bool far = split_remote(repo_, &host, &there);
        if (split_remote(folder, &other, &dir) != far || host != other) return {};
        if (!far) there = repo_, dir = folder;
        const bool own = dir == there || dir.starts_with(there + "/");
        std::string asked;
        for (const std::string& f : files) {
            if (f.find('\n') != std::string::npos) return {};
            asked += (own ? (dir.size() > there.size() ? dir.substr(there.size() + 1) + "/" : std::string()) : dir + "/") + f + "\n";
        }
        std::vector<std::string> args{"hash-object", "--stdin-paths"};
        if (!own) args.insert(args.begin() + 1, "--no-filters");
        const GitRan r = git_(args, asked, stop);
        std::vector<std::string> out;
        std::string_view rest = r.out;
        for (size_t nl; (nl = rest.find('\n')) != std::string_view::npos; rest.remove_prefix(nl + 1)) out.emplace_back(rest.substr(0, nl));
        if (r.code != 0 || out.size() != files.size()) out.clear();
        return out;
    }

    void take_all(const std::vector<const Entry*>& files, u64 most, const Got& got, std::stop_token stop) override {
        sizes(files, stop);
        for (size_t i = 0; i < files.size();) {
            std::string ask;
            u64 bytes = 0;
            size_t end = i;
            for (; end < files.size() && (end == i || bytes < kBatchMost); ++end)
                if (const u64 n = size_known(*files[end]); files[end]->kind != kLink && n <= most) ask += std::string(hashes_[files[end]->id]) + "\n", bytes += n;
            const GitRan r = ask.empty() ? GitRan{} : git_({"cat-file", "--batch"}, ask, stop);
            if (stop.stop_requested()) return;
            std::string_view rest = r.out;
            for (; i < end; ++i) {
                const Entry& e = *files[i];
                std::string body;
                bool ok = e.kind == kLink;
                if (ok) body = e.link;
                else if (GitObjectAt o; size_known(e) <= most && git_object_next(&rest, true, &o) && !o.missing) ok = true, body = std::string(o.bytes);
                if (!got(e, ok ? &body : nullptr)) return;
            }
        }
    }

protected:
    bool take(const Entry& e, std::string* out, std::string* why, std::stop_token stop) override {
        {
            std::lock_guard lock(mu_);
            if (kept_id_ == e.id && !kept_.empty()) return *out = kept_, true;
        }
        GitRan r = git_({"cat-file", "blob", std::string(hashes_[e.id])}, {}, stop);
        if (r.code != 0) return *why = first_line(r.err), false;
        *out = std::move(r.out);
        std::lock_guard lock(mu_);
        size_[hashes_[e.id]] = out->size();
        if (out->size() <= kKeptMost) kept_id_ = e.id, kept_ = *out;
        return true;
    }

    u64 size(const Entry& e) override {
        sizes({&e}, {});
        const u64 n = size_known(e);
        return n == ~0ull ? 0 : n;
    }

    std::vector<const Entry*> with_words(std::vector<const Entry*> files, const std::vector<std::string>& words, std::stop_token stop) override {
        // (-a: whether a file is text is for the search to say, not for .gitattributes.)
        std::vector<std::string> args{"grep", "-l", "-z", "-a", "-F", "-i", "--no-color", "--full-name"};
        bool any = false;
        for (const std::string& w : words) {
            // (Other than ASCII, git's idea of a letter's two cases may not be blit's.)
            if (w.size() < kGrepWord || std::ranges::any_of(w, [](char c) { return static_cast<u8>(c) >= 0x80 || c == '\n' || c == '\0'; })) continue;
            if (any) args.emplace_back("--and");
            args.insert(args.end(), {"-e", w});
            any = true;
        }
        if (!any) return files;
        args.push_back(tree_);
        const GitRan r = git_(args, {}, stop);
        if (r.code != 0 && r.code != 1) return files;  // (an older git, a tree of a partial clone: all of them read)
        std::unordered_set<std::string_view> have;
        const std::string_view all = r.out;
        for (size_t at = 0; at < all.size();) {
            const size_t nul = std::min(all.find('\0', at), all.size());
            std::string_view name = all.substr(at, nul - at);  // ("TREE:src/app.cpp")
            if (name.starts_with(tree_)) name.remove_prefix(std::min(name.size(), tree_.size() + 1));
            have.insert(name);
            at = nul + 1;
        }
        std::erase_if(files, [&](const Entry* e) { return !have.contains(e->path); });
        return files;
    }

private:
    u64 size_known(const Entry& e) const {
        std::lock_guard lock(mu_);
        const auto it = size_.find(hashes_[e.id]);
        return it == size_.end() ? ~0ull : it->second;
    }
    void sizes(const std::vector<const Entry*>& files, std::stop_token stop) {
        std::string ask;
        {
            std::lock_guard lock(mu_);
            for (const Entry* e : files)
                if (e->kind == kFile && !size_.contains(hashes_[e->id])) ask += std::string(hashes_[e->id]) + "\n";
        }
        if (ask.empty()) return;
        const GitRan r = git_({"cat-file", "--batch-check"}, ask, stop);
        std::string_view rest = r.out;
        GitObjectAt o;
        std::unordered_map<std::string_view, u64> said;
        while (git_object_next(&rest, false, &o))
            if (!o.missing) said[o.hash] = o.size;
        std::lock_guard lock(mu_);
        for (const Entry* e : files)
            if (const auto it = said.find(hashes_[e->id]); it != said.end()) size_[hashes_[e->id]] = it->second;
    }

    const std::string repo_, rev_;
    const GitTreeCaller git_;
    std::string tree_;                      // its hash
    std::atomic<i64> asked_{0};             // when a branch was last asked where it is (steady_clock's)
    std::string listed_;                    // what git said of it, the hashes' bytes
    std::vector<std::string_view> hashes_;  // by an entry's id
    mutable std::mutex mu_;
    std::unordered_map<std::string_view, u64> size_;  // by hash
    u64 kept_id_ = ~0ull;
    std::string kept_;
};

}  // namespace

std::shared_ptr<TreeHost> git_tree(const std::string& repo, const std::string& rev, GitTreeCaller git) { return std::make_shared<GitTree>(repo, rev, std::move(git)); }

}  // namespace blit
