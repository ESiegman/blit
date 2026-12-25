#include "exportprofile.hpp"

#include <algorithm>
#include <cctype>
#include <cstdlib>

#include "celloutput.hpp"
#include "diagramlang.hpp"
#include "frontput.hpp"
#include "json.hpp"
#include "markdown.hpp"
#include "mdparse.hpp"
#include "noteoutput.hpp"
#include "strutil.hpp"
#include "yaml.hpp"

namespace blit {

namespace {

constexpr size_t kNone = std::string_view::npos;
constexpr size_t kMostProfiles = 200;

std::vector<std::string_view> split_lines(std::string_view text) {
    std::vector<std::string_view> out;
    for (size_t at = 0; at < text.size();) {
        const size_t nl = text.find('\n', at), end = nl == kNone ? text.size() : nl + 1;
        out.push_back(text.substr(at, end - at));
        at = end;
    }
    return out;
}

size_t indent_of(std::string_view l) {
    size_t n = 0;
    while (n < l.size() && (l[n] == ' ' || l[n] == '\t')) ++n;
    return n;
}

// The front matter's lines of the key `export`: [from, to) of `lines`.
bool export_block(const std::vector<std::string_view>& lines, size_t* from, size_t* to) {
    for (size_t i = 0; i < lines.size(); ++i) {
        const std::string_view l = lines[i];
        const size_t colon = l.find(':');
        if (indent_of(l) || colon == kNone || str_lower(str_trim(l.substr(0, colon))) != "export") continue;
        *from = i;
        size_t end = i + 1;
        for (size_t k = i + 1; k < lines.size(); ++k) {
            if (str_trim(lines[k]).empty()) continue;
            if (!indent_of(lines[k])) break;
            end = k + 1;
        }
        *to = end;
        return true;
    }
    return false;
}

bool ends_as(std::string_view path, std::string_view format) { return str_lower(path).ends_with("." + std::string(format)); }

std::string profile_lines(const ExportProfile& p, const std::string& in, const std::string& step) {
    std::string out = in + front_value(p.name) + ":\n";
    const auto put = [&](const char* key, const std::string& v) {
        if (!v.empty()) out += in + step + key + ": " + front_value(v) + "\n";
    };
    put("format", p.format);
    if (!p.leave_out.empty()) {
        out += in + step + "leave out: [";
        for (size_t k = 0; k < p.leave_out.size(); ++k) out += (k ? ", " : "") + front_value(p.leave_out[k]);
        out += "]\n";
    }
    put("template", p.from), put("to", p.to), put("paper", p.paper);
    return out;
}

// The key a line has, quotes taken off ("" none).
std::string line_key(std::string_view l) {
    l = str_trim(l);
    if (l.empty() || l[0] == '#') return {};
    if (l[0] == '"' || l[0] == '\'') {
        const size_t end = l.find(l[0], 1);
        return end == kNone ? std::string() : std::string(l.substr(1, end - 1));
    }
    const size_t colon = l.find(':');
    return colon == kNone ? std::string() : std::string(str_trim(l.substr(0, colon)));
}

}  // namespace

// ---------------------------------------------------------------- the profiles

std::vector<ExportProfile> export_profiles(std::string_view text, std::vector<std::string>* wrong) {
    std::vector<ExportProfile> out;
    size_t body = 0, from = 0, to = 0;
    const std::vector<std::string_view> lines = split_lines(front_lines(text, &body));
    if (!export_block(lines, &from, &to)) return out;
    std::string block, js, why;
    for (size_t i = from; i < to; ++i) block += lines[i];
    json::Doc doc;
    if (!yaml_json(block, &js, &why) || !doc.parse(js)) return wrong->push_back("the export profiles in the front matter cannot be read: " + why), out;
    json::Value all;
    for (const json::Value v : doc.root())
        if (str_lower(v.key()) == "export") all = v;
    if (!all) return out;
    if (!all.is_object()) return wrong->push_back("\"export\" in the front matter is to have a name for each profile, and its settings under that"), out;
    for (const json::Value v : all) {
        ExportProfile p;
        p.name = v.key();
        const std::string of = "the export profile \"" + p.name + "\": ";
        if (out.size() >= kMostProfiles) {
            wrong->push_back("more than " + std::to_string(kMostProfiles) + " export profiles: the first are read");
            break;
        }
        if (v && !v.is_object()) {
            wrong->push_back(of + "its settings go on lines of their own under its name");
            continue;
        }
        bool good = true;
        for (const json::Value s : v) {
            const std::string key = str_lower(s.key());
            if (key == "leave out" || key == "leave_out" || key == "leave-out") {
                if (s.is_string()) p.leave_out.emplace_back(s.str());
                for (const json::Value one : s)
                    if (one.is_string()) p.leave_out.emplace_back(one.str());
                continue;
            }
            const std::string said(s.is_number() ? s.number_text() : s.str());
            if (key == "format") {
                p.format = str_lower(said);
                if (p.format != "pdf" && p.format != "html") wrong->push_back(of + "the format \"" + said + "\" is not pdf or html"), good = false;
            } else if (key == "template") {
                p.from = said;
            } else if (key == "to") {
                p.to = said;
            } else if (key == "paper") {
                p.paper = str_lower(said);
            } else {
                wrong->push_back(of + "\"" + std::string(s.key()) + "\" is not one of its settings (format, leave out, template, to, paper)");
            }
        }
        if (good && !p.to.empty() && !ends_as(p.to, p.format)) wrong->push_back(of + "\"" + p.to + "\" is to end in ." + p.format), good = false;
        if (good) out.push_back(std::move(p));
    }
    return out;
}

std::string export_profile_put(std::string_view text, const ExportProfile& p) {
    size_t body = 0, from = 0, to = 0;
    const std::vector<std::string_view> lines = split_lines(front_lines(text, &body));
    std::string in = "  ", out;
    if (!export_block(lines, &from, &to) || to == from + 1) return front_put(text, "export", "export:\n" + profile_lines(p, in, "  "));
    size_t first = from + 1;
    while (first < to && (str_trim(lines[first]).empty() || str_trim(lines[first]).starts_with('#'))) ++first;
    if (first == to) return front_put(text, "export", "export:\n" + profile_lines(p, in, "  "));
    in = lines[first].substr(0, indent_of(lines[first]));
    out = lines[from];
    bool put = false, inside = false;
    for (size_t i = from + 1; i < to; ++i) {
        const std::string_view l = lines[i];
        if (indent_of(l) <= in.size() && !str_trim(l).empty()) {
            inside = str_lower(line_key(l)) == str_lower(p.name);
            if (inside && !put) out += profile_lines(p, in, "  "), put = true;
        }
        if (!inside) out += l;
    }
    if (!put) {
        if (!out.ends_with('\n')) out += '\n';
        out += profile_lines(p, in, "  ");
    }
    return front_put(text, "export", out);
}

std::string export_name_wrong(std::string_view name) {
    if (str_trim(name).empty()) return "it has no letters";
    if (name.size() > 60) return "it is too long";
    for (const char c : name)
        if (static_cast<u8>(c) < 0x20 || std::string_view("/\\:*?\"<>|#[]{},'").contains(c)) return std::string("it goes into a file's name, which cannot have ") + (static_cast<u8>(c) < 0x20 ? "that" : std::string(1, c));
    return name[0] == '.' || name[0] == '-' ? "it starts with " + std::string(1, name[0]) : std::string();
}

std::string export_file(std::string_view path, const ExportProfile& p) {
    const size_t slash = path.rfind('/');
    const std::string folder(slash == kNone ? std::string_view() : path.substr(0, slash + 1));
    if (!p.to.empty()) return p.to[0] == '/' ? p.to : folder + p.to;
    std::string name(path.substr(folder.size()));
    if (const size_t dot = name.rfind('.'); dot != std::string::npos && dot > 0) name.resize(dot);
    std::string as = p.name;
    for (char& c : as)
        if (c == '/' || c == '\\' || c == ':' || static_cast<u8>(c) < 0x20) c = '-';
    return folder + name + "-" + as + "." + p.format;
}

// ---------------------------------------------------------------- parts left out

const std::vector<ExportPart>& export_parts() {
    static const std::vector<ExportPart> kParts = {
        {"code", "code blocks"},
        {"outputs", "what the cells gave"},
        {"pictures", "pictures"},
        {"diagrams", "diagrams"},
        {"tables", "tables"},
        {"tasks", "tasks, with what is under each"},
        {"callouts", "callouts of any kind"},
        {"title", "the title block, from the front matter"},
    };
    return kParts;
}

namespace {

struct Line {
    std::string_view raw, text;  // (text: without the quote marks before it, and its line end)
    size_t depth = 0;            // how many of those
    size_t indent = 0;           // spaces before the text
    bool front = false, fenced = false, blank = false;
    bool drop = false, item = false;  // (item: of a list, whose others stay together)
};

std::vector<Line> lines_read(std::string_view text) {
    size_t body = 0;
    front_lines(text, &body);
    std::vector<Line> out;
    size_t at = 0;
    for (const std::string_view raw : split_lines(text)) {
        Line l;
        l.raw = raw, l.front = at < body;
        at += raw.size();
        std::string_view t = raw;
        while (!t.empty() && (t.back() == '\n' || t.back() == '\r')) t.remove_suffix(1);
        for (size_t in; (in = indent_of(t)) < t.size() && t[in] == '>';) {
            t.remove_prefix(in + 1), ++l.depth;
            if (t.starts_with(' ')) t.remove_prefix(1);
        }
        l.text = t, l.indent = indent_of(t), l.blank = l.indent == t.size();
        out.push_back(l);
    }
    return out;
}

// A list item's mark: how many bytes, with the space after it (0: none).
size_t item_mark(std::string_view t) {
    size_t n = 0;
    if (!t.empty() && (t[0] == '-' || t[0] == '*' || t[0] == '+')) n = 1;
    else {
        while (n < t.size() && n < 9 && std::isdigit(static_cast<unsigned char>(t[n]))) ++n;
        if (!n || n == t.size() || (t[n] != '.' && t[n] != ')')) return 0;
        ++n;
    }
    if (n == t.size()) return n;
    if (t[n] != ' ' && t[n] != '\t') return 0;
    while (n < t.size() && (t[n] == ' ' || t[n] == '\t')) ++n;
    return n;
}

int heading_level(const Line& l) {
    const std::string_view t = l.text.substr(l.indent);
    size_t n = 0;
    while (n < t.size() && t[n] == '#') ++n;
    return l.indent < 4 && n >= 1 && n <= 6 && (n == t.size() || t[n] == ' ' || t[n] == '\t') ? static_cast<int>(n) : 0;
}
std::string heading_text(const Line& l) {
    std::string_view t = str_trim(l.text.substr(l.indent + static_cast<size_t>(heading_level(l))));
    while (t.ends_with('#')) t.remove_suffix(1);
    return str_lower(str_trim(t));
}

bool tag_char(char c) { return std::isalnum(static_cast<unsigned char>(c)) || c == '_' || c == '-' || c == '/' || static_cast<u8>(c) >= 0x80; }
// (A tag under it, #private/salary, is it too, as notes have it.)
bool has_tag(std::string_view text, std::string_view tag) {
    const std::string t = str_lower(text), want = "#" + str_lower(tag);
    for (size_t at = 0; (at = t.find(want, at)) != std::string::npos; at += want.size()) {
        const size_t end = at + want.size();
        if ((at == 0 || t[at - 1] == ' ' || t[at - 1] == '\t' || t[at - 1] == '(') && (end == t.size() || t[end] == '/' || !tag_char(t[end]))) return true;
    }
    return false;
}

// Whether what a link embeds is a picture, by its file's name; *said: one a cell gave.
bool picture_name(std::string_view target, bool* said) {
    target = target.substr(0, target.find_first_of("?#|"));
    const std::string_view file = target.substr(target.rfind('/') + 1);
    *said = note_said_picture(file);
    const std::string name = str_lower(file);
    for (const char* e : {".png", ".jpg", ".jpeg", ".gif", ".webp", ".svg", ".bmp", ".tif", ".tiff", ".avif", ".heic", ".pdf"})
        if (name.ends_with(e)) return true;
    return false;
}

// A line without its pictures (`cells`: only those a cell gave); false: it has none.
bool without_pictures(std::string_view l, bool cells, bool others, std::string* out) {
    out->clear();
    bool any = false;
    for (size_t i = 0; i < l.size();) {
        if (l[i] == '`') {  // (code says it, and shows none)
            size_t n = 0;
            while (i + n < l.size() && l[i + n] == '`') ++n;
            const size_t end = l.find(std::string(n, '`'), i + n);
            const size_t to = end == kNone ? i + n : end + n;
            *out += l.substr(i, to - i);
            i = to;
            continue;
        }
        size_t end = kNone;
        std::string_view target;
        bool sure = false;
        if (l.substr(i).starts_with("![[")) {
            if ((end = l.find("]]", i)) != kNone) target = l.substr(i + 3, end - i - 3), end += 2;
        } else if (l.substr(i).starts_with("![")) {
            int deep = 0;
            size_t k = i + 1;
            for (; k < l.size(); ++k) {
                if (l[k] == '\\') ++k;
                else if (l[k] == '[') ++deep;
                else if (l[k] == ']' && --deep == 0) break;
            }
            if (k + 1 < l.size() && l[k + 1] == '(') {
                int in = 0;
                size_t c = k + 1;
                for (; c < l.size(); ++c) {
                    if (l[c] == '\\') ++c;
                    else if (l[c] == '(') ++in;
                    else if (l[c] == ')' && --in == 0) break;
                }
                if (c < l.size()) {
                    end = c + 1, target = str_trim(l.substr(k + 2, c - k - 2)), sure = true;
                    if (target.starts_with('<')) target = target.substr(1, target.find('>') - 1);
                    else target = target.substr(0, target.find(' '));
                }
            }
        } else if (str_lower(l.substr(i, 5)) == "<img ") {
            if ((end = l.find('>', i)) != kNone) ++end, sure = true;
        }
        bool said = false;
        const bool picture = end != kNone && (picture_name(target, &said) || sure);
        if (picture && (said ? cells : others)) {
            any = true, i = end;
            continue;
        }
        const size_t to = picture ? end : i + 1;
        *out += l.substr(i, to - i);
        i = to;
    }
    return any;
}

}  // namespace

std::string export_leave_out(std::string_view text, const std::vector<std::string>& parts, std::vector<std::string>* missing) {
    bool code = false, outputs = false, pictures = false, diagrams = false, tables = false, tasks = false, callouts = false;
    std::vector<std::string> headings, tags, kinds;
    for (const std::string& said : parts) {
        const std::string p = str_lower(str_trim(said));
        if (p == "code") code = true;
        else if (p == "outputs") outputs = true;
        else if (p == "pictures") pictures = true;
        else if (p == "diagrams") diagrams = true;
        else if (p == "tables") tables = true;
        else if (p == "tasks") tasks = true;
        else if (p == "callouts") callouts = true;
        else if (p == "title") continue;  // (what makes the page leaves it out)
        else if (p.starts_with("[!") && p.ends_with(']') && p.size() > 3) kinds.push_back(p.substr(2, p.size() - 3));
        else if (const size_t n = p.find_first_not_of('#'); n != std::string::npos && n > 0 && p[n] == ' ') headings.emplace_back(str_trim(p.substr(n)));
        else if (n == 1) tags.push_back(p.substr(1));
        else if (missing) missing->push_back("\"" + said + "\" is not a part that can be left out");
    }
    std::vector<Line> lines = lines_read(text);
    // The code first: nothing in it is a heading, a table or a task.
    bool in_list = false;
    for (size_t i = 0; i < lines.size(); ++i) {
        Line& l = lines[i];
        if (l.front) continue;
        std::string_view t = l.text.substr(l.indent);
        if (item_mark(t)) in_list = true;
        else if (!l.blank && l.indent == 0 && i && lines[i - 1].blank) in_list = false;
        for (size_t n; (n = item_mark(t)) > 0 && n < t.size();) t.remove_prefix(n);
        const char mark = t.empty() ? '\0' : t[0];
        size_t n = 0;
        while (n < t.size() && t[n] == mark) ++n;
        if ((mark != '`' && mark != '~') || n < 3 || (mark == '`' && t.substr(n).contains('`'))) {
            // (Code by its indentation: not in a list, where that is the item's.)
            if (code && l.indent >= 4 && !l.blank && !in_list && (i == 0 || lines[i - 1].blank || lines[i - 1].fenced)) l.fenced = l.drop = true;
            continue;
        }
        const std::string info(str_trim(t.substr(n))), word = str_lower(info.substr(0, info.find_first_of(" {")));
        size_t end = i + 1;
        for (; end < lines.size() && lines[end].depth >= l.depth; ++end) {
            const std::string_view c = str_trim(lines[end].text);
            if (c.size() >= n && c.find_first_not_of(mark) == kNone) break;
        }
        const bool closed = end < lines.size() && lines[end].depth >= l.depth;
        if (closed) ++end;
        CellOutput of;
        const bool drop = cell_output(info, &of) ? outputs : diagram_fence(word) ? diagrams : code;
        for (size_t k = i; k < end; ++k) lines[k].fenced = true, lines[k].drop = drop;
        i = end - 1;
    }
    // Sections, by their heading or a tag in it.
    std::vector<bool> found(headings.size());
    for (size_t i = 0; i < lines.size(); ++i) {
        const Line& l = lines[i];
        const int level = l.front || l.fenced ? 0 : heading_level(l);
        if (!level) continue;
        const std::string name = heading_text(l);
        bool drop = false;
        for (size_t k = 0; k < headings.size(); ++k)
            if (headings[k] == name) drop = found[k] = true;
        for (const std::string& t : tags) drop = drop || has_tag(l.text, t);
        if (!drop) continue;
        size_t end = i + 1;
        for (; end < lines.size() && lines[end].depth >= l.depth; ++end)
            if (const int other = lines[end].fenced || lines[end].depth != l.depth ? 0 : heading_level(lines[end]); other && other <= level) break;
        for (size_t k = i; k < end; ++k) lines[k].drop = true;
        i = end - 1;
    }
    if (missing)
        for (size_t k = 0; k < headings.size(); ++k)
            if (!found[k]) missing->push_back("there is no heading \"" + headings[k] + "\" to leave out");
    // The rest, line by line.
    std::string out, now;
    const auto item_end = [&](size_t i, size_t from) {  // (an item's lines: those further in, and the blank ones between them)
        size_t end = i + 1;
        for (size_t k = i + 1; k < lines.size() && lines[k].depth == lines[i].depth; ++k) {
            if (lines[k].blank) continue;
            if (lines[k].indent <= from && (lines[k - 1].blank || item_mark(lines[k].text.substr(lines[k].indent)) || heading_level(lines[k]) || lines[k].fenced)) break;
            end = k + 1;
        }
        return end;
    };
    for (size_t i = 0; i < lines.size(); ++i) {
        Line& l = lines[i];
        if (l.front || l.fenced || l.drop || l.blank) continue;
        const std::string_view t = l.text.substr(l.indent);
        size_t end = i;
        if (l.depth && t.starts_with("[!") && (i == 0 || lines[i - 1].depth < l.depth || lines[i - 1].blank)) {
            const std::string kind = str_lower(t.substr(2, t.find(']') == kNone ? 0 : t.find(']') - 2));
            if (kind != "embed" && (callouts || std::ranges::find(kinds, kind) != kinds.end()))
                for (end = i + 1; end < lines.size() && lines[end].depth >= l.depth;) ++end;
        }
        if (end == i && tables && i + 1 < lines.size() && lines[i + 1].depth == l.depth && md_table_head(l.text, lines[i + 1].text)) {
            for (end = i + 2; end < lines.size() && lines[end].depth == l.depth && !lines[end].blank && md_table_row(lines[end].text);) ++end;
        }
        const size_t mark = item_mark(t);
        if (end == i && mark && tasks && mark + 2 < t.size() && t[mark] == '[' && t[mark + 2] == ']' && (mark + 3 == t.size() || t[mark + 3] == ' ')) end = item_end(i, l.indent);
        if (end == i && !tags.empty() && !heading_level(l)) {
            if (mark) {
                if (std::ranges::any_of(tags, [&](const std::string& g) { return has_tag(t, g); })) end = item_end(i, l.indent);
            } else if (i == 0 || lines[i - 1].blank || lines[i - 1].depth != l.depth || lines[i - 1].fenced || lines[i - 1].front || heading_level(lines[i - 1])) {
                size_t k = i;
                bool tagged = false;
                for (; k < lines.size() && !lines[k].blank && !lines[k].fenced && lines[k].depth == l.depth && (k == i || (!heading_level(lines[k]) && !item_mark(lines[k].text.substr(lines[k].indent)))); ++k)
                    tagged = tagged || std::ranges::any_of(tags, [&](const std::string& g) { return has_tag(lines[k].text, g); });
                if (tagged) end = k;
            }
        }
        for (size_t k = i; k < end; ++k) lines[k].drop = true, lines[k].item = mark > 0;
        if (end > i) i = end - 1;
    }
    // (A drop between two paragraphs leaves the blank lines round it: harmless.)
    for (const Line& l : lines) {
        if (l.drop) {
            if (!l.item && l.raw.ends_with('\n') && !out.empty() && !out.ends_with("\n\n")) out += '\n';  // (what was on both sides of it stays apart)
            continue;
        }
        if ((pictures || outputs) && !l.front && !l.fenced && without_pictures(l.raw, outputs || pictures, pictures, &now)) {
            if (!str_trim(now).empty() && str_trim(now).find_first_not_of("> ") != kNone) out += now;
            else out += "\n";
            continue;
        }
        out += l.raw;
    }
    return out;
}

// ---------------------------------------------------------------- a template

std::string export_fill(std::string_view text, const std::map<std::string, std::string, std::less<>>& values, std::vector<std::string>* unknown) {
    std::string out;
    size_t at = 0;
    for (size_t open; (open = text.find("{{", at)) != kNone;) {
        const size_t close = text.find("}}", open + 2);
        if (close == kNone) break;
        const std::string name = str_lower(str_trim(text.substr(open + 2, close - open - 2)));
        out += text.substr(at, open - at);
        if (const auto it = values.find(name); it != values.end()) {
            out += it->second;
        } else {
            out += text.substr(open, close + 2 - open);
            if (unknown && std::ranges::find(*unknown, name) == unknown->end()) unknown->push_back(name);
        }
        at = close + 2;
    }
    return out + std::string(text.substr(at));
}

namespace {

struct Heading {
    int level = 0;
    std::string title, name;
};
void headings_in(const std::vector<MdBlock>& blocks, const MdRefs& refs, MdSlugs& names, std::vector<Heading>& out) {
    for (const MdBlock& b : blocks) {
        if (b.kind == MdBlock::kNote) continue;
        if (b.kind == MdBlock::kHeading) {
            std::vector<MdSpan> spans;
            md_inline(md_joined(b.text), {}, refs, spans);
            Heading h;
            h.level = b.level;
            for (const MdSpan& s : spans) h.title += s.brk ? " " : s.text;
            h.name = names.of(h.title);
            if (!h.title.empty()) out.push_back(std::move(h));
        }
        headings_in(b.kids, refs, names, out);
    }
}
std::vector<Heading> headings_of(std::string_view text) {
    MdRefs refs;
    refs.scripts_apart = true;
    MdSlugs names;
    std::vector<Heading> out;
    headings_in(md_blocks(text, refs), refs, names, out);
    return out;
}

// Text that Markdown is to show as it is.
std::string escaped(std::string_view s) {
    std::string out;
    for (const char c : s) {
        if (std::string_view("\\`*_[]<>$|~=#&!@^").contains(c)) out += '\\';
        out += c;
    }
    return out;
}

}  // namespace

std::vector<std::string> export_headings(std::string_view text) {
    std::vector<std::string> out;
    const std::string rest = export_leave_out(text, {"code", "outputs", "diagrams"});  // (a comment in a shell's code is none)
    for (const Line& l : lines_read(rest)) {
        const int level = l.front || l.depth ? 0 : heading_level(l);
        std::string_view name = str_trim(l.text.substr(l.indent + static_cast<size_t>(level)));
        while (level && name.ends_with('#')) name.remove_suffix(1);
        if (std::string one = "# " + std::string(str_trim(name)); level && one.size() > 2 && std::ranges::find(out, one) == out.end()) out.push_back(std::move(one));
    }
    return out;
}

std::string export_first_heading(std::string_view text) {
    for (const Heading& h : headings_of(text))
        if (h.level == 1) return h.title;
    return {};
}

std::string export_in_template(std::string_view text, std::string_view from, std::map<std::string, std::string, std::less<>> values, std::vector<std::string>* unknown) {
    size_t body = 0, own = 0;
    front_lines(text, &body), front_lines(from, &own);
    std::string shape(from.substr(own));
    while (shape.starts_with('\n')) shape.erase(0, 1);
    const auto has = [&](const char* name, size_t* at) {  // (as export_fill finds one)
        for (size_t open = 0; (open = shape.find("{{", open)) != std::string::npos; open += 2)
            if (const size_t close = shape.find("}}", open); close != std::string::npos && str_lower(str_trim(std::string_view(shape).substr(open + 2, close - open - 2))) == name) return *at = open, true;
        return false;
    };
    size_t at = 0;
    if (!has("body", &at)) shape += (shape.ends_with('\n') ? "\n" : "\n\n") + std::string("{{body}}\n");
    values["body"] = text.substr(body);
    if (has("contents", &at)) {
        values["contents"] = "";
        const std::string head = export_fill(std::string_view(shape).substr(0, at), values);
        const size_t before = headings_of(head).size();
        const std::vector<Heading> all = headings_of(export_fill(shape, values));
        int least = 6;
        for (size_t k = before; k < all.size(); ++k) least = std::min(least, all[k].level);
        std::string list;
        for (size_t k = before; k < all.size(); ++k)
            if (all[k].level < least + 3) list += std::string(static_cast<size_t>(all[k].level - least) * 4, ' ') + "- [" + escaped(all[k].title) + "](#" + all[k].name + ")\n";
        values["contents"] = list;
    }
    return std::string(text.substr(0, body)) + (body ? "\n" : "") + export_fill(shape, values, unknown);
}

bool export_length(std::string_view text, float* points) {
    text = str_trim(text);
    if (text.empty() || !std::isdigit(static_cast<unsigned char>(text[0]))) return false;
    const std::string number(text);
    char* end = nullptr;
    float v = std::strtof(number.c_str(), &end);
    const std::string unit = str_lower(str_trim(end));
    if (unit == "cm") v *= 72 / 2.54f;
    else if (unit == "mm") v *= 72 / 25.4f;
    else if (unit == "in") v *= 72;
    else if (!unit.empty() && unit != "pt") return false;
    if (!(v <= 250)) return false;
    *points = v;
    return true;
}

}  // namespace blit
