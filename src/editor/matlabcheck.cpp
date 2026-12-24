#include "matlabcheck.hpp"

#include <algorithm>
#include <tuple>

#include "strutil.hpp"

namespace blit {

std::vector<MatlabCheck> matlab_checks(std::string_view text) {
    std::vector<MatlabCheck> found;
    if (text.size() > (1u << 20)) return found;  // (made by a program: it is checked where files are opened and saved, at once)
    const MatSource file = matlab_read(text);
    for (const MatFunction& fn : file.functions) {
        matlab_flow_checks(text, file, fn, found);
        matlab_parfor_checks(text, fn, found);
    }
    std::erase_if(found, [&](const MatlabCheck& c) {
        return std::ranges::any_of(file.oks, [&](const MatOk& ok) { return (!ok.line || ok.line == c.line) && (ok.id.empty() || ok.id == str_lower(c.id)); });
    });
    const auto key = [](const MatlabCheck& c) { return std::tie(c.line, c.col, c.id, c.message); };
    std::ranges::sort(found, {}, key);
    found.erase(std::unique(found.begin(), found.end(), [&](const MatlabCheck& a, const MatlabCheck& b) { return key(a) == key(b); }), found.end());
    return found;
}

std::vector<MatlabCheck> matlab_unsaid(std::vector<MatlabCheck> found, const MatlabSays& said) {
    std::erase_if(found, [&](const MatlabCheck& c) { return std::ranges::any_of(said, [&](const auto& s) { return s.first == c.line && s.second == c.id; }); });
    return found;
}

}  // namespace blit
