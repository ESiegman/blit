#include "rulewaive.hpp"

#include <algorithm>

#include "accepted.hpp"
#include "codetext.hpp"

namespace blit {

std::string rule_waive_comment(std::string_view text, const RuleHit& hit, std::string_view lang, std::string_view reason, std::string* why, const std::string& until) {
    const CodeStyle& style = code_style(lang);
    const std::string_view open = *style.line ? style.line : style.open, close = *style.line ? "" : style.close;
    if (open.empty()) return *why = "blit knows no comment of this language", std::string();
    std::string_view rest = text, line, before;
    for (u32 n = 1; take_line(&rest, &line) && n < hit.line; ++n) before = line;
    if (before.ends_with('\\')) return *why = "a comment cannot stand inside a macro of several lines", std::string();
    const std::string indent(line.substr(0, std::min(line.size(), line.find_first_not_of(" \t"))));
    // What each tool reads, one that must come first before the others.
    std::vector<const RuleTool*> tools;
    for (const RuleHit::By& b : hit.by)
        if (std::ranges::find(tools, b.tool) == tools.end()) tools.push_back(b.tool);
    std::ranges::stable_sort(tools, [](const RuleTool* a, const RuleTool* b) { return a->ignore_first && !b->ignore_first; });
    std::string words;
    for (const RuleTool* t : tools) {
        std::vector<std::string> checks;
        for (const RuleHit::By& b : hit.by)
            if (b.tool == t && std::ranges::find(checks, b.check) == checks.end()) checks.push_back(b.check);
        words += (words.empty() ? "" : " ; ") + t->ignore(checks);
    }
    std::string said(reason);
    std::ranges::replace(said, '\n', ' ');
    // (Nothing in the reason may end the comment, or carry it on over the next line.)
    if (!close.empty())
        for (size_t i; (i = said.find(close)) != std::string::npos;) said.erase(i, close.size());
    while (said.ends_with('\\') || said.ends_with(' ')) said.pop_back();
    auto comment = [&](const std::string& s) { return indent + std::string(open) + " " + s + (close.empty() ? "" : " " + std::string(close)) + "\n"; };
    return comment(accepted_comment(said, until)) + comment(words);
}

}  // namespace blit
