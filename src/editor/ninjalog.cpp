// Ninja's log and graph read, and the critical path through its last build
// (ninjalog.hpp).
#include <algorithm>
#include <charconv>
#include <cstdint>
#include <functional>
#include <set>
#include <unordered_map>

#include "ninjalog.hpp"

namespace blit {

namespace {

std::string_view next_line(std::string_view text, size_t* at) {
    const size_t nl = std::min(text.find('\n', *at), text.size());
    std::string_view l = text.substr(*at, nl - *at);
    if (l.ends_with('\r')) l.remove_suffix(1);
    *at = nl + 1;
    return l;
}

i64 number(std::string_view s) {
    i64 v = 0;
    (void)std::from_chars(s.data(), s.data() + s.size(), v);
    return v;
}

}  // namespace

std::string_view ninja_step_kind(std::string_view out) {
    const size_t dot = out.find_last_of('.'), slash = out.find_last_of('/');
    const std::string_view ext = dot == std::string_view::npos || (slash != std::string_view::npos && dot < slash) ? std::string_view{} : out.substr(dot);
    if (ext == ".o" || ext == ".obj" || ext == ".gch" || ext == ".pch") return "compile";
    if (ext == ".a" || ext == ".lib") return "archive";
    if (ext.empty() || ext == ".so" || ext == ".dylib" || ext == ".exe" || ext == ".dll" || ext == ".elf") return "link";
    return "other";
}

std::vector<NinjaStep> ninja_log_read(std::string_view text) {
    // "# ninja log v5", then a line for each output: start and end (ms from
    // the build's start), its time stamp, the output, its command's hash,
    // written as each step ends. Another build's lines go after them.
    struct Line {
        u64 start = 0, end = 0;
        i64 stamp = 0;  // ms since 1970 (0: not known that finely)
        std::string_view out, hash;
        u32 build = 0;
        i64 early() const { return stamp - static_cast<i64>(end); }
        i64 late() const { return stamp - static_cast<i64>(start); }
    };
    std::vector<Line> lines;
    for (size_t at = 0; at < text.size();) {
        const std::string_view l = next_line(text, &at);
        if (l.empty() || l.front() == '#') continue;
        std::string_view f[5];
        size_t n = 0;
        for (size_t s = 0; n < 5; ++n) {
            const size_t tab = n == 4 ? std::string_view::npos : l.find('\t', s);
            f[n] = l.substr(s, tab == std::string_view::npos ? tab : tab - s);
            if (tab == std::string_view::npos) {
                ++n;
                break;
            }
            s = tab + 1;
        }
        if (n < 4 || f[3].empty()) continue;
        Line x{static_cast<u64>(std::max<i64>(number(f[0]), 0)), static_cast<u64>(std::max<i64>(number(f[1]), 0)), 0, f[3], n > 4 ? f[4] : std::string_view{}, 0};
        if (x.end < x.start) x.end = x.start;
        if (const i64 stamp = number(f[2]); stamp > 1'000'000'000'000'000) x.stamp = stamp / 1'000'000;
        lines.push_back(x);
    }
    // A new build starts where the ends go back. Where they do not (a short
    // build, then a long one) the time stamps tell: each is from its step's
    // time (its start, or its output's last write), so its build started
    // between `early` and `late`. A line starts a new build if neither it
    // nor any after it can be of the one before, and one of them cannot.
    u32 build = 0;
    for (size_t from = 0; from < lines.size(); ++build) {
        size_t to = from + 1;
        while (to < lines.size() && lines[to].end >= lines[to - 1].end) ++to;
        constexpr i64 kSlack = 200, kNever = INT64_MAX;
        std::vector<i64> least(to - from + 1, kNever), most(to - from + 1, 0);  // of the lines from each on: the least late, the most early
        for (size_t i = to; i-- > from;) {
            const Line& x = lines[i];
            least[i - from] = std::min(least[i - from + 1], x.stamp ? x.late() : kNever);
            most[i - from] = std::max(most[i - from + 1], x.stamp ? x.early() : 0);
        }
        i64 began = kNever, after = 0;  // when this build started: before the one, after the other
        for (size_t i = from; i < to; ++i) {
            const Line& x = lines[i];
            if (began != kNever && least[i - from] != kNever && least[i - from] > began + kSlack && most[i - from] > began + kSlack) ++build, began = kNever, after = 0;
            lines[i].build = build;
            if (!x.stamp || x.late() < after - kSlack) continue;  // (an output left as it was may keep an older stamp)
            began = std::min(began, x.late()), after = std::max(after, x.early());
        }
        from = to;
    }
    if (build) --build;
    std::unordered_map<std::string_view, size_t> newest;
    for (size_t i = 0; i < lines.size(); ++i) newest[lines[i].out] = i;
    std::vector<NinjaStep> steps;
    for (size_t i = 0; i < lines.size(); ++i) {
        const Line& x = lines[i];
        if (newest[x.out] != i) continue;
        // (A step with several outputs has a line for each, one after another.)
        if (i && !steps.empty() && !x.hash.empty() && lines[i - 1].hash == x.hash && lines[i - 1].start == x.start && lines[i - 1].end == x.end && lines[i - 1].build == x.build &&
            newest[lines[i - 1].out] == i - 1) {
            steps.back().outs.emplace_back(x.out);
            continue;
        }
        steps.push_back({{std::string(x.out)}, x.start, x.end, x.build == build});
    }
    std::ranges::stable_sort(steps, [](const NinjaStep& a, const NinjaStep& b) { return a.start != b.start ? a.start < b.start : a.outs[0] < b.outs[0]; });
    return steps;
}

std::map<std::string, std::vector<std::string>> ninja_query_read(std::string_view text) {
    // "OUT:", "  input: RULE", "    IN" for each ("    | IN" and "    || IN"
    // those it only waits for), "  outputs:" and what is made from it.
    std::map<std::string, std::vector<std::string>> out;
    std::vector<std::string>* in = nullptr;
    bool inputs = false;
    for (size_t at = 0; at < text.size();) {
        std::string_view l = next_line(text, &at);
        if (l.starts_with("    ")) {
            if (!inputs || !in) continue;
            l.remove_prefix(4);
            if (l.starts_with("|| ")) l.remove_prefix(3);
            else if (l.starts_with("| ")) l.remove_prefix(2);
            if (!l.empty()) in->emplace_back(l);
        } else if (l.starts_with("  ")) {
            inputs = l.starts_with("  input:");
        } else if (l.ends_with(':')) {
            in = &out[std::string(l.substr(0, l.size() - 1))];
            inputs = false;
        }
    }
    return out;
}

std::map<std::string, std::string> ninja_targets_read(std::string_view text) {
    std::map<std::string, std::string> out;  // "OUT: RULE"
    for (size_t at = 0; at < text.size();) {
        const std::string_view l = next_line(text, &at);
        if (const size_t colon = l.rfind(": "); colon != std::string_view::npos) out[std::string(l.substr(0, colon))] = l.substr(colon + 2);
    }
    return out;
}

void ninja_deps_read(std::string_view text, std::map<std::string_view, std::vector<std::string_view>>* out) {
    // "OUT: #deps 77, deps mtime 1797944757731278243 (VALID)", then "    FILE"
    // for each and an empty line.
    std::vector<std::string_view>* files = nullptr;
    for (size_t at = 0; at < text.size();) {
        const std::string_view l = next_line(text, &at);
        if (l.starts_with("    ")) {
            if (files) files->push_back(l.substr(4));
        } else if (const size_t colon = l.rfind(": #deps "); colon != std::string_view::npos) {
            files = &(*out)[l.substr(0, colon)];
        } else {
            files = nullptr;
        }
    }
}

BuildPath build_path(const std::vector<NinjaStep>& steps, const std::map<std::string, std::vector<std::string>>& inputs) {
    BuildPath p;
    std::unordered_map<std::string_view, size_t> maker;
    u64 first = ~0ull, end = 0;
    std::vector<std::pair<u64, int>> edges;  // (a step starts, a step ends)
    for (size_t i = 0; i < steps.size(); ++i) {
        const NinjaStep& s = steps[i];
        if (!s.last) continue;
        for (const std::string& o : s.outs) maker[o] = i;
        first = std::min(first, s.start), end = std::max(end, s.end);
        p.work += s.ms();
        ++p.ran;
        edges.emplace_back(s.start, 1), edges.emplace_back(s.end, -1);
    }
    if (!p.ran) return p;
    p.wall = end - first;
    std::ranges::sort(edges);  // (at one moment those that end come first)
    for (int now = 0; const auto& [t, d] : edges) now += d, p.jobs = std::max(p.jobs, static_cast<u32>(std::max(now, 0)));

    // What each step waits for: the steps that made its inputs, looked for
    // through the targets that are no step of this build (phony ones, and
    // steps that were up to date).
    const auto waits_for = [&](size_t i) {
        std::set<size_t> found;
        std::set<std::string_view> seen;
        std::vector<std::string_view> todo(steps[i].outs.begin(), steps[i].outs.end());
        while (!todo.empty()) {
            const std::string_view t = todo.back();
            todo.pop_back();
            const auto it = inputs.find(std::string(t));
            if (it == inputs.end()) continue;
            for (const std::string& in : it->second) {
                if (!seen.insert(in).second) continue;
                if (const auto m = maker.find(in); m == maker.end()) todo.push_back(in);
                else if (m->second != i) found.insert(m->second);
            }
        }
        return found;
    };
    // The longest chain to each step's end. A step starts after what it
    // waits for has ended, so in the order they ended each comes after
    // those (and a graph that has changed since cannot make a circle).
    std::vector<size_t> order;
    for (size_t i = 0; i < steps.size(); ++i)
        if (steps[i].last) order.push_back(i);
    std::ranges::stable_sort(order, [&](size_t a, size_t b) { return steps[a].end < steps[b].end; });
    constexpr size_t kNone = static_cast<size_t>(-1);
    std::vector<u64> chain(steps.size()), ready(steps.size());
    std::vector<size_t> before(steps.size(), kNone);
    std::vector<bool> done(steps.size());
    size_t longest = order.front();
    for (const size_t i : order) {
        u64 most = 0;
        ready[i] = first;
        for (const size_t w : waits_for(i)) {
            if (!done[w]) continue;
            ready[i] = std::max(ready[i], steps[w].end);
            if (before[i] == kNone || chain[w] > most) most = chain[w], before[i] = w;
        }
        chain[i] = most + steps[i].ms();
        done[i] = true;
        if (chain[i] > chain[longest]) longest = i;
    }
    p.ms = chain[longest];
    for (size_t i = longest; i != kNone; i = before[i]) p.steps.push_back({i, steps[i].start > ready[i] ? steps[i].start - ready[i] : 0});
    std::ranges::reverse(p.steps);
    return p;
}

}  // namespace blit
