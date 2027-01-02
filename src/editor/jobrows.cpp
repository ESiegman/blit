#include "jobrows.hpp"

#include <algorithm>
#include <span>
#include <string_view>

namespace blit {

std::string job_heading(const BuildJobRow& j) { return j.on.empty() ? "Jobs" : "Jobs on " + j.on; }

std::string job_row_draw(TextBox& box, Font& font, u32 y, const std::vector<BuildJobRow>& all, size_t i) {
    // (Two columns between each: text in the UI face is set from a column's
    // start only after as many, and what ends at the box's last one ends there.)
    constexpr u32 kGap = 2, kNameLeast = 6, kLastLeast = 4;
    u32 ids = 0, states = 0;  // (the columns' widths)
    for (const BuildJobRow& j : all) ids = std::max(ids, width_of(j.id)), states = std::max(states, width_of(j.state));
    const BuildJobRow& j = all[i];
    std::string said;
    const auto cell = [&](u32 c, std::string_view text, u32 wide, Ink in) {
        if (c >= box.cols || text.empty()) return;
        const std::string fits = fit_text(text, std::min(wide, box.cols - c));
        put(box, font, y, c, fits, in);
        said += (said.empty() ? "" : " ") + fits;
    };
    cell(2, j.id, ids, ink::kText);
    cell(2 + ids + kGap, j.state, states, j.bad ? ink::kError : j.running ? ink::kAccent : ink::kMuted);
    // The name, and at the right the node (or the counts), each row's name
    // having what its own leaves: a long one is cut, and in a tab too narrow
    // for both it is left out.
    const u32 at = 2 + ids + kGap + states + kGap, room = at < box.cols ? box.cols - at : 0;
    const std::string& last = j.counts.empty() ? j.node : j.counts;
    const u32 least = std::min(width_of(j.name), kNameLeast) + kGap, wide = width_of(last);
    const u32 right = wide > 0 && room >= least + std::min(wide, kLastLeast) ? std::min(wide, room - least) : 0;
    cell(at, j.name, right ? room - right - kGap : room, ink::kMuted);
    if (right) cell(box.cols - right, last, right, ink::kMuted);
    return said;
}

std::string job_row_text(const BuildJobRow& j) { return j.id + " " + (j.counts.empty() ? j.state : j.counts) + " " + j.name + (j.node.empty() ? "" : " " + j.node); }

std::vector<Hint> job_row_keys(const BuildJobRow& j, u32 cols, Font& font) {
    std::vector<Hint> keys = {{"Enter", "follow its log"}};
    if (j.live) keys.emplace_back("Delete", "cancel it");
    if (!j.node.empty()) keys.emplace_back("N", "open its node");
    if (hints_width(std::span(keys).subspan(1), font) <= cols) return keys;
    for (Hint& k : keys) k.second = k.first == "Enter" ? "log" : k.first == "N" ? "node" : "cancel";
    return keys;
}

}  // namespace blit
