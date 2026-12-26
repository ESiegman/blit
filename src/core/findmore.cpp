#include "findmore.hpp"

#include <dirent.h>
#include <sys/stat.h>

#include <algorithm>
#include <cctype>
#include <cstring>
#include <memory>
#include <mutex>
#include <string>
#include <unordered_map>
#include <unordered_set>

#include "remote.hpp"
#include "vim.hpp"

namespace blit {

namespace {

// The lines a phrase or pattern is on, each with how many matches start
// there (all of them are found, one after another, as :s finds them).
bool grep_lines(std::string_view text, const Vim::Pattern& pat, u32 file, size_t room, std::vector<FindHit>* out) {
    if (std::memchr(text.data(), 0, std::min<size_t>(text.size(), 8192))) return false;  // not text
    size_t counted_to = 0, line_end = 0;
    u32 line_no = 0;
    bool any = false;
    Vim::each_whole(text, pat, 0, text.size() + 1, false, [&](const RegexMatch& m) {
        const size_t at = static_cast<size_t>(std::min<u64>(m.start, text.size()));
        if (any && at <= line_end) {  // (on the line of the last one: up to its "\n")
            ++out->back().count;
            return true;
        }
        if (room == 0) return false;
        size_t ls = at == 0 ? std::string_view::npos : text.rfind('\n', at - 1);
        ls = ls == std::string_view::npos ? 0 : ls + 1;
        size_t le = text.find('\n', at);
        if (le == std::string_view::npos) le = text.size();
        line_no += static_cast<u32>(std::count(text.begin() + static_cast<std::ptrdiff_t>(counted_to), text.begin() + static_cast<std::ptrdiff_t>(ls), '\n'));
        counted_to = ls;
        std::string_view line = text.substr(ls, le - ls);
        if (!line.empty() && line.back() == '\r') line.remove_suffix(1);
        FindHit h;
        h.file = file;
        h.line = line_no;
        h.col = static_cast<u32>(std::min(at - ls, line.size()));
        // (A very long line is kept from a little before the match on.)
        size_t from = h.col > 200 ? h.col - 80 : 0;
        while (from > 0 && (static_cast<u8>(line[from]) & 0xC0) == 0x80) --from;
        h.text = std::string(line.substr(from, 600));
        out->push_back(std::move(h));
        --room;
        any = true;
        line_end = le;
        return true;
    });
    return true;
}

// A phrase or a pattern as Vim reads it.
class VimPattern final : public TextPattern {
public:
    VimPattern(std::string_view typed, TextQuery how) : pat_(Vim::make_pattern(typed, how.regex, how.exact, how.word)) {
        len_ = pat_.bad() || pat_.empty() ? 0 : how.regex ? std::max<size_t>(typed.size(), 2) : typed.size();
        runs_ = pat_.re ? pat_.re->overruns() : 0;
    }
    size_t length() const override { return len_; }
    bool lines(std::string_view text, u32 file, size_t room, std::vector<FindHit>* out) const override { return grep_lines(text, pat_, file, room, out); }
    u32 count(std::string_view line, size_t* first) const override {
        u32 n = 0;
        Vim::each_whole(line, pat_, 0, line.size() + 1, false, [&](const RegexMatch& x) {
            if (*first == std::string_view::npos) *first = static_cast<size_t>(x.start);
            ++n;
            return true;
        });
        return n;
    }
    std::string required() const override { return pat_.re ? pat_.re->required() : pat_.text; }
    bool overran() const override { return pat_.re && pat_.re->overruns() != runs_; }

private:
    Vim::Pattern pat_;
    size_t len_ = 0;
    u32 runs_ = 0;
};

bool elsewhere(std::string_view path) { return is_remote(path); }

void walk_elsewhere(const std::string& root, const FinderOptions& o, FileIndex* ix) {
    std::string there;
    u32 id = 0;
    const std::shared_ptr<Remote> r = remote_for(root, &there, kRemoteWaitMs);
    while (there.size() > 1 && there.back() == '/') there.pop_back();
    if (r && r->walk(there, o, ix, &id)) {
        ix->remote_walk = id;
        ix->walked = std::make_shared<const FinderOptions>(o);
    } else {
        ix->root = root;
        ix->error = remote_error(root);  // (said by a search of it, not taken for a folder with nothing in it)
        if (!ix->error.empty()) ix->error[0] = static_cast<char>(std::toupper(static_cast<unsigned char>(ix->error[0])));
    }
}

void walk_more(FileIndex* ix, const FinderOptions& o, const std::atomic<u64>* epoch, u64 mine, const FinderHooks& hooks) {
    // (The session's other folders: each walked as the first, under the path
    // to it. Of one inside another, or around it, only the files not listed yet.)
    if (!o.also.empty() && !ix->truncated) {
        FinderOptions one = o;
        one.also.clear();
        std::vector<std::string> walked{ix->root};
        const auto within = [](const std::string& a, const std::string& b) { return a.starts_with(b) && (a.size() == b.size() || b.ends_with('/') || a[b.size()] == '/'); };
        for (const std::string& more : o.also) {
            if (more.empty() || is_remote(more) || more == ix->root || (epoch && epoch->load(std::memory_order_relaxed) != mine)) continue;
            one.max_files = o.max_files > ix->offs.size() ? static_cast<u32>(o.max_files - ix->offs.size()) : 0;
            if (!one.max_files) break;
            const std::shared_ptr<FileIndex> sub = Finder::walk(more, one, epoch, mine, &hooks);
            const std::string prefix = relative_to(ix->root, sub->root) + "/";
            std::unordered_set<std::string> listed;
            if (std::ranges::any_of(walked, [&](const std::string& w) { return within(w, sub->root) || within(sub->root, w); }))
                for (size_t i = 0; i < ix->offs.size(); ++i) listed.insert(index_path(*ix, std::string_view(ix->names).substr(ix->offs[i], (i + 1 < ix->offs.size() ? ix->offs[i + 1] : ix->names.size()) - ix->offs[i])));
            walked.push_back(sub->root);
            for (size_t i = 0; i < sub->size(); ++i) {
                if (!listed.empty() && listed.contains(index_path(*sub, sub->path(i)))) continue;
                ix->offs.push_back(static_cast<u32>(ix->names.size()));
                ix->names += prefix;
                ix->names += sub->path(i);
            }
            ix->truncated |= sub->truncated;
        }
    }
    // (What the build made that one opens by name, in the build folders
    // left out above: an ELF, its HEX or BIN, the linker's map. A few
    // levels down, a few hundred at most; after the rest, for Go to file.)
    if (!ix->truncated && (!epoch || epoch->load(std::memory_order_relaxed) == mine)) {
        static constexpr std::string_view kOutputs[] = {".elf", ".axf", ".hex", ".ihex", ".bin", ".uf2", ".map", ".srec", ".bit", ".dfu"};
        auto output = [](std::string_view name) {
            return std::ranges::any_of(kOutputs, [&](std::string_view e) { return name.size() > e.size() && name.ends_with(e); });
        };
        auto build_folder = [](std::string_view name) {
            return name == "build" || name == "target" || name.starts_with("build-") || name.starts_with("cmake-build-");
        };
        std::vector<std::string> made;
        auto down = [&](auto&& self, const std::string& rel, int depth) -> void {
            DIR* d = ::opendir((ix->root + "/" + rel).c_str());
            if (!d) return;
            std::vector<std::pair<std::string, bool>> here;
            while (const dirent* e = ::readdir(d)) {
                const std::string_view name = e->d_name;
                if (name.starts_with('.')) continue;
                bool dir = e->d_type == DT_DIR;
                if (e->d_type == DT_UNKNOWN) {
                    struct stat st;
                    if (::lstat((ix->root + "/" + rel + std::string(name)).c_str(), &st) != 0) continue;
                    dir = S_ISDIR(st.st_mode);
                    if (!dir && !S_ISREG(st.st_mode)) continue;
                } else if (!dir && e->d_type != DT_REG) {
                    continue;
                }
                if (dir ? depth < 4 && name != "CMakeFiles" && name != "_deps" : output(name)) here.emplace_back(std::string(name), dir);
            }
            ::closedir(d);
            std::ranges::sort(here);
            for (const auto& [name, dir] : here) {
                if (made.size() >= 256) return;
                if (dir) self(self, rel + name + "/", depth + 1);
                else made.push_back(rel + name);
            }
        };
        if (DIR* d = ::opendir(ix->root.c_str())) {
            std::vector<std::string> tops;
            while (const dirent* e = ::readdir(d))
                if ((e->d_type == DT_DIR || e->d_type == DT_UNKNOWN) && build_folder(e->d_name)) {
                    struct stat st;  // (not a link to one, where the file system does not say)
                    if (e->d_type == DT_DIR || (::lstat((ix->root + "/" + e->d_name).c_str(), &st) == 0 && S_ISDIR(st.st_mode))) tops.emplace_back(e->d_name);
                }
            ::closedir(d);
            std::ranges::sort(tops);
            for (const std::string& t : tops) down(down, t + "/", 0);
        }
        if (!made.empty()) {
            ix->outputs = static_cast<u32>(ix->offs.size());
            for (const std::string& out : made) {
                ix->offs.push_back(static_cast<u32>(ix->names.size()));
                ix->names += out;
            }
            ix->outputs_end = static_cast<u32>(ix->offs.size());
        }
    }
}

std::unique_ptr<TextPattern> pattern(std::string_view typed, TextQuery how) { return std::make_unique<VimPattern>(typed, how); }

// A list its agent no longer has (it keeps the last few, and an agent
// started again has none), listed there again: the new list's number, and
// each file's place in the one from that in the other.
struct Relisted {
    std::string root;
    u32 was = 0, now = 0;
    std::vector<u32> to_new, to_old;  // (~0: not in it)
};

std::shared_ptr<const Relisted> relist(Remote& r, const std::string& there, const FileIndex& ix) {
    FileIndex now;
    auto out = std::make_shared<Relisted>();
    if (!ix.walked || !r.walk(there, *ix.walked, &now, &out->now)) return nullptr;
    out->root = ix.root, out->was = ix.remote_walk;
    std::unordered_map<std::string_view, u32> places;
    for (size_t i = 0; i < ix.size(); ++i) places.emplace(ix.path(i), static_cast<u32>(i));
    out->to_new.assign(ix.size(), ~0u);
    out->to_old.assign(now.size(), ~0u);
    for (size_t i = 0; i < now.size(); ++i)
        if (const auto it = places.find(now.path(i)); it != places.end()) out->to_old[i] = it->second, out->to_new[it->second] = static_cast<u32>(i);
    return out;
}

std::mutex relisted_mu;
std::vector<std::shared_ptr<const Relisted>> relisted;  // (the last few)

bool grep_elsewhere(const FileIndex& ix, const std::vector<u32>* among, const std::string& asked, u64 max_bytes, size_t room, bool no_generated, std::vector<FindHit>* hits,
                    std::vector<u32>* files, bool* capped, u64* too_big, const std::function<bool()>& stopped, std::string* why) {
    std::string there;
    const std::shared_ptr<Remote> r = remote_for(ix.root, &there, kRemoteWaitMs);
    while (there.size() > 1 && there.back() == '/') there.pop_back();
    auto kept = [&]() -> std::shared_ptr<const Relisted> {
        std::lock_guard lock(relisted_mu);
        const auto it = std::ranges::find_if(relisted, [&](const auto& x) { return x->was == ix.remote_walk && x->root == ix.root; });
        return it == relisted.end() ? nullptr : *it;
    };
    // The list as it was first, then as it has been listed since, and then listed again (once).
    for (int turn = 0; r && turn < 2; ++turn) {
        bool gone = false;
        std::shared_ptr<const Relisted> now = kept();
        if (!now) {
            if (r->grep(ix.remote_walk, among, asked, max_bytes, static_cast<u32>(room), no_generated, hits, files, capped, too_big, stopped, &gone)) return true;
        } else {
            std::vector<u32> only;
            if (among)
                for (const u32 f : *among)
                    if (f < now->to_new.size() && now->to_new[f] != ~0u) only.push_back(now->to_new[f]);
            if (among && only.empty()) return hits->clear(), files->clear(), *capped = false, *too_big = 0, true;  // (none of them is there now)
            if (r->grep(now->now, among ? &only : nullptr, asked, max_bytes, static_cast<u32>(room), no_generated, hits, files, capped, too_big, stopped, &gone)) {
                auto place = [&](u32 f) { return f < now->to_old.size() ? now->to_old[f] : ~0u; };
                for (FindHit& h : *hits) h.file = place(h.file);
                for (u32& f : *files) f = place(f);
                std::erase_if(*hits, [](const FindHit& h) { return h.file == ~0u; });  // (a file made since the list was)
                std::erase(*files, ~0u);
                return true;
            }
        }
        if (!gone || turn == 1) break;
        now = relist(*r, there, ix);
        if (!now) break;
        std::lock_guard lock(relisted_mu);
        std::erase_if(relisted, [&](const auto& x) { return x->was == ix.remote_walk && x->root == ix.root; });
        relisted.push_back(std::move(now));
        if (relisted.size() > 4) relisted.erase(relisted.begin());
    }
    *why = remote_error(ix.root);
    if (why->empty()) *why = "the files there could not be searched";
    return false;
}

}  // namespace

const FinderHooks& finder_hooks() {
    static const FinderHooks hooks{elsewhere, walk_elsewhere, walk_more, pattern, grep_elsewhere};
    return hooks;
}

bool grep_pattern(std::string_view text, std::string_view typed, TextQuery how, u32 file, size_t room, std::vector<FindHit>* out) {
    const Vim::Pattern pat = Vim::make_pattern(typed, how.regex, how.exact);
    if (pat.bad() || pat.empty()) return true;
    return grep_lines(text, pat, file, room, out);
}

}  // namespace blit
