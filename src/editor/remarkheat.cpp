#include "remarkheat.hpp"

#include <algorithm>
#include <cstdio>

#include "loopreport.hpp"
#include "paths.hpp"
#include "profile.hpp"

namespace blit {

std::shared_ptr<const LineHeat> line_heat(const Profile* p) {
    if (!p || p->lines.empty() || !p->weight) return nullptr;
    auto out = std::make_shared<LineHeat>();
    out->total = p->weight;
    for (const auto& [file, lines] : p->lines)
        for (const auto& [line, l] : lines)
            if (l.self) out->files[file][line] = l.self;
    return out;
}

u64 RemarkHeat::of(const std::string& path, u32 line) {
    const auto [it, fresh] = files_.try_emplace(path);
    File& f = it->second;
    if (fresh) {
        const std::string tidy = tidy_path(path);
        auto at = heat_.files.find(tidy);
        if (at == heat_.files.end()) at = heat_.files.find(real_path(tidy));  // (a folder reached through a link)
        if (at != heat_.files.end()) {
            f.lines = &at->second;
            if (std::string text; read_(tidy, &text))
                for (const auto& [from, to] : source_loops(text)) f.loops[from] = std::max(f.loops[from], to);
        }
    }
    if (!f.lines || !line) return 0;
    u32 to = line;
    if (const auto loop = f.loops.find(line); loop != f.loops.end()) to = loop->second;
    u64 sum = 0;
    for (auto l = f.lines->lower_bound(line); l != f.lines->end() && l->first <= to; ++l) sum += l->second;
    return sum;
}

std::string heat_share(u64 weight, u64 total) {
    if (!weight || !total) return {};
    const double share = 100 * static_cast<double>(weight) / static_cast<double>(total);
    char out[32];
    std::snprintf(out, sizeof out, share < 0.1 ? "<0.1%%" : share < 10 ? "%.1f%%" : "%.0f%%", std::min(share, 100.0));
    return out;
}

void remarks_by_heat(std::vector<BuildProblem>* found, const LineHeat* heat, const std::function<bool(const std::string&, std::string*)>& read) {
    if (heat) {
        RemarkHeat of(*heat, read);
        std::vector<u64> weights;
        for (const BuildProblem& p : *found) weights.push_back(of.of(p.path, p.line));
        if (std::ranges::any_of(weights, [](u64 w) { return w > 0; }))
            for (size_t i = 0; i < weights.size(); ++i) {
                BuildProblem& p = (*found)[i];
                p.heat = weights[i];
                if (p.heat) p.message += " \xC2\xB7 " + heat_share(p.heat, heat->total) + " of the profile";
            }
    }
    std::ranges::stable_sort(*found, std::ranges::greater{}, &BuildProblem::heat);
}

}  // namespace blit
