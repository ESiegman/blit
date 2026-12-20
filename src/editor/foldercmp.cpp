#include "foldercmp.hpp"

#include <algorithm>
#include <utility>

namespace blit {

std::vector<FolderDiffRow> folder_diff_read(std::string_view out, const std::string& a, const std::string& b) {
    std::vector<FolderDiffRow> rows;
    auto under = [](std::string_view p, const std::string& root, std::string* rel) {
        if (p == root) return *rel = std::string(), true;
        if (p.size() <= root.size() || !p.starts_with(root) || p[root.size()] != '/') return false;
        *rel = std::string(p.substr(root.size() + 1));
        return true;
    };
    for (size_t at = 0; at < out.size();) {
        size_t nl = out.find('\n', at);
        if (nl == std::string_view::npos) nl = out.size();
        const std::string_view l = out.substr(at, nl - at);
        at = nl + 1;
        FolderDiffRow r;
        if (l.starts_with("Files ") && l.ends_with(" differ")) {
            // (Files A/rel and B/rel differ: rel's length from the line's)
            const size_t fixed = std::string_view("Files  and  differ").size() + a.size() + b.size() + 2;
            if (l.size() < fixed || (l.size() - fixed) % 2) continue;
            const size_t n = (l.size() - fixed) / 2;
            r.rel = std::string(l.substr(6 + a.size() + 1, n));
            r.kind = 0;
        } else if (l.starts_with("Only in ")) {
            const size_t colon = l.find(": ", 8);
            if (colon == std::string_view::npos) continue;
            const std::string_view dir = l.substr(8, colon - 8), name = l.substr(colon + 2);
            std::string rel;
            if (under(dir, a, &rel)) r.kind = 1;
            else if (under(dir, b, &rel)) r.kind = 2;
            else continue;
            r.rel = rel.empty() ? std::string(name) : rel + "/" + std::string(name);
        } else if (l.starts_with("File ") && l.find(" while file ") != std::string_view::npos) {
            const std::string_view p = l.substr(5, l.find(" is a ") - 5);
            if (!under(p, a, &r.rel)) continue;
            r.kind = 3;
        } else {
            continue;
        }
        rows.push_back(std::move(r));
    }
    std::ranges::sort(rows, [](const FolderDiffRow& x, const FolderDiffRow& y) { return x.rel < y.rel; });
    return rows;
}

}  // namespace blit
