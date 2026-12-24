// The files a task is run again for (taskwatch.hpp).
#include "taskwatch.hpp"

#include <chrono>
#include <condition_variable>
#include <map>
#include <mutex>
#include <set>
#include <thread>

#include "fsio.hpp"
#include "pathwatch.hpp"
#include "strutil.hpp"

namespace blit {

namespace {

constexpr u64 kMostRead = 16u << 20;  // (a larger file's change is one, whatever is in it)

// [abc], [a-z], [!a] at g[0]: whether c is of it, and its length (0: no set).
size_t set_match(std::string_view g, char c, bool* in) {
    size_t i = 1;
    const bool no = i < g.size() && (g[i] == '!' || g[i] == '^');
    if (no) ++i;
    bool hit = false;
    for (const size_t from = i; i < g.size() && (g[i] != ']' || i == from); ++i) {
        if (i + 2 < g.size() && g[i + 1] == '-' && g[i + 2] != ']') {
            hit |= c >= g[i] && c <= g[i + 2];
            i += 2;
        } else {
            hit |= c == g[i];
        }
    }
    if (i >= g.size()) return 0;
    *in = hit != no;
    return i + 1;
}

// (No braces in it: they are taken apart before.) `steps`: what is left of
// the tries one match may take, so that ***** over a long path ends.
bool glob(std::string_view g, std::string_view s, int* steps) {
    while (!g.empty()) {
        if (--*steps < 0) return false;
        if (g[0] == '*') {
            const bool deep = g.starts_with("**");
            if (deep && g.size() > 2 && g[2] == '/') {  // (any folders, or none)
                g.remove_prefix(3);
                for (;;) {
                    if (glob(g, s, steps)) return true;
                    const size_t slash = s.find('/');
                    if (slash == std::string_view::npos) return false;
                    s.remove_prefix(slash + 1);
                }
            }
            g.remove_prefix(deep ? 2 : 1);
            for (;; s.remove_prefix(1)) {
                if (glob(g, s, steps)) return true;
                if (s.empty() || (!deep && s[0] == '/')) return false;
            }
        }
        if (s.empty()) return false;
        bool in = false;
        if (g[0] == '?') {
            if (s[0] == '/') return false;
        } else if (const size_t n = g[0] == '[' ? set_match(g, s[0], &in) : 0; n) {
            if (!in || s[0] == '/') return false;
            g.remove_prefix(n - 1);
        } else {
            if (g[0] == '\\' && g.size() > 1) g.remove_prefix(1);
            if (g[0] != s[0]) return false;
        }
        g.remove_prefix(1);
        s.remove_prefix(1);
    }
    return s.empty();
}

// "a{b,c}d" as "abd" and "acd".
void unbraced(const std::string& g, std::vector<std::string>* out) {
    if (out->size() >= 256) return;
    const size_t open = g.find('{');
    size_t close = open;
    std::vector<size_t> cuts;
    int deep = 0;
    for (; close != std::string::npos && close < g.size(); ++close) {
        if (g[close] == '{') ++deep;
        else if (g[close] == ',' && deep == 1) cuts.push_back(close);
        else if (g[close] == '}' && --deep == 0) break;
    }
    if (open == std::string::npos || close >= g.size() || cuts.empty()) return out->push_back(g);
    cuts.push_back(close);
    size_t from = open + 1;
    for (const size_t cut : cuts) {
        unbraced(g.substr(0, open) + g.substr(from, cut - from) + g.substr(close + 1), out);
        from = cut + 1;
    }
}

bool one_match(std::string_view given, std::string_view path) {
    while (given.starts_with("./")) given.remove_prefix(2);
    const bool folder = given.ends_with('/');
    while (given.ends_with('/')) given.remove_suffix(1);
    if (given.empty() || given == ".") return folder || given == ".";  // ("./": everything)
    std::vector<std::string> each;
    unbraced(std::string(given), &each);
    const std::string_view name = path_base(path);
    for (std::string_view g : each) {
        int steps = 20'000;
        const bool rooted = g.starts_with('/');
        if (rooted) g.remove_prefix(1);
        if (!folder && glob(g, rooted || g.contains('/') ? path : name, &steps)) return true;
        // (A folder of that name, whatever is in it.)
        for (size_t slash = path.find('/'); slash != std::string_view::npos; slash = path.find('/', slash + 1))
            if (steps = 20'000; glob(g, path.substr(0, slash), &steps)) return true;
    }
    return false;
}

u64 hash_of(std::string_view text) {
    u64 h = 14695981039346656037ull;
    for (const char c : text) h = (h ^ static_cast<u8>(c)) * 1099511628211ull;
    return h | 1;  // (never 0: a file that is not there)
}

}  // namespace

std::vector<std::string> watch_globs(std::string_view line) {
    std::vector<std::string> out;
    std::string cur;
    int deep = 0;
    for (const char c : line) {
        if (c == '{') ++deep;
        else if (c == '}' && deep) --deep;
        if ((c == ' ' || c == '\t' || c == '\n' || c == ',') && !deep) {
            if (!cur.empty()) out.push_back(std::exchange(cur, {}));
            continue;
        }
        cur += c;
    }
    if (!cur.empty()) out.push_back(std::move(cur));
    return out;
}

bool watch_match(const std::vector<std::string>& globs, std::string_view path) {
    bool in = false;
    for (const std::string& g : globs) {
        const bool no = g.starts_with('!');
        if (no && one_match(std::string_view(g).substr(1), path)) return false;
        in |= !no && one_match(g, path);
    }
    return in;
}

std::vector<std::string> watch_skipped(const std::vector<std::string>& globs) {
    std::vector<std::string> out;
    for (const char* dir : {".git", ".jj", ".blit", ".pixi", ".venv", ".tox", ".mypy_cache", ".ruff_cache", ".pytest_cache", ".direnv", "__pycache__", "node_modules"})
        if (std::ranges::none_of(globs, [&](const std::string& g) { return !g.starts_with('!') && ("/" + g + "/").contains("/" + std::string(dir) + "/"); })) out.emplace_back(dir);
    return out;
}

struct TaskWatch::Shared {
    std::string root;
    std::vector<std::string> globs;
    std::function<void()> notify;  // (mu)
    mutable std::mutex mu;
    std::condition_variable cv;
    bool leave = false, heard = true, begun = false;  // (mu)
    std::set<std::string> files;                      // (mu: a burst's, once it is over)
    u64 began = 0;                                    // (mu)

