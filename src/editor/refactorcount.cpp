#include "refactorcount.hpp"

#include <sys/stat.h>

#include <algorithm>

#include "findmore.hpp"
#include "fsio.hpp"
#include "strutil.hpp"
#include "vfs.hpp"
#include "vim.hpp"

namespace blit {

namespace {

constexpr u64 kFileMost = 8u << 20;  // (as the search in files: a larger one is passed over)
constexpr size_t kLinesMost = 100'000;  // a search's lines in one file

}  // namespace

std::vector<RefactorReplace> refactor_replaced(const RefactorStep& s, std::string_view text) {
    std::vector<RefactorReplace> all, out;
    if (!s.to) return out;
    auto add = [&](const std::vector<std::string>& what, bool regex, bool word) {
        for (const std::string& w : what)
            if (const Vim::Pattern p = Vim::make_pattern(w, regex, true, word); !p.bad() && !p.empty())
                Vim::replace_each(text, p, *s.to, regex, [&](u64 start, u64 end, std::string&& now) { all.push_back({start, end, std::move(now)}); });
    };
    add(s.words, false, true);
    add(s.texts, false, false);
    add(s.patterns, true, false);
    // (Of two over each other the one that starts first, then the longer.)
    std::ranges::stable_sort(all, [](const RefactorReplace& a, const RefactorReplace& b) { return a.start != b.start ? a.start < b.start : a.end > b.end; });
    for (RefactorReplace& r : all)
        if (out.empty() || r.start >= out.back().end) out.push_back(std::move(r));
    return out;
}

std::shared_ptr<RefactorCount::Step> RefactorCount::made(const RefactorStep& s) {
    auto to = std::make_shared<Step>();
    to->step = s;
    auto add = [&](const std::vector<std::string>& all, TextQuery how, std::vector<Search>* in) {
        how.exact = true;
        for (const std::string& w : all) {
            Search x{w, how.regex ? 0 : static_cast<u32>(w.size()), finder_hooks().pattern(w, how)};
            if (x.find && x.find->length()) in->push_back(std::move(x));
            else to->wrong = "Not a pattern: " + w;
        }
    };
    add(s.words, {.phrase = true, .word = true}, &to->searches);
    add(s.texts, {.phrase = true}, &to->searches);
    add(s.patterns, {.regex = true}, &to->searches);
    add(s.lacks, {.phrase = true}, &to->lacks);
    return to;
}

bool RefactorCount::covers(const RefactorStep& s, const std::string& path) {
    auto any = [&](const std::vector<std::string>& globs) { return std::ranges::any_of(globs, [&](const std::string& g) { return FindScope::matches(g, path); }); };
    // (The plans name what is to go: they are never a part of what is left.)
    return !refactor_plan_path(path) && (s.files.empty() || any(s.files)) && !any(s.exclude);
}

std::vector<RefactorPlace> RefactorCount::places(const Step& s, const std::string& path, const std::string& text) {
    std::vector<RefactorPlace> out;
    std::vector<FindHit> hits;
    if (s.step.gone) out.push_back({path, 0, 0, 0, 1, {}, "the file is still there"});
    for (const Search& x : s.searches) {
        hits.clear();
        if (!x.find->lines(text, 0, kLinesMost, &hits)) return out;  // (not text)
        for (FindHit& h : hits) out.push_back({path, h.line, h.col, x.len, h.count, std::move(h.text), x.what});
    }
    if (!s.lacks.empty()) {
        std::string missing;
        bool has = false;
        for (const Search& x : s.lacks) {
            hits.clear();
            if (!x.find->lines(text, 0, 1, &hits)) return out;
            has = has || !hits.empty();
            missing += (missing.empty() ? "" : " or ") + x.what;
        }
        if (!has) out.push_back({path, 0, 0, 0, 1, {}, "the file lacks " + missing});
    }
    std::ranges::stable_sort(out, [](const RefactorPlace& a, const RefactorPlace& b) { return std::pair(a.line, a.col) < std::pair(b.line, b.col); });
    return out;
}

void RefactorCount::follow(const std::string& root, const FinderOptions& walk, std::vector<RefactorLongPlan>* plans, bool disk, const std::vector<RefactorTyped>& typed) {
    read_ = 0;
    if (root != root_) files_.clear(), steps_.clear(), root_ = root, disk = true;
    std::set<std::string> changed;
    if (disk) {
        std::set<std::string> there;
        const std::shared_ptr<FileIndex> ix = Finder::walk(root, walk);
        for (size_t i = 0; ix && i < ix->sources(); ++i) {
            std::string path(ix->path(i));
            struct stat st{};
            if (::lstat((root + "/" + path).c_str(), &st) != 0 || !S_ISREG(st.st_mode) || static_cast<u64>(st.st_size) > kFileMost) continue;  // (a link's file is counted where it is)
            const i64 stamp = mtime_ns(st);
            const auto [it, fresh] = files_.try_emplace(path);
            if (fresh || it->second.stamp != stamp || it->second.size != st.st_size) {
                it->second.stamp = stamp, it->second.size = st.st_size;
                if (!it->second.typed) changed.insert(path);
            }
            there.insert(std::move(path));
        }
        for (auto it = files_.begin(); it != files_.end();) {
            if (there.contains(it->first) || it->second.typed) {
                ++it;
                continue;
            }
            for (auto& [key, s] : steps_) s->files.erase(it->first);
            it = files_.erase(it);
        }
    }
    for (const RefactorTyped& t : typed) {
        const auto it = files_.find(t.path);
        // (A file left out of the project's, or not saved yet, is none of its files.)
        if (it == files_.end() || it->second.typed == t.text) continue;
        it->second.typed = t.text;
        changed.insert(t.path);
    }
    // The steps as they are now: one that counts what another did is that one.
    for (auto& [key, s] : steps_) s->used = false;
    plans_.clear();
    std::vector<Step*> all, fresh;
    for (RefactorLongPlan& p : *plans) {
        plans_.emplace_back();
        for (const RefactorStep& s : p.steps) {
            std::shared_ptr<Step>& to = steps_[s.key()];
            if (!to) to = made(s), fresh.push_back(to.get());
            if (!std::exchange(to->used, true)) all.push_back(to.get());
            if (!to->wrong.empty()) p.mistakes.push_back({s.line, to->wrong});
            plans_.back().push_back(to);
        }
    }
    std::erase_if(steps_, [](const auto& s) { return !s.second->used; });
    auto look = [&](const std::string& path, const File& f, const std::vector<Step*>& in) {
        std::string held;
        const std::string* text = f.typed.get();
        for (Step* s : in) {
            if (!covers(s->step, path)) continue;
            if (!text && (!s->searches.empty() || !s->lacks.empty())) {
                ++read_;
                if (!fs_read(root_ + "/" + path, &held, kFileMost)) held.clear();
                text = &held;
            }
            s->files[path] = places(*s, path, text ? *text : held);
        }
    };
    if (!fresh.empty()) {
        std::vector<Step*> old;
        for (Step* s : all)
            if (std::ranges::find(fresh, s) == fresh.end()) old.push_back(s);
        for (const auto& [path, f] : files_) look(path, f, old.empty() || changed.contains(path) ? all : fresh);
    } else {
        for (const std::string& path : changed)
            if (const auto it = files_.find(path); it != files_.end()) look(path, it->second, all);
    }
}

std::vector<std::vector<RefactorLeft>> RefactorCount::left() const {
    std::vector<std::vector<RefactorLeft>> out;
    for (const auto& steps : plans_) {
        out.emplace_back();
        for (const std::shared_ptr<Step>& s : steps) {
            RefactorLeft l;
            l.files = s->files.size();
            for (const auto& [path, places] : s->files) {
                l.with += !places.empty();
                for (const RefactorPlace& p : places) l.left += p.count, l.places.push_back(p);
            }
            out.back().push_back(std::move(l));
        }
    }
    return out;
}

std::vector<std::string> RefactorCount::files() const {
    std::vector<std::string> out;
    for (const auto& [path, f] : files_) out.push_back(path);
    return out;
}

std::vector<std::string> RefactorCount::folders() const {
    std::set<std::string> out = {""};
    for (const auto& [key, s] : steps_)
        for (const auto& [path, places] : s->files)
            for (std::string dir(path_dir(path)); !dir.empty() && out.size() < kFoldersMost && out.insert(dir).second;) dir = std::string(path_dir(dir));
    return {out.begin(), out.end()};
}

}  // namespace blit
