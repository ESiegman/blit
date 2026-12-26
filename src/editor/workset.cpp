#include "workset.hpp"

#include <algorithm>
#include <charconv>
#include <functional>

namespace blit {

bool workset_visit(std::vector<WorkFile>& files, const std::string& path, u32 line, i64 now) {
    auto it = std::ranges::find(files, path, &WorkFile::path);
    bool changed = false;
    if (it == files.end()) {
        files.insert(files.begin(), WorkFile{path, {}, now});
        it = files.begin();
        changed = true;
    } else if (it != files.begin()) {
        std::rotate(files.begin(), it, it + 1);
        it = files.begin();
        changed = true;
    }
    it->when = now;
    if (line) {
        auto near = std::ranges::find_if(it->lines, [&](u32 l) { return (l > line ? l - line : line - l) <= kWorkPlaceLines; });
        if (near == it->lines.end()) {
            it->lines.insert(it->lines.begin(), line);
            changed = true;
        } else {
            if (*near != line || near != it->lines.begin()) changed = true;
            *near = line;
            std::rotate(it->lines.begin(), near, near + 1);
        }
        if (it->lines.size() > kWorkPlacesMost) it->lines.resize(kWorkPlacesMost);
    }
    if (files.size() > kWorkFilesMost) files.resize(kWorkFilesMost);
    return changed;
}

WorkSets workset_merge(const WorkSets& was_ours, const WorkSets& was_file, const WorkSets& ours, const WorkSets& file) {
    const auto find = [](const WorkSets& sets, const std::string& branch, const std::string& path) -> const WorkFile* {
        const auto it = sets.find(branch);
        if (it == sets.end()) return nullptr;
        const auto f = std::ranges::find(it->second, path, &WorkFile::path);
        return f == it->second.end() ? nullptr : &*f;
    };
    WorkSets out;
    for (const auto& [branch, files] : ours)
        for (const WorkFile& f : files) {
            const WorkFile* const there = find(file, branch, f.path);
            if (!there) {  // (taken out of the file since, and not visited here since)
                if (const WorkFile* was = find(was_file, branch, f.path); was && f.when <= was->when) continue;
                out[branch].push_back(f);
                continue;
            }
            const WorkFile &first = there->when > f.when ? *there : f, &then = there->when > f.when ? f : *there;
            WorkFile both = first;
            for (const u32 l : then.lines)
                if (both.lines.size() < kWorkPlacesMost && std::ranges::none_of(both.lines, [&](u32 k) { return (k > l ? k - l : l - k) <= kWorkPlaceLines; })) both.lines.push_back(l);
            out[branch].push_back(std::move(both));
        }
    for (const auto& [branch, files] : file)
        for (const WorkFile& f : files) {
            if (find(ours, branch, f.path)) continue;
            if (const WorkFile* was = find(was_ours, branch, f.path); was && f.when <= was->when) continue;  // (forgotten here)
            out[branch].push_back(f);
        }
    for (auto& [branch, files] : out) {
        std::ranges::stable_sort(files, std::greater{}, &WorkFile::when);
        if (files.size() > kWorkFilesMost) files.resize(kWorkFilesMost);
    }
    return out;
}

std::string workset_text(const WorkSets& sets) {
    std::string out;
    for (const auto& [branch, files] : sets)
        for (const WorkFile& f : files) {
            out += branch + "\t" + f.path + "\t" + std::to_string(f.when) + "\t";
            for (size_t i = 0; i < f.lines.size(); ++i) out += (i ? "," : "") + std::to_string(f.lines[i]);
            out += "\n";
        }
    return out;
}

WorkSets workset_parse(std::string_view text) {
    WorkSets sets;
    while (!text.empty()) {
        const size_t nl = text.find('\n');
        std::string_view line = text.substr(0, nl);
        text = nl == std::string_view::npos ? std::string_view{} : text.substr(nl + 1);
        std::string_view part[4];
        size_t n = 0;
        while (n < 4) {
            const size_t tab = n < 3 ? line.find('\t') : std::string_view::npos;
            part[n++] = line.substr(0, tab);
            if (tab == std::string_view::npos) break;
            line = line.substr(tab + 1);
        }
        if (n < 3 || part[0].empty() || part[1].empty()) continue;
        WorkFile f;
        f.path = std::string(part[1]);
        std::from_chars(part[2].data(), part[2].data() + part[2].size(), f.when);
        for (std::string_view ls = n > 3 ? part[3] : std::string_view{}; !ls.empty();) {
            const size_t comma = ls.find(',');
            u32 l = 0;
            const std::string_view one = ls.substr(0, comma);
            std::from_chars(one.data(), one.data() + one.size(), l);
            if (l) f.lines.push_back(l);
            ls = comma == std::string_view::npos ? std::string_view{} : ls.substr(comma + 1);
        }
        std::vector<WorkFile>& files = sets[std::string(part[0])];
        if (files.size() < kWorkFilesMost && std::ranges::find(files, f.path, &WorkFile::path) == files.end()) files.push_back(std::move(f));
    }
    return sets;
}

}  // namespace blit
