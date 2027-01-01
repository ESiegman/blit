#include "dtpinload.hpp"

#include <map>
#include <string_view>

#include "fsio.hpp"
#include "strutil.hpp"

namespace blit {

std::vector<const DtPinRule*> DtPinsLoaded::rules() const {
    std::vector<const DtPinRule*> out;
    for (const DtPinRule& p : own) out.push_back(&p);
    for (const DtPinRule& p : dt_pin_rules()) out.push_back(&p);
    return out;
}

DtPinsLoaded dt_load_pins(const DtSource& s, const std::string& root, std::stop_token stop) {
    DtPinsLoaded r;
    r.tree = dt_load(s, stop);
    if (std::string text; !root.empty() && fs_read(root + "/.blit/pins.json", &text, 1u << 20)) dt_pin_rules_read(text, &r.own, &r.rules_why);
    const auto pins = [rules = r.rules()](const DtTree& t) {
        std::map<int, std::vector<std::string>> lines;
        return dt_pins(t, rules, [&](int file) -> const std::vector<std::string>* {
            const auto [it, fresh] = lines.try_emplace(file);
            std::string text;
            if (fresh && static_cast<size_t>(file) < t.files.size() && fs_read(t.files[static_cast<size_t>(file)], &text, 16u << 20))
                for (const std::string_view l : str_split(text, '\n')) it->second.emplace_back(l);
            return &it->second;
        });
    };
    if (r.tree.ok) r.pins = pins(r.tree.tree);
    if (r.tree.ok && !r.tree.board.nodes.empty()) r.before = pins(r.tree.board);
    return r;
}

}  // namespace blit
