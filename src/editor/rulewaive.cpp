#include "rulewaive.hpp"

#include <algorithm>

#include "codetext.hpp"
#include "finder.hpp"
#include "strutil.hpp"

namespace blit {

const RuleWaiver* RuleWaivers::find(std::string_view rule, std::string_view path) const {
    for (const RuleWaiver& w : list)
        if (w.rule == rule && Finder::glob(w.path, path)) return &w;
    return nullptr;
}

RuleWaivers rule_waivers(std::string_view text) {
    RuleWaivers r;
    std::string_view line;
    for (u32 n = 1; take_line(&text, &line); ++n) {
        line = str_trim(line);
        if (line.empty() || line.front() == '#') continue;
        const size_t gap = line.find_first_of(" \t");
        if (gap == std::string_view::npos || line.find(':') < gap) {
            r.wrong.push_back({n, "Not a waiver: \"RULE PATH: reason\""});
            continue;
        }
        const std::string_view rest = str_trim(line.substr(gap));
        const size_t colon = rest.find(':');
        RuleWaiver w;
        w.line = n;
        w.rule = line.substr(0, gap);
        w.path = str_trim(rest.substr(0, colon));
        if (colon != std::string_view::npos) w.reason = str_trim(rest.substr(colon + 1));
        if (w.path.empty()) r.wrong.push_back({n, "Not a waiver: \"RULE PATH: reason\""});
        else if (w.reason.empty()) r.wrong.push_back({n, "This waiver has no reason, so it waives nothing: write one after a colon"});
        else r.list.push_back(std::move(w));
    }
    return r;
}

std::string rule_waiver_added(std::string_view text, const RuleWaiver& w) {
    std::string out(text);
    if (out.empty())
        out = "# Findings of the rule checks that this project accepts, a line each, with the reason:\n"
              "#   RULE PATH: reason\n"
              "# A * in a path is any run of characters in a name, ** any number of folders.\n";
    if (!out.ends_with('\n')) out += '\n';
    std::string reason = w.reason;  // (one line)
    std::ranges::replace(reason, '\n', ' ');
    return out + w.rule + " " + w.path + ": " + reason + "\n";
}

std::string rule_waive_comment(std::string_view text, const RuleHit& hit, std::string_view lang, std::string_view reason, std::string* why) {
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
    return comment("Waived: " + said) + comment(words);
}

}  // namespace blit
