#include "archlive.hpp"

#include <algorithm>
#include <set>

#include "fsio.hpp"

namespace blit {

bool ArchLive::text_of(const std::string& path, const File& f, std::string* text) const {
    if (f.typed) return *text = *f.typed, true;
    return fs_read(root_ + "/" + path, text, 1u << 20);
}

bool ArchLive::follow(const std::string& root, const ArchRules& rules, bool disk, const std::vector<ArchTyped>& typed) {
    read_ = 0;
    if (root != root_ || rules.exclude != exclude_) {
        files_.clear();
        root_ = root, exclude_ = rules.exclude;
        disk = true;
    }
    std::set<std::string> changed;
    bool everyone = false;  // (the project's files, or what they define, are others)
    if (disk) {
        std::set<std::string> there;
        for (auto& [path, stamp] : arch_paths(root, 20000, [&](const std::string& p) { return rules.excluded(p); })) {
            const auto [it, fresh] = files_.try_emplace(path);
            if (fresh || it->second.stamp != stamp) {
                it->second.stamp = stamp;
                if (fresh) everyone = true;
                if (!it->second.typed) changed.insert(path);
            }
            there.insert(std::move(path));
        }
        everyone |= std::erase_if(files_, [&](const auto& f) { return !there.contains(f.first) && !f.second.typed; }) > 0;
    }
    for (const ArchTyped& t : typed) {
        if (!arch_source(t.path) || rules.excluded(t.path)) continue;
        const auto it = files_.find(t.path);
        if (it == files_.end()) {
            if (!t.text) continue;
            everyone = true;  // (a file not saved yet)
            files_[t.path].typed = t.text;
        } else if (it->second.typed != t.text) {
            it->second.typed = t.text;
        } else continue;
        changed.insert(t.path);
    }
    std::map<std::string, std::string> texts;
    for (const std::string& path : changed) {
        const auto it = files_.find(path);
        if (it == files_.end()) continue;
        std::string text;
        ++read_;
        if (!text_of(path, it->second, &text)) {
            files_.erase(it);
            everyone = true;
            continue;
        }
        ArchFacts facts = arch_facts(path, text);
        if (facts != it->second.facts) it->second.facts = std::move(facts), everyone = true;
        texts[path] = std::move(text);
    }
    if (everyone) {
        names_ = {};
        for (const auto& [path, f] : files_) names_.add(path, f.facts);
    }
    for (auto& [path, f] : files_) {
        const auto had = texts.find(path);
        if (had == texts.end() && !everyone) continue;
        std::string text;
        if (had != texts.end()) text = std::move(had->second);
        else if (++read_; !text_of(path, f, &text)) continue;
        f.deps = names_.deps(path, text);
    }
    return everyone || !changed.empty();
}

std::vector<std::string> ArchLive::files() const {
    std::vector<std::string> out;
    for (const auto& [path, f] : files_) out.push_back(path);
    return out;
}

std::vector<ArchDep> ArchLive::deps() const {
    std::vector<ArchDep> out;
    for (const auto& [path, f] : files_) out.insert(out.end(), f.deps.begin(), f.deps.end());
    return out;
}

}  // namespace blit
