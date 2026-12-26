// Markdown's headings by their names, and tables of contents (mdcontents.hpp).
#include "mdcontents.hpp"

#include <algorithm>

#include "mdparse.hpp"
#include "mdtext.hpp"
#include "strutil.hpp"

namespace blit {

namespace {

void headings_in(const std::vector<MdBlock>& blocks, const MdRefs& refs, bool nested, MdSlugs& names, std::vector<MdHeading>& out) {
    for (const MdBlock& b : blocks) {
        if (b.kind == MdBlock::kNote) continue;
        if (b.kind == MdBlock::kHeading) {
            std::vector<MdSpan> spans;
            md_inline(md_joined(b.text), {}, refs, spans);
            MdHeading h;
            h.level = b.level;
            h.line = b.line;
            h.nested = nested;
            for (const MdSpan& s : spans) h.title += s.brk ? " " : s.text;
            h.name = names.of(h.title);
            if (!h.title.empty()) out.push_back(std::move(h));
        }
        headings_in(b.kids, refs, true, names, out);
    }
}

// Whether the block is a comment alone on its line that says this.
bool says(const MdBlock& b, std::string_view what) {
    if (b.kind != MdBlock::kHtml || b.text.size() != 1) return false;
    std::string_view t = str_trim(b.text[0]);
    if (!t.starts_with("<!--") || !t.ends_with("-->") || t.size() < 7) return false;
    return str_lower(str_trim(t.substr(4, t.size() - 7))) == what;
}

std::string link_to(const MdHeading& h) {
    const std::string words = md_escape(h.title, false);
    return h.name.empty() ? words : md_link(words, "#" + h.name);
}

}  // namespace

std::vector<MdHeading> md_headings(std::string_view text) {
    MdRefs refs;
    refs.scripts_apart = true;
    MdSlugs names;
    std::vector<MdHeading> out;
    headings_in(md_blocks(text, refs), refs, false, names, out);
    return out;
}

std::string md_contents(const std::vector<MdHeading>& headings) {
    std::string out;
    std::vector<int> under;  // (the levels it is under: one left out between two is no step in)
    for (const MdHeading& h : headings) {
        while (!under.empty() && under.back() >= h.level) under.pop_back();
        out += std::string(under.size() * 2, ' ') + "- " + link_to(h) + "\n";
        under.push_back(h.level);
    }
    return out;
}

bool md_contents_change(std::string_view text, u64 line, TextChange* change, std::string* why) {
    MdRefs refs;
    const std::vector<MdBlock> blocks = md_blocks(text, refs);
    const std::vector<std::string_view> lines = str_split(text, '\n');
    const auto start = [&](u64 l) { return l < lines.size() ? static_cast<u64>(lines[l].data() - text.data()) : static_cast<u64>(text.size()); };
    const auto blank = [&](u64 l) { return l >= lines.size() || str_trim(lines[l]).empty(); };
    const bool crlf = !lines.empty() && lines[0].ends_with('\r');

    const auto open = std::ranges::find_if(blocks, [](const MdBlock& b) { return says(b, "toc"); });
    const auto close = open == blocks.end() ? open : std::find_if(open, blocks.end(), [](const MdBlock& b) { return says(b, "tocstop") || says(b, "/toc"); });
    u64 at = 0, to = 0;  // (the lines that go)
    std::string before = "\n", after = "\n";
    if (open != blocks.end()) {
        at = open->line + 1;
        to = close == blocks.end() ? at : close->line;
        if (close == blocks.end()) after += std::string("<!-- tocstop -->\n") + (blank(at) ? "" : "\n");
    } else {
        if (blocks.empty()) return *why = "There are no headings to list", false;
        u64 next = line;
        while (next < lines.size() && blank(next)) ++next;
        if (blank(line) && (next >= lines.size() || std::ranges::any_of(blocks, [&](const MdBlock& b) { return b.line == next; }))) {
            at = line;  // (between two blocks)
        } else {
            size_t in = 0;
            while (in + 1 < blocks.size() && blocks[in + 1].line <= line) ++in;
            const MdBlock& b = blocks[in];
            at = b.line;
            if (b.kind == MdBlock::kHeading) at += str_trim(lines[b.line]).starts_with('#') ? 1 : b.text.size() + 1;  // (a line under it: its words' lines, and that one)
        }
        to = at;
        before = std::string(at > 0 && !blank(at - 1) ? "\n" : "") + "<!-- toc -->\n\n";
        after += std::string("<!-- tocstop -->\n") + (blank(at) ? "" : "\n");
    }

    std::vector<MdHeading> below;
    for (MdHeading& h : md_headings(text))
        if (h.line >= to && !h.nested) below.push_back(std::move(h));
    if (below.empty()) return *why = open == blocks.end() ? "There are no headings below here to list" : "There are no headings below the table of contents to list", false;
    std::string put = before + md_contents(below) + after;
    if (crlf)
        for (size_t p = 0; (p = put.find('\n', p)) != std::string::npos; p += 2) put.insert(p, "\r");
    const TextChange made{start(at), start(to), std::move(put)};
    if (text.substr(made.at, made.to - made.at) == made.with) return *why = "The table of contents is up to date", false;
    *change = made;
    return true;
}

std::string md_heading_link(std::string_view text, u64 line) {
    std::string out;
    for (const MdHeading& h : md_headings(text))
        if (h.line <= line) out = link_to(h);
    return out;
}

}  // namespace blit
