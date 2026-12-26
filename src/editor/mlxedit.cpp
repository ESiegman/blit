#include "mlxedit.hpp"

#include <algorithm>
#include <map>
#include <span>
#include <utility>
#include <vector>

#include "archive.hpp"
#include "entities.hpp"
#include "strutil.hpp"

namespace blit {

namespace {

// ---------------------------------------------------------------- the XML

std::string_view local_name(std::string_view tag) {
    const std::string_view n = tag.substr(0, tag.find_first_of(" \t\r\n/>"));
    const size_t colon = n.find(':');
    return colon == std::string_view::npos ? n : n.substr(colon + 1);
}

// An element (or, named "", a stretch of text), its bytes and what is in it.
struct Node {
    std::string_view name, tag, raw, inner;  // (tag: between its < and >)
    std::string text;                        // (of a stretch of text)
    std::vector<Node> kids;
};

constexpr int kDeepest = 64;  // (deeper than any live script goes: read as text, not down a stack without end)

std::string_view attr(std::string_view tag, std::string_view name) {
    for (size_t at = 0; (at = tag.find(name, at)) != std::string_view::npos; ++at) {
        const size_t eq = at + name.size();
        if (at == 0 || (tag[at - 1] != ' ' && tag[at - 1] != ':' && tag[at - 1] != '\n') || eq + 1 >= tag.size() || tag[eq] != '=' || (tag[eq + 1] != '"' && tag[eq + 1] != '\'')) continue;
        const size_t end = tag.find(tag[eq + 1], eq + 2);
        return end == std::string_view::npos ? std::string_view{} : tag.substr(eq + 2, end - eq - 2);
    }
    return {};
}

// Where the tag that starts at `lt` ends (past its >), a > inside quotes not it.
size_t tag_end(std::string_view s, size_t lt) {
    char quote = 0;
    for (size_t i = lt + 1; i < s.size(); ++i) {
        if (quote) quote = s[i] == quote ? '\0' : quote;
        else if (s[i] == '"' || s[i] == '\'') quote = s[i];
        else if (s[i] == '>') return i + 1;
    }
    return std::string_view::npos;
}

// The nodes from `at` to the end tag of what they are in (left at it).
bool nodes(std::string_view s, size_t* at, int depth, std::vector<Node>* out) {
    while (*at < s.size()) {
        if (s[*at] != '<') {
            const size_t lt = std::min(s.find('<', *at), s.size());
            Node n;
            n.raw = s.substr(*at, lt - *at);
            n.text = entities_read(n.raw);
            out->push_back(std::move(n));
            *at = lt;
            continue;
        }
        const std::string_view here = s.substr(*at);
        if (here.starts_with("</")) return true;
        if (here.starts_with("<![CDATA[")) {
            const size_t end = s.find("]]>", *at);
            if (end == std::string_view::npos) return false;
            Node n;
            n.raw = s.substr(*at, end + 3 - *at);
            n.text = std::string(s.substr(*at + 9, end - *at - 9));
            out->push_back(std::move(n));
            *at = end + 3;
            continue;
        }
        if (here.starts_with("<!--") || here.starts_with("<?") || here.starts_with("<!")) {
            const std::string_view close = here.starts_with("<!--") ? "-->" : here.starts_with("<?") ? "?>" : ">";
            const size_t end = s.find(close, *at + 2);
            if (end == std::string_view::npos) return false;
            *at = end + close.size();
            continue;
        }
        const size_t start = *at, gt = tag_end(s, start);
        if (gt == std::string_view::npos || depth >= kDeepest) return false;
        Node n;
        n.tag = s.substr(start + 1, gt - start - 2);
        n.name = local_name(n.tag);
        *at = gt;
        if (!n.tag.ends_with('/')) {
            if (!nodes(s, at, depth + 1, &n.kids) || *at >= s.size()) return false;
            n.inner = s.substr(gt, *at - gt);
            const size_t close = s.find('>', *at);
            if (close == std::string_view::npos || local_name(s.substr(*at + 2, close - *at - 2)) != n.name) return false;
            *at = close + 1;
        }
        n.raw = s.substr(start, *at - start);
        out->push_back(std::move(n));
    }
    return depth == 0;
}

const Node* kid(const Node& n, std::string_view name) {
    for (const Node& k : n.kids)
        if (k.name == name) return &k;
    return nullptr;
}

// A customXml element's property (<w:attr w:name="altText" w:val="..."/>).
std::string property(const Node& n, std::string_view name) {
    if (const Node* pr = kid(n, "customXmlPr"))
        for (const Node& a : pr->kids)
            if (a.name == "attr" && attr(a.tag, "name") == name) return entities_read(attr(a.tag, "val"));
    return {};
}

std::string all_text(const Node& n) {
    if (n.name.empty()) return n.text;
    if (n.name == "customXmlPr" || n.name == "rPr" || n.name == "pPr") return {};
    if (n.name == "br" || n.name == "cr") return "\n";
    if (n.name == "tab") return "\t";
    std::string out;
    for (const Node& k : n.kids) out += all_text(k);
    return out;
}

// ---------------------------------------------------------------- the text

// The text's marks (Markdown's, as MATLAB's plain-text live code has them).
bool marked(char c) { return c == '\\' || c == '*' || c == '_' || c == '`' || c == '$' || c == '[' || c == ']' || c == '<'; }

std::string md_escaped(std::string_view s) {
    std::string out;
    for (const char c : s) {
        if (marked(c)) out += '\\';
        out += c == '\n' ? ' ' : c;
    }
    return out;
}

std::string md_unescaped(std::string_view s) {
    std::string out;
    for (size_t i = 0; i < s.size(); ++i) {
        if (s[i] == '\\' && i + 1 < s.size() && marked(s[i + 1])) ++i;
        out += s[i];
    }
    return out;
}

constexpr u8 kBold = 1, kItalic = 2, kUnder = 4, kMono = 8;

struct Look {
    std::map<std::string, std::string, std::less<>> marks;  // (what a mark ![..](blit:N) stands for: N, its bytes)
    std::string mark(std::string_view what, std::string_view raw) {
        std::string name;
        for (const char c : what)
            if ((c >= 'a' && c <= 'z') || (c >= 'A' && c <= 'Z') || (c >= '0' && c <= '9') || c == ' ' || c == '-') name += c;
        const std::string n = std::to_string(marks.size() + 1);
        marks[n] = std::string(raw);
        return "![" + (name.empty() ? std::string("element") : name.substr(0, 40)) + "](blit:" + n + ")";
    }
};

// Text put into `out` in its styles, their marks against its words (a space
// at either end is left outside them, where Markdown wants it).
void styled(std::string* out, std::string_view text, u8 flags) {
    if (text.empty()) return;
    const size_t a = text.find_first_not_of(' ');
    if (!flags || a == std::string_view::npos) return void(*out += md_escaped(text));
    const size_t b = text.find_last_not_of(' ') + 1;
    std::string open, close;
    if (flags & kUnder) open += "<u>", close = "</u>" + close;
    if (flags & kBold) open += "**", close = "**" + close;
    if (flags & kItalic) open += "*", close = "*" + close;
    if (flags & kMono) open += "`", close = "`" + close;
    *out += std::string(text.substr(0, a)) + open + md_escaped(text.substr(a, b - a)) + close + std::string(text.substr(b));
}

u8 run_flags(const Node& run) {
    u8 f = 0;
    if (const Node* pr = kid(run, "rPr"))
        for (const Node& k : pr->kids) {
            if (attr(k.tag, "val") == "false" || attr(k.tag, "val") == "none") continue;
            if (k.name == "b") f |= kBold;
            if (k.name == "i") f |= kItalic;
            if (k.name == "u") f |= kUnder;
            if (k.name == "rFonts" && attr(k.tag, "cs") == "monospace") f |= kMono;
        }
    return f;
}

std::string inline_text(const std::vector<Node>& kids, Look* look) {
    std::string out, held;
    u8 flags = 0;
    auto flush = [&] { styled(&out, held, flags), held.clear(); };
    for (const Node& n : kids) {
        if (n.name.empty() || n.name == "pPr" || n.name == "customXmlPr") continue;
        if (n.name == "r") {
            const u8 f = run_flags(n);
            if (f != flags) flush(), flags = f;
            for (const Node& k : n.kids) {
                if (k.name == "t") held += all_text(k);
                else if (k.name == "tab") held += '\t';
                else if (k.name == "br" || k.name == "cr") flush(), out += "<br>";
                else if (!k.name.empty() && k.name != "rPr") flush(), out += look->mark(k.name, k.raw);
            }
            continue;
        }
        flush();
        const std::string url = n.name == "hyperlink" ? entities_read(attr(n.tag, "docLocation")) : std::string();
        if (!url.empty() && url.find_first_of("() \n") == std::string::npos) {
            out += "[" + inline_text(n.kids, look) + "](" + url + ")";
        } else if (n.name == "customXml" && attr(n.tag, "element") == "equation" && all_text(n).find('\n') == std::string::npos && !str_trim(all_text(n)).empty()) {
            const std::string by = property(n, "displayStyle") == "true" ? "$$" : "$";
            out += by + md_escaped(str_trim(all_text(n))) + by;
        } else {
            out += look->mark(n.name == "customXml" ? attr(n.tag, "element") : n.name, n.raw);
        }
    }
    flush();
    return out;
}

// ---------------------------------------------------------------- the document's lines

struct Piece {
    std::string text, raw;  // (raw: an element in a line of code, a control's, whose words are `text`; "": plain)
};
struct Line {
    size_t para = 0;
    std::string shown;
    std::vector<Piece> pieces;  // (a line of code's)
};
struct Para {
    std::string raw;
    enum Kind : u8 { kText, kCode, kBreak, kTable, kOther } kind = kText;
    std::string style, props;  // (its pStyle's name, its <w:pPr>)
    size_t lines = 0;
};
struct Document {
    std::string head, tail;  // (what is before the first paragraph, and after the last)
    std::vector<Para> paras;
    std::vector<Line> lines;
    Look look;
};

// A table's rows as live code has them between two "%[text:table]" lines:
// "| A | B |", the line of dashes under the first. None: a table that a line
// a row cannot say (a cell of several paragraphs, a list, a table in it).
constexpr std::string_view kTableLine = "%[text:table]";

std::vector<std::vector<const Node*>> table_cells(const Node& table) {
    std::vector<std::vector<const Node*>> rows;
    for (const Node& tr : table.kids) {
        if (tr.name != "tr") continue;
        rows.emplace_back();
        for (const Node& tc : tr.kids)
            if (tc.name == "tc") rows.back().push_back(&tc);
    }
    return rows;
}

std::vector<std::string> table_lines(const Node& table, Look* look) {
    const std::vector<std::vector<const Node*>> rows = table_cells(table);
    std::vector<std::string> out{std::string(kTableLine)};
    Look marks = *look;
    for (const std::vector<const Node*>& row : rows) {
        if (row.empty() || row.size() != rows[0].size()) return {};
        std::string line = "%[text] |";
        for (const Node* tc : row) {
            const Node* only = nullptr;
            for (const Node& k : tc->kids) {
                if (k.name.empty() || k.name == "tcPr") continue;
                if (only || k.name != "p") return {};
                only = &k;
            }
            std::string cell;
            if (only) {
                const Node* props = kid(*only, "pPr");
                const Node* style = props ? kid(*props, "pStyle") : nullptr;
                if (style && attr(style->tag, "val") != "text") return {};
                for (const char c : inline_text(only->kids, &marks)) cell += c == '|' ? "\\|" : std::string(1, c);
            }
            if (cell.find('\n') != std::string::npos) return {};
            line += " " + std::string(str_trim(cell, " \t")) + " |";
        }
        out.push_back(std::move(line));
        if (out.size() == 2) {
            out.push_back("%[text] |");
            for (size_t i = 0; i < row.size(); ++i) out.back() += " --- |";
        }
    }
    if (out.size() == 1) return {};
    out.emplace_back(kTableLine);
    *look = std::move(marks);
    return out;
}

std::string heading_mark(std::string_view style) {
    if (style == "title") return "# ";
    if (style == "heading" || style == "heading1") return "## ";
    if (style == "heading2") return "### ";
    if (style == "heading3") return "#### ";
    return {};
}

void code_lines(const Node& p, std::vector<Line>* out, size_t para) {
    out->push_back({para, {}, {}});
    auto put = [&](const std::string& text, std::string_view raw) {
        if (!raw.empty() && text.find('\n') == std::string::npos) {
            out->back().shown += text;
            out->back().pieces.push_back({text, std::string(raw)});
            return;
        }
        for (size_t at = 0;; ) {
            const size_t nl = text.find('\n', at);
            std::string part = text.substr(at, nl == std::string::npos ? nl : nl - at);
            if (part.ends_with('\r')) part.pop_back();
            out->back().shown += part;
            if (!part.empty()) out->back().pieces.push_back({std::move(part), {}});
            if (nl == std::string::npos) break;
            out->push_back({para, {}, {}});
            at = nl + 1;
        }
    };
    for (const Node& n : p.kids) {
        if (n.name.empty() || n.name == "pPr") continue;
        const bool plain = n.name == "r" && std::ranges::all_of(n.kids, [](const Node& k) { return k.name.empty() || k.name == "t" || k.name == "rPr" || k.name == "br" || k.name == "cr" || k.name == "tab"; });
        put(all_text(n), plain ? std::string_view{} : n.raw);
    }
}

bool read_document(std::string_view xml, Document* d) {
    const size_t body = [&] {
        for (size_t at = 0; (at = xml.find('<', at)) != std::string_view::npos; ++at)
            if (local_name(xml.substr(at + 1)) == "body") return at;
        return std::string_view::npos;
    }();
    if (body == std::string_view::npos) return false;
    size_t at = tag_end(xml, body);
    if (at == std::string_view::npos || xml[at - 2] == '/') return false;
    std::vector<Node> kids;
    const size_t first = at;
    if (!nodes(xml, &at, 1, &kids)) return false;
    d->head = xml.substr(0, first);
    d->tail = xml.substr(at);
    for (const Node& n : kids) {
        if (n.name.empty()) continue;  // (white space between paragraphs)
        Para p;
        p.raw = n.raw;
        const size_t k = d->paras.size(), before = d->lines.size();
        const Node* props = n.name == "p" ? kid(n, "pPr") : nullptr;
        if (props) {
            p.props = props->raw;
            if (const Node* s = kid(*props, "pStyle")) p.style = std::string(attr(s->tag, "val"));
        }
        if (std::vector<std::string> rows = n.name == "tbl" ? table_lines(n, &d->look) : std::vector<std::string>{}; !rows.empty()) {
            p.kind = Para::kTable;
            for (std::string& l : rows) d->lines.push_back({k, std::move(l), {}});
        } else if (n.name != "p") {
            p.kind = Para::kOther;
            d->lines.push_back({k, "%[text] " + d->look.mark(n.name == "tbl" ? "table" : n.name, n.raw), {}});
        } else if (props && kid(*props, "sectPr") && p.style.empty()) {
            p.kind = Para::kBreak;
            d->lines.push_back({k, "%%", {}});
        } else if (p.style == "code") {
            p.kind = Para::kCode;
            code_lines(n, &d->lines, k);
        } else {
            std::string l = "%[text]";
            if (props)
                if (const Node* jc = kid(*props, "jc"); jc && (attr(jc->tag, "val") == "center" || attr(jc->tag, "val") == "right"))
                    l += "{\"align\":\"" + std::string(attr(jc->tag, "val")) + "\"}";
            l += " " + heading_mark(p.style);
            if (p.style == "ListParagraph") {
                const Node* num = props ? kid(*props, "numPr") : nullptr;
                const Node* id = num ? kid(*num, "numId") : nullptr;
                l += id && attr(id->tag, "val") == "2" ? "1. " : "- ";
            }
            l += inline_text(n.kids, &d->look);
            while (l.ends_with(' ')) l.pop_back();
            d->lines.push_back({k, std::move(l), {}});
        }
        p.lines = d->lines.size() - before;
        d->paras.push_back(std::move(p));
    }
    return true;
}

// ---------------------------------------------------------------- the text read back

std::string run_xml(std::string_view text, u8 flags) {
    if (text.empty()) return {};
    std::string out = "<w:r>";
    if (flags) {
        out += "<w:rPr>";
        if (flags & kMono) out += "<w:rFonts w:cs=\"monospace\"/>";
        if (flags & kBold) out += "<w:b/>";
        if (flags & kItalic) out += "<w:i/>";
        if (flags & kUnder) out += "<w:u/>";
        out += "</w:rPr>";
    }
    return out + "<w:t>" + entities_written(text) + "</w:t></w:r>";
}

// Where `mark` next closes what it opened before `from` (npos: nowhere, and
// the mark is only a character: "a * b").
size_t closes(std::string_view s, size_t from, std::string_view mark) {
    if (from >= s.size() || s[from] == ' ') return std::string_view::npos;
    for (size_t i = from; i < s.size(); ++i) {
        if (s[i] == '\\') {
            ++i;
            continue;
        }
        if (!s.substr(i).starts_with(mark)) continue;
        // (One * in a ** is that one's, not this one's.)
        if (mark == "*" && s.substr(i).starts_with("**") && !s.substr(i).starts_with("***")) {
            ++i;
            continue;
        }
        if (i > from && s[i - 1] != ' ') return i;
    }
    return std::string_view::npos;
}

std::string inline_xml(std::string_view s, const Look& look, int depth = 0) {
    std::string out, held;
    u8 flags = 0;
    auto flush = [&] { out += run_xml(held, flags), held.clear(); };
    auto toggles = [&](u8 f, size_t after, std::string_view mark) {
        if (!(flags & f) && closes(s, after, mark) == std::string_view::npos) return false;
        flush();
        flags ^= f;
        return true;
    };
    for (size_t i = 0; i < s.size();) {
        const std::string_view r = s.substr(i);
        if (r[0] == '\\' && r.size() > 1 && marked(r[1])) {
            held += r[1], i += 2;
            continue;
        }
        if (r.starts_with("**") && toggles(kBold, i + 2, "**")) {
            i += 2;
            continue;
        }
        if (r[0] == '*' && toggles(kItalic, i + 1, "*")) {
            ++i;
            continue;
        }
        if (r[0] == '`' && toggles(kMono, i + 1, "`")) {
            ++i;
            continue;
        }
        if ((r.starts_with("<u>") && !(flags & kUnder)) || (r.starts_with("</u>") && (flags & kUnder))) {
            flush();
            flags ^= kUnder;
            i += r[1] == '/' ? 4 : 3;
            continue;
        }
        if (r.starts_with("<br>")) {
            flush();
            out += "<w:r><w:br/></w:r>";
            i += 4;
            continue;
        }
        if (r[0] == '$') {
            const std::string_view by = r.starts_with("$$") ? "$$" : "$";
            const size_t end = closes(s, i + by.size(), by);
            // ("$5 and $6" is money: a digit after the second.)
            if (end != std::string_view::npos && !(by == "$" && end + 1 < s.size() && s[end + 1] >= '0' && s[end + 1] <= '9')) {
                flush();
                out += "<w:customXml w:element=\"equation\"><w:customXmlPr><w:attr w:name=\"displayStyle\" w:val=\"" + std::string(by == "$$" ? "true" : "false") +
                       "\"/></w:customXmlPr><w:r><w:t>" + entities_written(md_unescaped(s.substr(i + by.size(), end - i - by.size()))) + "</w:t></w:r></w:customXml>";
                i = end + by.size();
                continue;
            }
        }
        const bool mark = r.starts_with("![");
        if (mark || r[0] == '[') {
            size_t close = mark ? 2 : 1;
            while (close < r.size() && r[close] != ']') close += r[close] == '\\' ? 2 : 1;
            const size_t end = close + 1 < r.size() && r[close + 1] == '(' ? r.find(')', close) : std::string_view::npos;
            if (end != std::string_view::npos) {
                const std::string_view words = r.substr(mark ? 2 : 1, close - (mark ? 2 : 1)), to = r.substr(close + 2, end - close - 2);
                if (mark && to.starts_with("blit:")) {
                    flush();
                    if (const auto it = look.marks.find(to.substr(5)); it != look.marks.end()) out += it->second;
                    i += end + 1;
                    continue;
                }
                if (!mark && depth < 4 && !to.empty()) {
                    flush();
                    out += "<w:hyperlink w:docLocation=\"" + entities_written(to) + "\">" + inline_xml(words, look, depth + 1) + "</w:hyperlink>";
                    i += end + 1;
                    continue;
                }
            }
        }
        held += r[0], ++i;
    }
    flush();
    return out;
}

// A text line's paragraph; `was`, the one it stands in place of, lends its
// properties where it is of the same kind.
std::string text_xml(std::string_view line, const Document& d, const Para* was) {
    std::string_view s = line.substr(7);
    std::string align = "left";
    if (s.starts_with('{'))
        if (const size_t end = s.find('}'); end != std::string_view::npos) {
            if (s.substr(0, end).find("center") != std::string_view::npos) align = "center";
            if (s.substr(0, end).find("right") != std::string_view::npos) align = "right";
            s.remove_prefix(end + 1);
        }
    s = str_trim(s, " \t\r");
    std::string style = "text", num;
    size_t hashes = 0;
    while (hashes < s.size() && s[hashes] == '#') ++hashes;
    size_t digits = 0;
    while (digits < s.size() && s[digits] >= '0' && s[digits] <= '9') ++digits;
    if (hashes >= 1 && hashes <= 4 && hashes < s.size() && s[hashes] == ' ') {
        style = hashes == 1 ? "title" : hashes == 2 ? "heading" : hashes == 3 ? "heading2" : "heading3";
        s.remove_prefix(hashes + 1);
    } else if (s.starts_with("- ") || (digits && digits < 4 && s.substr(digits).starts_with(". "))) {
        style = "ListParagraph";
        num = s[0] == '-' ? "1" : "2";
        s.remove_prefix(s[0] == '-' ? 2 : digits + 2);
        // (MATLAB's own text ends a list's last item with one backslash.)
        size_t slashes = 0;
        while (slashes < s.size() && s[s.size() - 1 - slashes] == '\\') ++slashes;
        if (slashes % 2) s = str_trim(s.substr(0, s.size() - 1), " ");
    }
    // (A table, or another thing that is no paragraph, stands as it was.)
    if (s.starts_with("![") && s.ends_with(")") && s.find("](blit:") == s.rfind("](blit:"))
        if (const size_t at = s.find("](blit:"); at != std::string_view::npos && s.find(']') == at)
            if (const auto it = d.look.marks.find(s.substr(at + 7, s.size() - at - 8)); it != d.look.marks.end())
                for (const Para& p : d.paras)
                    if (p.kind == Para::kOther && p.raw == it->second) return it->second;
    const std::string had = !was || was->kind != Para::kText ? std::string() : was->style.empty() ? std::string("text") : was->style;
    const auto aligned = [&](std::string_view props) { return props.find("\"center\"") != std::string_view::npos ? "center" : props.find("\"right\"") != std::string_view::npos ? "right" : "left"; };
    const auto numbered = [](std::string_view props) { return props.find("numId w:val=\"2\"") != std::string_view::npos ? "2" : "1"; };
    const bool known = had == "text" || had == "ListParagraph" || !heading_mark(had).empty();
    std::string props;
    if (!had.empty() && align == aligned(was->props) && (had == style || (style == "heading" && had == "heading1") || (style == "text" && !known)) && (num.empty() || num == numbered(was->props)))
        props = was->props;
    else
        props = "<w:pPr><w:pStyle w:val=\"" + style + "\"/>" + (num.empty() ? "" : "<w:numPr><w:numId w:val=\"" + num + "\"/></w:numPr>") + "<w:jc w:val=\"" + align + "\"/></w:pPr>";
    return "<w:p>" + props + inline_xml(s, d.look) + "</w:p>";
}

// A row's cells, "| A | B |" ("\\|" is the character).
std::vector<std::string> row_cells(std::string_view line) {
    std::string_view s = str_trim(line.substr(7), " \t\r");
    if (s.starts_with('|')) s.remove_prefix(1);
    std::vector<std::string> out(1);
    for (size_t i = 0; i < s.size(); ++i) {
        if (s[i] == '\\' && i + 1 < s.size()) {
            if (s[i + 1] != '|') out.back() += s[i];
            out.back() += s[++i];
        } else if (s[i] == '|') {
            out.emplace_back();
        } else {
            out.back() += s[i];
        }
    }
    if (out.size() > 1 && str_trim(out.back(), " \t").empty()) out.pop_back();
    for (std::string& c : out) c = std::string(str_trim(c, " \t"));
    return out;
}

// The lines of a table (its two "%[text:table]" not) as one; `was`, the
// table they stand in place of, lends its look, and the cells left alone.
std::string table_xml(std::span<const std::string_view> lines, const Document& d, const Para* was) {
    std::vector<Node> old;
    size_t at = 0;
    if (was) (void)nodes(was->raw, &at, 0, &old);
    std::vector<std::vector<const Node*>> cells;
    std::vector<std::vector<std::string>> said;
    std::string look = "<w:tblPr/>";
    if (!old.empty()) {
        cells = table_cells(old[0]);
        Look marks;
        for (const std::string& l : table_lines(old[0], &marks))
            if (l.starts_with("%[text] ")) said.push_back(row_cells(l));
        if (said.size() > 1) said.erase(said.begin() + 1);  // (the dashes)
        look.clear();
        for (const Node& k : old[0].kids)
            if (!k.name.empty() && k.name != "tr") look += k.raw;
    }
    std::vector<std::vector<std::string>> rows;
    size_t width = 0;
    for (const std::string_view l : lines) {
        std::vector<std::string> row = row_cells(l);
        if (rows.size() == 1 && std::ranges::all_of(row, [](const std::string& c) { return !c.empty() && c.find_first_not_of("-:") == std::string::npos; })) continue;
        width = std::max(width, row.size());
        rows.push_back(std::move(row));
    }
    std::string out = "<w:tbl>" + look;
    for (size_t r = 0; r < rows.size(); ++r) {
        rows[r].resize(width);
        out += "<w:tr>";
        for (size_t c = 0; c < width; ++c) {
            const Node* like = cells.empty() ? nullptr : cells[std::min(r, cells.size() - 1)][std::min(c, cells[0].size() - 1)];
            if (r < cells.size() && c < cells[r].size() && r < said.size() && c < said[r].size() && said[r][c] == rows[r][c] && rows[r][c].find("](blit:") == std::string::npos) {
                out += like->raw;
                continue;
            }
            const Node *look_of = like ? kid(*like, "tcPr") : nullptr, *p = like ? kid(*like, "p") : nullptr, *props = p ? kid(*p, "pPr") : nullptr;
            out += "<w:tc>" + std::string(look_of ? look_of->raw : std::string_view{}) + "<w:p>" + std::string(props ? props->raw : "<w:pPr><w:pStyle w:val=\"text\"/><w:jc w:val=\"left\"/></w:pPr>") + inline_xml(rows[r][c], d.look) + "</w:p></w:tc>";
        }
        out += "</w:tr>";
    }
    return out + "</w:tbl>";
}

std::string code_xml(std::string_view text) {
    std::string out = "<w:r><w:t><![CDATA[";
    for (size_t at = 0;;) {  // (a CDATA cannot hold its own end)
        const size_t end = text.find("]]>", at);
        out += text.substr(at, end == std::string_view::npos ? end : end + 2 - at);
        if (end == std::string_view::npos) break;
        out += "]]><![CDATA[";
        at = end + 2;
    }
    return out + "]]></w:t></w:r>";
}

constexpr size_t kNone = ~size_t{0};

std::string_view rtrim(std::string_view s) { return str_trim_right(s, " \t\r"); }

// For each line now, the document's line it is (kNone: a new one): the
// longest common run of lines, white space at a line's end not a change.
std::vector<size_t> matched(const std::vector<Line>& was, const std::vector<std::string_view>& now) {
    std::vector<size_t> out(now.size(), kNone);
    auto same = [&](size_t a, size_t b) { return rtrim(was[a].shown) == rtrim(now[b]); };
    size_t a0 = 0, b0 = 0, a1 = was.size(), b1 = now.size();
    while (a0 < a1 && b0 < b1 && same(a0, b0)) out[b0++] = a0++;
    while (a0 < a1 && b0 < b1 && same(a1 - 1, b1 - 1)) out[--b1] = --a1;
    const size_t n = a1 - a0, m = b1 - b0;
    if (!n || !m) return out;
    if (n * m > 36'000'000) {  // (thousands of lines changed at once: each the next of its text)
        std::map<std::string_view, std::vector<size_t>> at;
        for (size_t i = a1; i-- > a0;) at[rtrim(was[i].shown)].push_back(i);
        size_t last = a0;
        for (size_t j = b0; j < b1; ++j) {
            const auto it = at.find(rtrim(now[j]));
            if (it == at.end()) continue;
            while (!it->second.empty() && it->second.back() < last) it->second.pop_back();
            if (it->second.empty()) continue;
            out[j] = it->second.back();
            last = out[j] + 1;
        }
        return out;
    }
    std::vector<u32> best((n + 1) * (m + 1), 0);
    auto cell = [&](size_t i, size_t j) -> u32& { return best[i * (m + 1) + j]; };
    for (size_t i = n; i-- > 0;)
        for (size_t j = m; j-- > 0;) cell(i, j) = same(a0 + i, b0 + j) ? cell(i + 1, j + 1) + 1 : std::max(cell(i + 1, j), cell(i, j + 1));
    for (size_t i = 0, j = 0; i < n && j < m;) {
        if (same(a0 + i, b0 + j)) out[b0 + j++] = a0 + i++;
        else if (cell(i + 1, j) >= cell(i, j + 1)) ++i;
        else ++j;
    }
    return out;
}

bool is_text(std::string_view l) { return l.starts_with("%[text]"); }
bool is_break(std::string_view l) { return l.starts_with("%%") && (l.size() == 2 || l[2] == ' '); }

constexpr std::string_view kEmptyDocument =
    "<?xml version=\"1.0\" encoding=\"UTF-8\"?>\n<w:document xmlns:w=\"http://schemas.openxmlformats.org/wordprocessingml/2006/main\"><w:body></w:body></w:document>";

}  // namespace

std::string mlx_edit_text(std::string_view document_xml) {
    Document d;
    if (!read_document(document_xml, &d)) return {};
    std::string out;
    for (const Line& l : d.lines) out += l.shown + "\n";
    return out;
}

std::string mlx_edit_xml(std::string_view document_xml, std::string_view text) {
    Document d;
    if (!read_document(document_xml, &d)) (void)read_document(kEmptyDocument, &d);
    const std::vector<std::string_view> now = str_lines(text);
    std::vector<size_t> from = matched(d.lines, now);
    if (now.size() == d.lines.size() && std::ranges::none_of(from, [](size_t f) { return f == kNone; })) return std::string(document_xml);
    // The tables: a line of the document's table is that table's only while all of its lines are there.
    const auto table_end = [&](size_t j) {
        if (!now[j].starts_with(kTableLine)) return j;
        size_t k = j + 1;
        while (k < now.size() && is_text(now[k]) && str_trim(now[k].substr(7), " \t").starts_with('|')) ++k;
        return k > j + 1 && k < now.size() && now[k].starts_with(kTableLine) ? k : j;
    };
    std::map<size_t, std::pair<size_t, const Para*>> tables;  // (from its first line: its last, and the document's it stands in place of)
    for (size_t j = 0; j < now.size(); ++j) {
        const size_t end = table_end(j);
        const auto table_of = [&](size_t k) { return from[k] != kNone && d.paras[d.lines[from[k]].para].kind == Para::kTable ? &d.paras[d.lines[from[k]].para] : nullptr; };
        const Para* was = nullptr;
        bool whole = end > j;
        for (size_t k = j; k <= end; ++k) {
            whole = whole && table_of(k) && from[k] == from[j] + (k - j);
            if (!was) was = table_of(k);
        }
        whole = whole && was->lines == end + 1 - j;
        for (size_t k = j; k <= end && !whole; ++k)
            if (table_of(k)) from[k] = kNone;
        if (end > j) tables[j] = {end, was};
        j = end;
    }
    std::string out = d.head;
    // The paragraph a changed text line stands in place of: the next of the
    // document's between the lines around it that are still there.
    size_t next_was = 0;
    const auto kind_of = [&](size_t j) { return from[j] != kNone ? d.paras[d.lines[from[j]].para].kind : is_break(now[j]) ? Para::kBreak : is_text(now[j]) ? Para::kText : Para::kCode; };
    for (size_t j = 0; j < now.size();) {
        const Para::Kind kind = kind_of(j);
        if (const auto t = tables.find(j); t != tables.end()) {
            const auto [end, was] = t->second;
            out += from[j] != kNone ? was->raw : table_xml(std::span(now).subspan(j + 1, end - j - 1), d, was);
            if (from[end] != kNone) next_was = from[end] + 1;
            j = end + 1;
            continue;
        }
        if (kind != Para::kCode) {
            if (from[j] != kNone) {
                out += d.paras[d.lines[from[j]].para].raw;
                next_was = from[j] + 1;
            } else if (kind == Para::kBreak) {
                out += "<w:p><w:pPr><w:sectPr/></w:pPr></w:p>";
                if (const std::string_view title = str_trim(now[j].substr(2), " \t"); !title.empty()) out += text_xml("%[text] ## " + std::string(title), d, nullptr);
            } else {
                size_t until = d.lines.size();
                for (size_t k = j + 1; k < now.size(); ++k)
                    if (from[k] != kNone) {
                        until = from[k];
                        break;
                    }
                while (next_was < until && d.paras[d.lines[next_was].para].kind != Para::kText) ++next_was;
                out += text_xml(now[j], d, next_was < until ? &d.paras[d.lines[next_was].para] : nullptr);
                if (next_was < until) ++next_was;
            }
            ++j;
            continue;
        }
        // Code: the lines from here that belong together, a new line with
        // those of the paragraph before it (else after it).
        size_t end = j, para = kNone;
        bool whole = true;
        for (; end < now.size() && kind_of(end) == Para::kCode && !tables.contains(end); ++end) {
            if (from[end] == kNone) {
                whole = false;
                continue;
            }
            const size_t p = d.lines[from[end]].para;
            if (para != kNone && p != para) break;
            if (para == kNone) para = p;
        }
        if (para != kNone && whole && end - j == d.paras[para].lines) {
            out += d.paras[para].raw;
        } else {
            std::string props = para != kNone ? d.paras[para].props : "<w:pPr><w:pStyle w:val=\"code\"/></w:pPr>";
            out += "<w:p>" + props;
            std::string plain;
            bool any = false;
            for (size_t k = j; k < end; ++k) {
                if (k > j) plain += '\n';
                if (from[k] == kNone) {
                    plain += now[k];
                    continue;
                }
                for (const Piece& p : d.lines[from[k]].pieces) {
                    if (p.raw.empty()) {
                        plain += p.text;
                        continue;
                    }
                    if (!plain.empty()) out += code_xml(plain), plain.clear();
                    out += p.raw;
                    any = true;
                }
            }
            if (!plain.empty() || !any) out += code_xml(plain);
            out += "</w:p>";
        }
        for (size_t k = j; k < end; ++k)
            if (from[k] != kNone) next_was = from[k] + 1;
        j = end;
    }
    return out + d.tail;
}

// ---------------------------------------------------------------- the package

namespace {

constexpr std::string_view kDocumentPart = "matlab/document.xml", kOutputPart = "matlab/output.xml";

bool parts_of(std::string bytes, std::vector<std::pair<std::string, std::string>>* out, std::string* why) {
    Archive a;
    if (!archive_read(std::move(bytes), "live.zip", &a, why)) return *why = "not a live script (" + *why + ")", false;
    bool found = false;
    for (const ArchiveEntry& e : a.entries) {
        if (e.dir) continue;
        std::string part;
        if (!archive_take(a, e, &part, why)) return false;
        found = found || e.path == kDocumentPart;
        out->emplace_back(e.path, std::move(part));
    }
    if (!found) *why = "not a live script (no matlab/document.xml in it)";
    return found;
}

// The code of a document, for whether its saved outputs are still of it.
std::string code_of(std::string_view xml) {
    std::string out;
    Document d;
    if (read_document(xml, &d))
        for (const Line& l : d.lines)
            if (d.paras[l.para].kind == Para::kCode) out += l.shown + "\n";
    return out;
}

// The elements `name` that say `what` taken out (a relationship to a part, or its type).
void without(std::string* xml, std::string_view name, std::string_view what) {
    for (size_t at = 0; (at = xml->find(name, at)) != std::string::npos;) {
        const size_t end = tag_end(*xml, at);
        if (end == std::string::npos) return;
        if ((*xml)[end - 2] == '/' && std::string_view(*xml).substr(at, end - at).find(what) != std::string_view::npos) xml->erase(at, end - at);
        else at = end;
    }
}

// A live script's package with nothing in it, as MATLAB lays one out.
std::vector<std::pair<std::string, std::string>> new_parts() {
    const std::string top = "<?xml version=\"1.0\" encoding=\"UTF-8\" standalone=\"yes\"?>\n";
    return {
        {"[Content_Types].xml", top + "<Types xmlns=\"http://schemas.openxmlformats.org/package/2006/content-types\">"
                                      "<Default Extension=\"rels\" ContentType=\"application/vnd.openxmlformats-package.relationships+xml\"/>"
                                      "<Default Extension=\"xml\" ContentType=\"application/vnd.mathworks.matlab.code.document+xml\"/>"
                                      "<Override PartName=\"/metadata/coreProperties.xml\" ContentType=\"application/vnd.openxmlformats-package.core-properties+xml\"/>"
                                      "<Override PartName=\"/metadata/mwcoreProperties.xml\" ContentType=\"application/vnd.mathworks.package.coreProperties+xml\"/></Types>"},
        {"_rels/.rels", top + "<Relationships xmlns=\"http://schemas.openxmlformats.org/package/2006/relationships\">"
                              "<Relationship Id=\"rId1\" Type=\"http://schemas.mathworks.com/matlab/code/2013/relationships/document\" Target=\"matlab/document.xml\"/>"
                              "<Relationship Id=\"rId2\" Type=\"http://schemas.openxmlformats.org/package/2006/relationships/metadata/core-properties\" Target=\"metadata/coreProperties.xml\"/>"
                              "<Relationship Id=\"rId3\" Type=\"http://schemas.mathworks.com/package/2012/relationships/coreProperties\" Target=\"metadata/mwcoreProperties.xml\"/></Relationships>"},
        {std::string(kDocumentPart), std::string(kEmptyDocument)},
        {"metadata/coreProperties.xml", top + "<cp:coreProperties xmlns:cp=\"http://schemas.openxmlformats.org/package/2006/metadata/core-properties\"/>"},
        {"metadata/mwcoreProperties.xml", top + "<mwcoreProperties xmlns=\"http://schemas.mathworks.com/package/2012/coreProperties\">"
                                                "<contentType>application/vnd.mathworks.matlab.code</contentType><contentTypeFriendlyName>MATLAB Code</contentTypeFriendlyName></mwcoreProperties>"},
    };
}

}  // namespace

bool mlx_edit_open(std::string bytes, std::string* text, std::string* why) {
    std::vector<std::pair<std::string, std::string>> parts;
    if (!parts_of(std::move(bytes), &parts, why)) return false;
    for (const auto& [name, part] : parts)
        if (name == kDocumentPart) {
            Document d;
            if (!read_document(part, &d)) return *why = "its document could not be read", false;
            *text = mlx_edit_text(part);
        }
    return true;
}

bool mlx_edit_save(const std::string& was, std::string_view text, std::string* out, std::string* why) {
    std::vector<std::pair<std::string, std::string>> parts;
    if (was.empty()) parts = new_parts();
    else if (!parts_of(was, &parts, why)) return false;
    bool stale = false;
    for (auto& [name, part] : parts)
        if (name == kDocumentPart) {
            std::string now = mlx_edit_xml(part, text);
            if (now == part && !was.empty()) return *out = was, true;  // (nothing changed: the file as it was)
            stale = code_of(now) != code_of(part);
            part = std::move(now);
        }
    if (stale) {
        std::erase_if(parts, [](const auto& p) { return p.first == kOutputPart; });
        for (auto& [name, part] : parts) {
            if (name.ends_with(".rels")) without(&part, "<Relationship ", "output.xml\"");
            if (name == "[Content_Types].xml") without(&part, "<Override ", "/matlab/output.xml\"");
        }
    }
    *out = archive_zip(parts, why);
    return !out->empty();
}

// ---------------------------------------------------------------- scripts

std::string mlx_text_of_script(std::string_view script) {
    std::string out;
    const bool live = script.find("%[text]") != std::string_view::npos || script.find("%[appendix]") != std::string_view::npos;
    if (live) {
        for (std::string_view l : str_lines(script)) {
            if (l.starts_with("%[appendix]")) break;
            // (Marks for an output or a control on a line of code: of the appendix, which is not kept.)
            if (!is_text(l))
                for (const std::string_view mark : {"%[output:", "%[control:"})
                    if (const size_t at = l.find(mark); at != std::string_view::npos) l = rtrim(l.substr(0, at));
            out += std::string(l) + "\n";
        }
        while (out.ends_with("\n\n")) out.pop_back();
        return out;
    }
    bool texts = true;  // (the comments at its top, or right under a %% line, are text)
    for (const std::string_view l : str_lines(script)) {
        if (is_break(l)) {
            const std::string_view title = str_trim(l.substr(2), " \t");
            if (!out.empty()) out += "%%\n";
            if (!title.empty()) out += "%[text] " + std::string(out.empty() ? "# " : "## ") + md_escaped(title) + "\n";
            texts = true;
        } else if (texts && l.starts_with('%') && !l.starts_with("%{") && !l.starts_with("%#")) {
            const std::string_view said = str_trim(l.substr(1), " \t");
            if (!said.empty()) out += "%[text] " + md_escaped(said) + "\n";
        } else {
            texts = false;
            out += std::string(l) + "\n";
        }
    }
    return out;
}

std::string mlx_live_of_text(std::string_view text) {
    std::string out;
    const std::vector<std::string_view> lines = str_lines(text);
    auto item = [](std::string_view l) {
        if (!is_text(l)) return false;
        l = str_trim(l.substr(7), " ");
        size_t n = 0;
        while (n < l.size() && l[n] >= '0' && l[n] <= '9') ++n;
        return l.starts_with("- ") || (n && l.substr(n).starts_with(". "));
    };
    for (size_t i = 0; i < lines.size(); ++i) {
        std::string l(lines[i]);
        if (is_text(l)) {
            for (size_t at = 0; (at = l.find("![", at)) != std::string::npos;) {
                const size_t to = l.find("](blit:", at), end = to == std::string::npos ? to : l.find(')', to);
                if (end == std::string::npos) break;
                l.erase(at, end + 1 - at);
            }
            for (size_t at = 0; (at = l.find("$$", at)) != std::string::npos;) l.erase(at, 1);  // (its text has one kind of equation)
            if (str_trim(std::string_view(l).substr(7), " ").empty()) continue;
            if (item(l) && (i + 1 >= lines.size() || !item(lines[i + 1])) && !l.ends_with(" \\")) l += " \\";
        }
        out += l + "\n";
    }
    return out + "\n%[appendix]{\"version\":\"1.0\"}\n%---\n%[metadata:view]\n%   data: {\"layout\":\"inline\"}\n%---\n";
}

}  // namespace blit
