#include "pathmap.hpp"

#include <algorithm>

namespace blit {

namespace {

// The path's parts between its slashes ("." and empty ones left out).
std::vector<std::string_view> parts_of(std::string_view p) {
    std::vector<std::string_view> out;
    for (size_t i = 0; i <= p.size();) {
        size_t j = p.find('/', i);
        if (j == std::string_view::npos) j = p.size();
        if (j > i && p.substr(i, j - i) != ".") out.push_back(p.substr(i, j - i));
        i = j + 1;
    }
    return out;
}

std::string joined(const std::string& dir, std::string_view rest) {
    if (rest.empty()) return dir;
    if (dir.empty()) return std::string(rest);
    return dir + (dir.ends_with('/') ? "" : "/") + std::string(rest.starts_with('/') ? rest.substr(1) : rest);
}

}  // namespace

std::string path_remap(std::string_view path, const std::string& root, const PathMap& map, bool guess, const std::function<bool(const std::string&)>& there,
                       std::string* from, std::string* to) {
    if (path.empty()) return {};
    // The map, the longest prefix first.
    std::vector<const std::pair<std::string, std::string>*> order;
    for (const auto& m : map) order.push_back(&m);
    std::ranges::stable_sort(order, [](auto* a, auto* b) { return a->first.size() > b->first.size(); });
    for (const auto* m : order) {
        std::string_view pre = m->first;
        while (pre.size() > 1 && pre.ends_with('/')) pre.remove_suffix(1);
        if (!path.starts_with(pre) || (path.size() > pre.size() && path[pre.size()] != '/' && !pre.ends_with('/'))) continue;
        const std::string dir = m->second.starts_with('/') || m->second.find("://") != std::string::npos ? m->second
                                : m->second == "." || m->second.empty()                                  ? root
                                                                                                         : joined(root, m->second);
        const std::string got = joined(dir, path.substr(pre.size()));
        if (there(got)) {
            if (from) *from = std::string(pre);
            if (to) *to = dir;
            return got;
        }
    }
    if (!guess || root.empty()) return {};
    // Its leading folders left off, one at a time, until the rest is a file of the project's.
    const std::vector<std::string_view> parts = parts_of(path);
    for (size_t k = 0; k + 2 <= parts.size(); ++k) {
        std::string rest;
        for (size_t i = k; i < parts.size(); ++i) rest += (rest.empty() ? "" : "/") + std::string(parts[i]);
        const std::string got = joined(root, rest);
        if (got == path) continue;  // (itself: not there, or it would not be asked)
        if (!there(got)) continue;
        if (from) {
            std::string pre;
            for (size_t i = 0; i < k; ++i) pre += "/" + std::string(parts[i]);
            *from = path.starts_with('/') ? pre : pre.empty() ? std::string() : pre.substr(1);
        }
        if (to) *to = root;
        return got;
    }
    return {};
}

bool path_pair(std::string_view printed, std::string_view chosen, std::string* from, std::string* to) {
    const std::vector<std::string_view> a = parts_of(printed), b = parts_of(chosen);
    if (a.empty() || b.empty() || a.back() != b.back()) return false;
    size_t same = 0;
    while (same < a.size() && same < b.size() && a[a.size() - 1 - same] == b[b.size() - 1 - same]) ++same;
    auto head = [](std::string_view whole, const std::vector<std::string_view>& p, size_t n) {
        std::string out;
        for (size_t i = 0; i < n; ++i) out += (i || whole.starts_with('/') ? "/" : "") + std::string(p[i]);
        return out.empty() && whole.starts_with('/') ? std::string("/") : out;
    };
    *from = head(printed, a, a.size() - same);
    *to = head(chosen, b, b.size() - same);
    return true;
}

}  // namespace blit
