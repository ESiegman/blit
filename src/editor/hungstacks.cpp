#include "hungstacks.hpp"

#include <algorithm>
#include <map>
#include <set>

namespace blit {

namespace {

bool has(std::string_view s, std::string_view w) { return s.find(w) != std::string_view::npos; }

bool lock_frame(std::string_view n) {
    return has(n, "pthread_mutex_lock") || has(n, "__lll_lock_wait") || has(n, "mutex_lock_wait") || has(n, "__psynch_mutexwait") || has(n, "std::mutex::lock") ||
           has(n, "__gthread_mutex_lock") || has(n, "std::recursive_mutex::lock") || has(n, "std::timed_mutex") || has(n, "pthread_mutex_firstfit_lock");
}

bool same(const HungFrame& a, const HungFrame& b) { return a.name == b.name && a.line == b.line && a.path == b.path; }

void build(std::vector<HungBox>* out, const std::vector<const HungThread*>& threads, size_t depth) {
    // (Grouped by the frame at this depth from the outside.)
    std::vector<std::pair<HungFrame, std::vector<const HungThread*>>> groups;
    for (const HungThread* t : threads) {
        if (t->frames.size() <= depth) continue;
        const HungFrame& f = t->frames[t->frames.size() - 1 - depth];
        auto g = std::ranges::find_if(groups, [&](const auto& x) { return same(x.first, f); });
        if (g == groups.end()) groups.push_back({f, {t}});
        else g->second.push_back(t);
    }
    for (auto& [first, ts] : groups) {
        HungBox b;
        for (const HungThread* t : ts) b.threads.push_back(t->id);
        b.frames.push_back(first);
        size_t d = depth + 1;
        // (Longer while every thread of it goes on through the same frame.)
        for (;; ++d) {
            const HungThread* lead = ts.front();
            if (lead->frames.size() <= d) break;
            const HungFrame& f = lead->frames[lead->frames.size() - 1 - d];
            const bool all = std::ranges::all_of(ts, [&](const HungThread* t) { return t->frames.size() > d && same(t->frames[t->frames.size() - 1 - d], f); });
            if (!all) break;
            b.frames.push_back(f);
        }
        build(&b.kids, ts, d);
        out->push_back(std::move(b));
    }
    std::ranges::stable_sort(*out, [](const HungBox& a, const HungBox& b) { return a.threads.size() > b.threads.size(); });
}

std::string where(const HungFrame& f, const std::string& root) {
    if (f.path.empty()) return {};
    const std::string shown = !root.empty() && f.path.starts_with(root + "/") ? f.path.substr(root.size() + 1) : f.path.substr(f.path.rfind('/') + 1);
    return " [" + shown + ":" + std::to_string(f.line) + "](" + f.path + "#L" + std::to_string(f.line) + ")";
}

std::string ids(const std::vector<i64>& v) {
    std::string s;
    for (size_t i = 0; i < v.size(); ++i) {
        if (i == 12) return s + ", \xE2\x80\xA6";
        s += (i ? ", " : "") + std::to_string(v[i]);
    }
    return s;
}

void render(std::string* md, const HungBox& b, int depth, const std::string& root) {
    const std::string pad(static_cast<size_t>(depth) * 2, ' ');
    *md += pad + "- **" + std::to_string(b.threads.size()) + (b.threads.size() == 1 ? " thread" : " threads") + "** (" + ids(b.threads) + ")\n";
    // (The frames of a long box: the outermost two, the innermost three, and the program's own between.)
    const size_t n = b.frames.size();
    size_t skipped = 0;
    for (size_t i = 0; i < n; ++i) {
        const std::string& p = b.frames[i].path;
        const bool own = !p.empty() && !p.starts_with("/usr/") && !p.starts_with("/opt/") && !p.starts_with("/Library/") && !p.starts_with("/Applications/");
        if (n > 6 && i >= 2 && i + 3 < n && !own) {
            ++skipped;
            continue;
        }
        if (skipped) {
            *md += pad + "  - \xE2\x80\xA6 " + std::to_string(skipped) + (skipped == 1 ? " frame\n" : " frames\n");
            skipped = 0;
        }
        *md += pad + "  - `" + b.frames[i].name + "`" + where(b.frames[i], root) + "\n";
    }
    for (const HungBox& k : b.kids) render(md, k, depth + 1, root);
}

}  // namespace

bool hung_waits(const std::vector<HungFrame>& frames) {
    for (size_t i = 0; i < frames.size() && i < 8; ++i)
        if (lock_frame(frames[i].name)) return true;
    return false;
}

std::optional<HungLockAsk> hung_lock_ask(const std::vector<HungFrame>& frames) {
    const size_t n = std::min<size_t>(frames.size(), 12);
    // (libstdc++'s first: inline in the program, with its debug information.)
    for (size_t i = 0; i < n; ++i) {
        const std::string& f = frames[i].name;
        if (has(f, "__gthread_mutex_lock") || has(f, "__gthread_recursive_mutex_lock")) return HungLockAsk{i, "__mutex", "__mutex->__data.__owner"};
        if (has(f, "std::mutex::lock") || has(f, "std::recursive_mutex::lock") || has(f, "std::timed_mutex::lock")) return HungLockAsk{i, "&_M_mutex", "_M_mutex.__data.__owner"};
    }
    // (glibc's own, where its debug information is there.)
    for (size_t i = 0; i < n; ++i) {
        const std::string& f = frames[i].name;
        if (f == "___pthread_mutex_lock" || f == "__pthread_mutex_lock" || f == "pthread_mutex_lock" || has(f, "__pthread_mutex_lock_full")) return HungLockAsk{i, "mutex", "mutex->__data.__owner"};
    }
    return std::nullopt;
}

std::vector<HungBox> hung_group(const std::vector<HungThread>& threads) {
    std::vector<const HungThread*> all;
    for (const HungThread& t : threads) all.push_back(&t);
    std::vector<HungBox> out;
    build(&out, all, 0);
    return out;
}

std::vector<std::vector<i64>> hung_cycles(const std::vector<HungThread>& threads) {
    std::map<i64, i64> by_lwp, waits;  // lwp: thread; thread: the thread it waits for
    for (const HungThread& t : threads) by_lwp[t.lwp ? t.lwp : t.id] = t.id;
    for (const HungThread& t : threads)
        if (t.owner_lwp)
            if (const auto o = by_lwp.find(t.owner_lwp); o != by_lwp.end()) waits[t.id] = o->second;
    std::vector<std::vector<i64>> out;
    std::set<i64> done;
    for (const auto& [start, _] : waits) {
        if (done.contains(start)) continue;
        std::vector<i64> path;
        i64 at = start;
        while (waits.contains(at) && std::ranges::find(path, at) == path.end() && !done.contains(at)) {
            path.push_back(at);
            at = waits[at];
        }
        if (const auto c = std::ranges::find(path, at); c != path.end()) {
            std::vector<i64> cycle(c, path.end());
            std::ranges::rotate(cycle, std::ranges::min_element(cycle));
            out.push_back(std::move(cycle));
        }
        done.insert(path.begin(), path.end());
    }
    return out;
}

std::string hung_markdown(const std::vector<HungThread>& threads, const std::string& root) {
    std::string md = "# Threads\n\n";
    size_t waiting = 0;
    for (const HungThread& t : threads) waiting += hung_waits(t.frames);
    md += std::to_string(threads.size()) + (threads.size() == 1 ? " thread" : " threads") + (waiting ? ", " + std::to_string(waiting) + " waiting for a mutex" : std::string()) + ".\n\n";
    const auto cycles = hung_cycles(threads);
    std::map<i64, const HungThread*> by_id, by_lwp;
    for (const HungThread& t : threads) by_id[t.id] = &t, by_lwp[t.lwp ? t.lwp : t.id] = &t;
    for (const auto& c : cycles) {
        md += "**Deadlock:** ";
        for (size_t i = 0; i < c.size(); ++i) {
            const HungThread& t = *by_id[c[i]];
            md += "thread " + std::to_string(t.id) + " waits for " + t.mutex + ", held by thread " + std::to_string(c[(i + 1) % c.size()]) + (i + 1 < c.size() ? "; " : ". ");
        }
        md += "None of them can go on.\n\n";
    }
    if (waiting) {
        md += "## Locks\n\n";
        for (const HungThread& t : threads) {
            if (!hung_waits(t.frames)) continue;
            md += "- Thread " + std::to_string(t.id) + (t.name.empty() ? "" : " (" + t.name + ")") + " waits for " + (t.mutex.empty() ? std::string("a mutex") : "the mutex " + t.mutex);
            if (t.owner_lwp) {
                const auto o = by_lwp.find(t.owner_lwp);
                md += o != by_lwp.end() ? ", held by thread " + std::to_string(o->second->id) + (o->second->name.empty() ? "" : " (" + o->second->name + ")")
                                        : ", held by LWP " + std::to_string(t.owner_lwp) + " (no thread of this program: it ended holding it)";
            } else if (!t.mutex.empty()) {
                md += " (its holder not known: it was free, or the system's mutex does not say)";
            } else {
                md += " (which, and who holds it, not known: glibc's debug information, or a debug build of the code that locks it, would say)";
            }
            // (Where in the program's own code it locks: the first frame with a source.)
            for (const HungFrame& f : t.frames)
                if (!f.path.empty() && !lock_frame(f.name) && !has(f.path, "/usr/include/") && !has(f.path, "/c++/")) {
                    md += ", at" + where(f, root);
                    break;
                }
            md += "\n";
        }
        md += "\n";
    }
    md += "## Stacks\n\nThe threads that share the outer part of their stacks, together; each box splits where they go different ways.\n\n";
    for (const HungBox& b : hung_group(threads)) render(&md, b, 0, root);
    return md;
}

}  // namespace blit
