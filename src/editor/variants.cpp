#include "variants.hpp"

#include <algorithm>

namespace blit {

namespace {

std::vector<std::string_view> lines_of(std::string_view text) {
    std::vector<std::string_view> out;
    for (size_t at = 0; at < text.size();) {
        const size_t nl = text.find('\n', at);
        const size_t end = nl == std::string_view::npos ? text.size() : nl;
        out.push_back(text.substr(at, end - at));
        at = end + 1;
    }
    return out;
}

std::string_view lead(std::string_view l) {
    const size_t a = l.find_first_not_of(" \t");
    return l.substr(0, a == std::string_view::npos ? l.size() : a);
}

// "# @variant NAME" / "# @end": which, and the name.
int marker(std::string_view l, std::string_view comment, std::string* name) {
    std::string_view t = l.substr(lead(l).size());
    if (comment.empty() || !t.starts_with(comment)) return 0;
    t.remove_prefix(comment.size());
    while (!t.empty() && t.front() == ' ') t.remove_prefix(1);
    while (!t.empty() && (t.back() == ' ' || t.back() == '\r')) t.remove_suffix(1);
    if (t == "@end") return 2;
    if (!t.starts_with("@variant")) return 0;
    t.remove_prefix(8);
    while (!t.empty() && t.front() == ' ') t.remove_prefix(1);
    *name = std::string(t.empty() ? std::string_view("?") : t);
    return 1;
}

// Whether a line is commented out at the block's column (as a switch does it).
bool commented(std::string_view l, std::string_view comment, size_t col) {
    if (l.find_first_not_of(" \t\r") == std::string_view::npos) return true;  // (blank lines are either)
    const size_t ld = lead(l).size();
    return ld <= col && l.substr(ld).starts_with(comment);
}

}  // namespace

std::vector<VariantBlock> variant_blocks(std::string_view text, std::string_view comment) {
    std::vector<VariantBlock> out;
    const std::vector<std::string_view> ls = lines_of(text);
    VariantBlock cur;
    bool in = false;
    for (u32 i = 0; i < ls.size(); ++i) {
        std::string name;
        const int m = marker(ls[i], comment, &name);
        if (m == 1) {
            if (!in) cur = {}, cur.first = i, cur.indent = std::string(lead(ls[i])), in = true;
            else cur.variants.back().to = i;
            cur.variants.push_back({name, i, i + 1, i + 1, false});
        } else if (m == 2 && in) {
            cur.variants.back().to = i;
            cur.end = i;
            // (Active: the variant whose lines are not commented out.)
            const size_t col = cur.indent.size();
            for (VariantBlock::Variant& v : cur.variants) {
                bool any = false, all = true;
                for (u32 k = v.from; k < v.to; ++k) {
                    if (ls[k].find_first_not_of(" \t\r") == std::string_view::npos) continue;
                    any = true;
                    all = all && commented(ls[k], comment, col);
                }
                v.active = any && !all;
            }
            out.push_back(std::move(cur));
            in = false;
        }
    }
    return out;
}

std::vector<std::string> active_variants(std::string_view text, std::string_view comment) {
    std::vector<std::string> out;
    for (const VariantBlock& b : variant_blocks(text, comment))
        for (const VariantBlock::Variant& v : b.variants)
            if (v.active) out.push_back(v.name);
    return out;
}

bool variant_switch(std::string_view text, std::string_view comment, const VariantBlock& b, const std::string& name, std::string* lines) {
    if (std::ranges::none_of(b.variants, [&](const VariantBlock::Variant& v) { return v.name == name; })) return false;
    const std::vector<std::string_view> ls = lines_of(text);
    const size_t col = b.indent.size();
    lines->clear();
    for (u32 i = b.first; i <= b.end && i < ls.size(); ++i) {
        std::string l(ls[i]);
        const VariantBlock::Variant* of = nullptr;
        for (const VariantBlock::Variant& v : b.variants)
            if (i >= v.from && i < v.to) of = &v;
        if (of && l.find_first_not_of(" \t\r") != std::string::npos) {
            const size_t at = std::min(col, lead(l).size());  // (the block's column, or where a line indented less starts)
            if (of->name == name && !of->active && commented(l, comment, col)) {  // (in: the comment and a space after it taken out)
                l.erase(at, comment.size());
                if (l.size() > at && l[at] == ' ') l.erase(at, 1);
            } else if (of->name != name && of->active) {  // (out: its own comments too, or they would come back as code)
                l.insert(at, std::string(comment) + " ");
            }
        }
        *lines += l + "\n";
    }
    return true;
}

std::string variant_wrap(std::string_view lines, std::string_view comment, const std::string& a, const std::string& b) {
    const std::vector<std::string_view> ls = lines_of(lines);
    // (The markers as far in as the line of code indented least: that is
    // where the comments go, and where a switch looks for them.)
    const auto blank = [](std::string_view l) { return l.find_first_not_of(" \t\r") == std::string_view::npos; };
    const auto least = std::ranges::min_element(ls, {}, [&](std::string_view l) { return blank(l) ? std::string_view::npos : lead(l).size(); });
    const std::string indent = least == ls.end() || blank(*least) ? std::string() : std::string(lead(*least));
    const size_t col = indent.size();
    const std::string c(comment);
    std::string out = indent + c + " @variant " + a + "\n";
    for (const std::string_view l : ls) out += std::string(l) + "\n";
    out += indent + c + " @variant " + b + "\n";
    for (const std::string_view l : ls) {
        std::string x(l);
        if (x.find_first_not_of(" \t\r") != std::string::npos) {
            x.insert(col, c + " ");
        }
        out += x + "\n";
    }
    out += indent + c + " @end\n";
    return out;
}

std::string variant_comment(std::string_view path) {
    const size_t dot = path.rfind('.');
    const std::string_view ext = dot == std::string_view::npos ? std::string_view() : path.substr(dot + 1);
    if (ext == "m") return "%";
    if (ext == "py" || ext == "pyw" || ext == "r" || ext == "R" || ext == "sh" || ext == "jl" || ext == "ipynb") return "#";
    return {};
}

}  // namespace blit