    void run(const std::shared_ptr<Shared>& self) {
        PathWatchSpec spec;
        spec.path = root;
        spec.recursive = true;
        spec.skip = watch_skipped(globs);
        spec.notify = [self] {
            {
                std::lock_guard lock(self->mu);
                self->heard = true;
            }
            self->cv.notify_all();
        };
        PathWatch w(std::move(spec));
        std::map<std::string, u64> had;  // each file's text as it was last told of
        std::set<std::string> come;
        SaveBurst burst;
        for (;;) {
            const bool on = w.watching();  // (asked with no lock of this one held: its own is held as it tells of something)
            {
                std::unique_lock lock(mu);
                const u64 most = burst.any() ? burst.left(now_ns()) / 1'000'000 + 1 : begun ? 3'600'000 : 20;
                cv.wait_for(lock, std::chrono::milliseconds(most), [&] { return leave || heard; });
                if (leave) return;
                heard = false;
                if (!begun && on) {
                    begun = true;
                    if (notify) notify();
                }
            }
            (void)w.news();
            for (const FileChange& c : w.take()) {
                if (c.dir || c.path.size() <= root.size() + 1) continue;
                const std::string rel = c.path.substr(root.size() + 1);
                if (!watch_match(globs, rel)) continue;
                std::string text;
                const u64 now = c.type == FileChange::kDeleted ? 0 : fs_read(c.path, &text, kMostRead) ? hash_of(text) : now_ns() | 1;
                const auto [it, fresh] = had.try_emplace(rel, now);
                if (!fresh && it->second == now) continue;
                it->second = now;
                come.insert(rel);
                burst.heard(now_ns());
            }
            if (!burst.any() || burst.left(now_ns())) continue;
            std::lock_guard lock(mu);
            if (files.empty()) began = burst.began();
            files.merge(come);
            come.clear();
            burst.clear();
            if (notify) notify();
        }
    }
};

TaskWatch::TaskWatch(std::string root, std::vector<std::string> globs, std::function<void()> notify) : s_(std::make_shared<Shared>()) {
    while (root.size() > 1 && root.ends_with('/')) root.pop_back();
    s_->root = std::move(root);
    s_->globs = std::move(globs);
    s_->notify = std::move(notify);
    // (On its own: another machine may take its time to answer, and nobody waits for it.)
    std::thread([s = s_] { s->run(s); }).detach();
}

TaskWatch::~TaskWatch() {
    {
        std::lock_guard lock(s_->mu);
        s_->leave = true;
        s_->notify = nullptr;
    }
    s_->cv.notify_all();
}

bool TaskWatch::take(Burst* out) {
    std::lock_guard lock(s_->mu);
    if (s_->files.empty()) return false;
    out->files.assign(s_->files.begin(), s_->files.end());
    out->began = s_->began;
    s_->files.clear();
    return true;
}

bool TaskWatch::begun() const {
    std::lock_guard lock(s_->mu);
    return s_->begun;
}

}  // namespace blit
