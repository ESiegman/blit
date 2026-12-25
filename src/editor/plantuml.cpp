// PlantUML read (plantuml.hpp says which file reads what): the diagrams of
// a source, their preprocessor lines and what is said of a whole diagram,
// what kind each is, and what the kinds' readers share: text, colours and
// arrows.
#include "plantuml.hpp"

#include <algorithm>
#include <cctype>

#include "strutil.hpp"

namespace blit {

// ---------------------------------------------------------------- shared

std::string puml_text(std::string_view s) {
    std::string out;
    int mono = 0;
    for (size_t i = 0; i < s.size(); ++i) {
        const std::string_view r = s.substr(i);
        if (s[i] == '~' && i + 1 < s.size() && std::string_view("*/_-\"<~").find(s[i + 1]) != std::string_view::npos) {  // (~: the next as it is)
            out += s[++i];
            continue;
        }
        if (r.starts_with("**") && (out.ends_with('\x02') || s.find("**", i + 2) != std::string_view::npos || std::ranges::count(out, '\x02') % 2)) {
            out += '\x02', ++i;
            continue;
        }
        if (r.starts_with("//") && (i == 0 || s[i - 1] != ':') && (std::ranges::count(out, '\x03') % 2 || s.find("//", i + 2) != std::string_view::npos)) {
            out += '\x03', ++i;
            continue;
        }
        if (r.starts_with("\"\"") && (mono % 2 || s.find("\"\"", i + 2) != std::string_view::npos)) {
            ++mono, ++i;
            continue;
        }
        if (r.starts_with("__") && s.find("__", i + 2) != std::string_view::npos && (i == 0 || s[i - 1] == ' ')) {
            const size_t e = s.find("__", i + 2);
            out += puml_text(s.substr(i + 2, e - i - 2));
            i = e + 1;
            continue;
        }
        if (r.starts_with("[[")) {  // [[address words]]: its words
            const size_t e = s.find("]]", i);
            if (e != std::string_view::npos) {
                const std::string_view in = say_trim(s.substr(i + 2, e - i - 2));
                const size_t sp = in.find(' ');
                out += sp == std::string_view::npos ? in : say_trim(in.substr(sp));
                i = e + 1;
                continue;
            }
        }
        if (r.starts_with("<<") && r.size() > 2 && std::isalpha(static_cast<unsigned char>(r[2])))  // (<<what it is>>, as UML has it)
            if (const size_t e = s.find(">>", i); e != std::string_view::npos && s.substr(i + 2, e - i - 2).find_first_of("<>\n") == std::string_view::npos) {
                out += "«" + std::string(s.substr(i + 2, e - i - 2)) + "»";
                i = e + 1;
                continue;
            }
        if (s[i] == '<') {
            const size_t e = s.find('>', i);
            if (e != std::string_view::npos && e > i + 1) {
                std::string tag = str_lower(s.substr(i + 1, e - i - 1));
                if (tag == "b" || tag == "/b") {
                    out += '\x02', i = e;
                    continue;
                }
                if (tag == "i" || tag == "/i") {
                    out += '\x03', i = e;
                    continue;
                }
                const std::string word = tag.substr(tag.starts_with('/') ? 1 : 0, tag.find_first_of(": ") - (tag.starts_with('/') ? 1 : 0));
                const bool known = word == "color" || word == "size" || word == "u" || word == "s" || word == "w" || word == "back" || word == "font" || word == "img" || word == "plain" || word == "sub" ||
                                   word == "sup" || word == "math" || word == "latex" || tag.starts_with('&') || tag.starts_with('$') || tag.starts_with('#');
                if (known) {
                    i = e;
                    continue;
                }
            }
        }
        out += s[i];
    }
    return out;
}

std::string puml_colours(std::string_view s) {
    s = say_trim(s);
    if (!s.starts_with('#')) return {};
    std::string css;
    auto colour = [](std::string_view c) {
        c = say_trim(c);
        c = c.substr(0, c.find_first_of("/\\|"));  // (a gradient: its first)
        if (c.starts_with('#')) c.remove_prefix(1);
        const bool hex = (c.size() == 3 || c.size() == 6 || c.size() == 8) && std::ranges::all_of(c, [](char x) { return std::isxdigit(static_cast<unsigned char>(x)) != 0; });
        return (hex ? "#" : "") + std::string(c);
    };
    for (const std::string& part : say_split(s, ';')) {
        const size_t colon = part.find(':');
        const std::string key = str_lower(std::string_view(part).substr(0, colon));
        auto add = [&](const std::string& k, const std::string& v) { css += (css.empty() ? "" : ",") + k + ":" + v; };
        if (key == "#line.dashed" || key == "line.dashed" || key == "line.dotted") add("stroke-dasharray", "5 4");
        else if (key == "line.bold" || key == "#line.bold") add("stroke-width", "3px");
        else if (colon == std::string::npos) {
            if (!colour(part).empty()) add("fill", colour(part));
        } else if (key == "#line" || key == "line") add("stroke", colour(std::string_view(part).substr(colon + 1)));
        else if (key == "#text" || key == "text") add("color", colour(std::string_view(part).substr(colon + 1)));
        else if (key == "#back" || key == "back") add("fill", colour(std::string_view(part).substr(colon + 1)));
    }
    return css;
}

namespace {

constexpr std::string_view kLefts[] = {"<|", "<<", "}o", "}|", "|o", "||", "()", "(0", "0)", "<", "*", "o", "x", "+", "^", "#", "0", "@", "}", "(", ")", "\\\\", "//", "\\", "/"};
constexpr std::string_view kRights[] = {"|>", ">>", "o{", "|{", "o|", "||", "()", "0)", "(0", ">", "*", "o", "x", "+", "^", "#", "0", "@", "{", ")", "(", "\\\\", "//", "\\", "/"};
constexpr std::string_view kWays[] = {"left", "right", "up", "down", "le", "ri", "do", "l", "r", "u", "d"};

bool arrow_at(std::string_view s, size_t i, PumlArrow* out) {
    auto edge = [&](size_t k) { return k >= s.size() || s[k] == ' ' || s[k] == '\t' || s[k] == '"'; };
    const bool clear_before = i == 0 || edge(i - 1);
    PumlArrow a;
    a.from = i;
    size_t j = i;
    for (const std::string_view m : kLefts) {
        if (!s.substr(i).starts_with(m) || i + m.size() >= s.size() || std::string_view("-.=~").find(s[i + m.size()]) == std::string_view::npos) continue;
        if (m[0] != '<' && m != "*" && !clear_before) continue;
        a.left = m, j = i + m.size();
        break;
    }
    if (j >= s.size() || std::string_view("-.=~").find(s[j]) == std::string_view::npos) return false;
    a.body = s[j];
    int run = 0;
    auto dashes = [&] {
        while (j < s.size() && s[j] == a.body) ++j, ++run;
    };
    auto style = [&] {
        if (j >= s.size() || s[j] != '[') return true;
        const size_t e = s.find(']', j);
        if (e == std::string_view::npos || (e + 1 < s.size() && s[e + 1] != a.body && !std::isalpha(static_cast<unsigned char>(s[e + 1])) && s[e + 1] != '>' && s[e + 1] != '|')) return false;
        a.style = std::string(s.substr(j + 1, e - j - 1));
        j = e + 1;
        return true;
    };
    dashes();
    const size_t plain = j;
    if (!style()) j = plain, a.style.clear();
    for (const std::string_view w : kWays)
        if (s.substr(j).starts_with(w) && j + w.size() < s.size() && (s[j + w.size()] == a.body || s[j + w.size()] == '[')) {
            a.way = w[0], j += w.size();
            break;
        }
    if (!style()) return false;
    dashes();
    a.length = run;
    for (const std::string_view m : kRights) {
        if (!s.substr(j).starts_with(m)) continue;
        const bool sharp = m[0] == '>' || m == "|>" || m == "*";
        if (!sharp && !edge(j + m.size())) continue;
        if (std::isalnum(static_cast<unsigned char>(m[0])) && run == 1 && !clear_before) continue;  // (my-x: a name)
        a.right = m, j += m.size();
        break;
    }
    // (one dash or dot alone is a name's, unless there is room round it)
    if (run == 1 && a.left.empty() && a.right.empty() && (!clear_before || !edge(j))) return false;
    if (run == 2 && a.body == '.' && a.left.empty() && a.right.empty() && !clear_before && !edge(j)) return false;
    a.to = j;
    *out = a;
    return true;
}

}  // namespace

bool puml_arrow(std::string_view s, PumlArrow* out) {
    if (s.starts_with(':'))  // (:An actor: --> ...)
        if (const size_t e = s.find(':', 1); e != std::string_view::npos && e + 1 < s.size()) {
            PumlArrow a;
            if (!puml_arrow(s.substr(e + 1), &a)) return false;
            a.from += e + 1, a.to += e + 1;
            *out = a;
            return true;
        }
    for (size_t i = 0; i < s.size(); ++i) {
        if (s[i] == '"') {
            i = s.find('"', i + 1);
            if (i == std::string_view::npos) return false;
            continue;
        }
        if (arrow_at(s, i, out)) return true;
        const char close = s[i] == '[' ? ']' : s[i] == '(' ? ')' : 0;
        if (close) {
            const size_t e = s.find(close, i);
            if (e != std::string_view::npos) i = e;
        }
    }
    return false;
}

std::string puml_line_css(const std::string& style, char* line) {
    std::string css;
    for (const std::string& part : say_split(style)) {
        const std::string p = str_lower(part);
        auto add = [&](const std::string& s) { css += (css.empty() ? "" : ",") + s; };
        if (p == "dashed" || p == "dotted") *line = '.';
        else if (p == "bold") *line = '=';
        else if (p == "hidden") *line = '~';
        else if (p == "plain" || p == "norank") continue;
        else if (p.starts_with("thickness=")) add("stroke-width:" + p.substr(10) + "px");
        else if (const std::string c = puml_colours(part); !c.empty()) add("stroke" + c.substr(4));  // (fill:red said of a line)
    }
    return css;
}

const char* puml_head(std::string_view m) {
    static constexpr std::pair<std::string_view, const char*> kHeads[] = {
        {"", "none"}, {"<", "arrow"}, {">", "arrow"}, {"<<", "open"}, {">>", "open"}, {"<|", "triangle"}, {"|>", "triangle"}, {"^", "triangle"}, {"*", "diamond"}, {"o", "hollow-diamond"},
        {"x", "cross"}, {"0", "ring"}, {"@", "circle"}, {"()", "ring"}, {"(0", "ring"}, {"0)", "ring"}, {"#", "hollow-box"}, {"||", "one"}, {"|o", "zero-or-one"}, {"o|", "zero-or-one"},
        {"}|", "one-or-more"}, {"|{", "one-or-more"}, {"}o", "zero-or-more"}, {"o{", "zero-or-more"}};
    for (const auto& [marks, head] : kHeads)
        if (marks == m) return head;
    return nullptr;
}

size_t puml_colon(std::string_view s) {
    size_t i = 0;
    while (i < s.size() && s[i] == ' ') ++i;
    if (i < s.size() && s[i] == ':')  // (:An actor:)
        if (const size_t e = s.find(':', i + 1); e != std::string_view::npos) i = e + 1;
    int depth = 0;
    bool quoted = false;
    for (; i < s.size(); ++i) {
        const char c = s[i];
        if (c == '"') quoted = !quoted;
        if (quoted) continue;
        if (c == '(' || c == '[') ++depth;
        if (c == ')' || c == ']') --depth;
        if (c != ':' || depth > 0) continue;
        if (i + 1 < s.size() && s[i + 1] == ':') {
            ++i;
            continue;
        }
        return i;
    }
    return std::string_view::npos;
}

std::string puml_block(const std::vector<SayLine>& lines, size_t* k, std::string_view end) {
    std::string text;
    size_t i = *k + 1;
    std::string shut(end);
    shut.erase(std::remove(shut.begin(), shut.end(), ' '), shut.end());
    for (; i < lines.size(); ++i) {
        const std::string l = str_lower(say_trim(lines[i].text));
        if (l == end || l == shut) break;
        text += (text.empty() ? "" : "\n") + std::string(say_trim(lines[i].text));
    }
    *k = std::min(i, lines.size() - 1);
    return text;
}

namespace {

// ---------------------------------------------------------------- a diagram's lines, before its kind

struct Block {
    std::string kind;  // uml, mindmap, wbs, gantt...
    std::string name;
    u32 line = 1;
    std::vector<SayLine> lines;
};

std::vector<Block> blocks_of(std::string_view source) {
    std::vector<Block> out;
    std::vector<SayLine> loose;
    bool in = false, any = false;
    for (SayLine& l : say_lines(source)) {
        const std::string_view s = say_trim(l.text);
        if (s.starts_with("@start")) {
            Block b;
            std::string word;
            const std::string_view rest = say_word(s.substr(6), &word);
            b.kind = word, b.name = say_unquoted(rest), b.line = l.no;
            if (b.name.starts_with('(')) b.name.clear();
            out.push_back(std::move(b));
            in = any = true;
            continue;
        }
        if (s.starts_with("@end")) {
            in = false;
            continue;
        }
        if (in) out.back().lines.push_back(std::move(l));
        else if (!any) loose.push_back(std::move(l));
    }
    if (out.empty()) out.push_back({"uml", {}, 1, std::move(loose)});  // (a fence often leaves @startuml out)
    return out;
}

// name replaced by value in s, where it is a word of its own.
void put_in(std::string* s, const std::string& name, const std::string& value) {
    auto part = [](char c) { return std::isalnum(static_cast<unsigned char>(c)) || c == '_'; };
    for (size_t at = 0; (at = s->find(name, at)) != std::string::npos;) {
        const size_t end = at + name.size();
        if ((at > 0 && part((*s)[at - 1]) && name[0] != '$') || (end < s->size() && part((*s)[end]))) {
            at = end;
            continue;
        }
        s->replace(at, name.size(), value);
        at += value.size();
        if (s->size() > 10000) return;  // (one that names itself)
    }
}

// Whether a line opens a body whose lines are its own (a class's members).
bool opens_body(std::string_view s) {
    if (!s.ends_with('{')) return false;
    for (const char* w : {"class", "abstract", "interface", "enum", "annotation", "entity", "object", "map", "struct", "exception", "protocol", "metaclass", "record", "dataclass", "json"})
        if (say_starts(s, w)) return true;
    return false;
}

// Comments, the preprocessor's lines and what is of the whole diagram
// (title, skinparam...) taken out.
void clean(const Block& b, PumlSource* p) {
    std::vector<std::pair<std::string, std::string>> defs;
    bool comment = false;
    std::string until;      // (lines left out, to this)
    std::string* text = nullptr;  // (a title of several lines)
    int skipped = 0;        // (how deep in !if and the like)
    bool body = false, note = false;
    for (const SayLine& l : b.lines) {
        std::string t = l.text;
        // /' a comment '/
        for (;;) {
            if (comment) {
                const size_t e = t.find("'/");
                if (e == std::string::npos) {
                    t.clear();
                    break;
                }
                t.erase(0, e + 2), comment = false;
            }
            const size_t from = t.find("/'");
            if (from == std::string::npos) break;
            const size_t e = t.find("'/", from + 2);
            if (e == std::string::npos) {
                t.resize(from), comment = true;
                break;
            }
            t.erase(from, e + 2 - from);
        }
        std::string_view s = say_trim(t);
        if (s.empty() || s.starts_with('\'')) continue;
        std::string word;
        const std::string_view rest = say_word(s, &word);
        if (!until.empty()) {
            const std::string low = str_lower(s);
            std::string shut = until;
            shut.erase(std::remove(shut.begin(), shut.end(), ' '), shut.end());
            if (low == until || low == shut) until.clear(), text = nullptr;
            else if (text) *text += (text->empty() ? "" : " ") + puml_text(s);
            continue;
        }
        if (s.starts_with('!')) {
            std::string what;
            const std::string_view after = say_word(s.substr(1), &what);
            if (what.starts_with("end") && what != "endsub") {
                skipped = std::max(0, skipped - 1);
                continue;
            }
            const bool block = what == "if" || what == "ifdef" || what == "ifndef" || what == "while" || what == "foreach" || what == "procedure" || what == "function" || what == "unquoted" || what == "final" ||
                               what == "definelong";
            if (skipped) {
                skipped += block;
                continue;
            }
            if (block) {
                if ((what == "function" || what == "unquoted") && s.find("return") != std::string_view::npos) {
                    p->out->left_out(l.no, "!" + what + " is not followed");
                    continue;
                }
                ++skipped;
                p->out->left_out(l.no, "!" + what + " is not followed (what is in it is left out)");
                continue;
            }
            const size_t eq = s.find('=');
            if (what == "define") {
                const size_t sp = after.find_first_of(" \t(");
                if (sp != std::string_view::npos && after[sp] == '(') p->out->left_out(l.no, "!define with arguments is not followed");
                else if (!after.empty()) defs.push_back({std::string(after.substr(0, sp)), sp == std::string_view::npos ? std::string() : std::string(say_trim(after.substr(sp)))});
            } else if (eq != std::string_view::npos && (s[1] == '$' || say_trim(s.substr(1, eq - 1)).find(' ') == std::string_view::npos)) {
                std::string_view name = say_trim(s.substr(1, eq - 1));
                if (name.ends_with('?')) name = say_trim(name.substr(0, name.size() - 1));
                std::string value = say_unquoted(s.substr(eq + 1));
                for (const auto& [n, v] : defs) put_in(&value, n, v);
                defs.insert(defs.begin(), {std::string(name), value});  // (the last said, first)
            } else if (what.starts_with("include") || what == "import") {
                p->out->left_out(l.no, "!" + what + " is not followed (no other file is read)");
            } else if (what != "pragma" && what != "assume" && what != "startsub" && what != "endsub") {
                p->out->left_out(l.no, "!" + (what.empty() ? std::string(s.substr(1, 12)) : what) + (what == "theme" ? " is not drawn (the colours are blit's)" : " is not followed"));
            }
            continue;
        }
        if (skipped) continue;
        for (const auto& [n, v] : defs) put_in(&t, n, v);
        s = say_trim(t);
        if (body || note) {  // (a class's members and a note's words are theirs)
            const std::string low = str_lower(s);
            if (body && s == "}") body = false;
            if (note && (low == "end note" || low == "endnote" || low == "endhnote" || low == "endrnote" || low == "end hnote" || low == "end rnote")) note = false;
            p->lines.push_back({l.no, t});
            continue;
        }
        const bool whole = rest.empty() || std::string_view(":-.=<~").find(rest[0]) == std::string_view::npos;  // (not a participant of that name)
        if (whole && word == "title") {
            if (rest.empty()) until = "end title", text = &p->out->title;
            else p->out->title = puml_text(say_unquoted(rest));
            continue;
        }
        if (whole && (word == "skinparam" || word == "skinparamlocked")) {
            p->out->left_out(l.no, "skinparam is not drawn (the colours are blit's)");
            if (s.ends_with('{')) until = "}";
            continue;
        }
        if (s.starts_with("<style>")) {
            p->out->left_out(l.no, "<style> is not drawn (the colours are blit's)");
            until = "</style>";
            continue;
        }
        if (whole && (word == "legend" || word == "header" || word == "footer" || word == "caption" || ((word == "left" || word == "right" || word == "center") && (say_starts(rest, "header") || say_starts(rest, "footer"))))) {
            const std::string what = word == "left" || word == "right" || word == "center" ? str_lower(rest.substr(0, 6)) : word;
            p->out->left_out(l.no, "a " + what + " is not drawn");
            if (word == "legend" || rest.empty() || rest.size() == 6) until = "end " + what;
            continue;
        }
        if (whole && (word == "hide" || word == "show" || word == "remove" || word == "restore")) {
            const std::string low = str_lower(rest);
            // (blit's own way already: empty parts left out, no class letters)
            if (word == "hide" && (low.starts_with("empty") || low.starts_with("circle") || low == "footbox")) {
                if (low == "footbox") p->out->left_out(l.no, "hide footbox is not followed (the names are said again at the foot)");
                continue;
            }
            p->out->left_out(l.no, word + " is not followed");
            continue;
        }
        if (whole && (word == "scale" || word == "mainframe" || word == "allowmixing" || word == "allow_mixing" || word == "sprite")) {
            if (word == "mainframe" || word == "sprite") p->out->left_out(l.no, word + " is not drawn");
            if (word == "sprite" && s.ends_with('{')) until = "}";
            continue;
        }
        if (str_lower(s) == "left to right direction") {
            p->dir = "LR";
            continue;
        }
        if (str_lower(s) == "top to bottom direction") {
            p->dir = "TD";
            continue;
        }
        body = opens_body(s);
        note = (word == "note" || word == "hnote" || word == "rnote" || (word == "floating" && say_starts(rest, "note"))) && puml_colon(s) == std::string_view::npos && s.find('"') == std::string_view::npos;
        p->lines.push_back({l.no, t});
    }
}

// ---------------------------------------------------------------- what kind each is

// The kinds a @startuml diagram may be, told from its lines: PlantUML asks
// each kind's own reader in turn; here, what only one of them has.
enum Kind : u8 { kSequence, kClass, kParts, kActivity, kState };

bool one_of(const std::string& word, std::initializer_list<const char*> list) {
    return std::any_of(list.begin(), list.end(), [&](const char* w) { return word == w; });
}

Kind kind_of(const std::vector<SayLine>& lines) {
    bool sequence = false, classes = false, parts = false, interface = false, single = false, only_sequence = true, any_arrow = false;
    bool body = false;
    for (const SayLine& l : lines) {
        const std::string_view s = say_trim(l.text);
        if (body) {
            body = s != "}";
            continue;
        }
        std::string word;
        const std::string_view rest = say_word(s, &word);
        const size_t colon = puml_colon(s);
        const std::string_view head = s.substr(0, colon);
        PumlArrow a;
        const bool arrow = puml_arrow(head, &a);
        if (!arrow) {
            if (one_of(word, {"start", "stop"}) && rest.empty()) return kActivity;
            if (s.starts_with(':') && (s.ends_with(';') || s.ends_with('|') || s.find(':', 1) == std::string_view::npos)) return kActivity;
            if (one_of(word, {"if", "while", "switch"}) && rest.starts_with('(')) return kActivity;
            if (word == "state") return kState;
            if (word == "interface") interface = true;
            if (one_of(word, {"class", "abstract", "enum", "annotation", "object", "map", "struct", "exception", "protocol", "metaclass", "record", "dataclass"})) classes = true;
            if (one_of(word, {"entity", "interface"}) && s.ends_with('{')) classes = true;
            if (one_of(word, {"participant", "activate", "deactivate", "autonumber", "alt", "opt", "loop", "par", "return", "ref", "critical"}) || s.starts_with("==") || s.starts_with("...")) sequence = true;
            if (word == "note" && say_starts(rest, "over")) sequence = true;
            if (word != "interface" && one_of(word, {"component", "usecase", "node", "cloud", "artifact", "folder", "frame", "rectangle", "storage", "card", "file", "agent", "stack", "person", "hexagon", "process", "port",
                                                     "portin", "portout", "label", "circle", "action"}))
                parts = true;
            if (s.starts_with('[') || s.starts_with('(') || s.starts_with("() ") || s.starts_with(':')) parts = true;
        } else {
            any_arrow = true;
            const std::string_view left = say_trim(head.substr(0, a.from)), right = say_trim(head.substr(a.to));
            if (left == "[*]" || right == "[*]") return kState;
            if (left == "(*)" || right.starts_with("(*)")) return kActivity;
            for (const std::string_view end : {left, right})
                if ((end.starts_with('[') && end.ends_with(']')) || (end.starts_with('(') && end.ends_with(')') && end.find(',') == std::string_view::npos) || (end.starts_with(':') && end.ends_with(':')) || end.starts_with("()")) parts = true;
            const bool message = a.body == '-' && (a.left.empty() || a.left == "<" || a.left == "<<" || a.left == "/" || a.left == "\\") &&
                                 (a.right.empty() || a.right == ">" || a.right == ">>" || a.right == "x" || a.right == "o" || a.right[0] == '/' || a.right[0] == '\\') && !(a.left.empty() && a.right.empty());
            if (!message) only_sequence = false;
            else if (a.length == 1) single = true;
        }
        body = opens_body(s);
    }
    if (classes) return kClass;
    if (sequence && only_sequence) return kSequence;
    if (parts) return kParts;
    if (interface) return kClass;
    if (any_arrow && only_sequence) return kSequence;
    return single && sequence ? kSequence : any_arrow ? kClass : kParts;
}

// The kinds of PlantUML's that blit does not draw: by their @start, or by a
// line of theirs in a @startuml.
std::string undrawn(const std::string& kind) {
    static constexpr std::pair<const char*, const char*> kNames[] = {
        {"json", "JSON"}, {"yaml", "YAML"}, {"hcl", "HCL"}, {"salt", "wireframe (Salt)"}, {"ditaa", "Ditaa"}, {"dot", "DOT (save it as a .dot file)"}, {"ebnf", "EBNF"}, {"regex", "regex"},
        {"math", "math"}, {"latex", "LaTeX"}, {"chen", "Chen entity relationship"}, {"chronology", "chronology"}, {"board", "board"}, {"files", "file tree"}, {"git", "git"}, {"nwdiag", "network"}, {"wire", "wire"}, {"creole", "Creole"}, {"packet", "packet"}, {"packetdiag", "packet"}, {"chart", "chart"}};
    for (const auto& [k, name] : kNames)
        if (kind == k) return name;
    return {};
}

DiagramSaid read_one(const Block& b) {
    if (b.kind != "uml" && b.kind != "mindmap" && b.kind != "wbs" && b.kind != "gantt" && b.kind != "c4") {
        const std::string what = undrawn(b.kind);
        return say_failed(b.line, what.empty() ? "blit does not know @start" + b.kind : "PlantUML's " + what + " diagrams are not drawn");
    }
    // C4's macros: read by their own reader, their lines kept in place.
    for (const SayLine& l : b.lines) {
        const std::string low = str_lower(say_trim(l.text));
        if (!low.starts_with("!include") || (low.find("c4_") == std::string::npos && low.find("c4-plantuml") == std::string::npos)) continue;
        std::string text;
        u32 at = 1;
        for (const SayLine& k : b.lines) {
            for (; at < k.no; ++at) text += '\n';
            text += k.text + "\n", ++at;
        }
        DiagramSaid d = c4_read(text).front();
        if (!b.name.empty()) d.name = b.name;
        return d;
    }
    std::string why;
    u32 at = 0;
    SaySource left("");  // (what is said of the whole, before the kind is known)
    PumlSource p;
    p.out = &left;
    clean(b, &p);
    auto written = [&](const char* first, bool (*read)(PumlSource&, std::string*, u32*)) {
        SaySource out(first);
        out.title = left.title, out.name = b.name;
        out.take_left_out(left);
        p.out = &out;
        if (!read(p, &why, &at)) return say_failed(at ? at : b.line, why);
        return out.done();
    };
    if (b.kind == "mindmap") return written("mindmap", puml_mindmap);
    if (b.kind == "wbs") return written("flowchart TD", puml_wbs);
    if (b.kind == "gantt") return written("gantt", puml_gantt);
    for (const SayLine& l : p.lines) {
        std::string word;
        const std::string_view s = say_trim(l.text), rest = say_word(s, &word);
        if (one_of(word, {"robust", "concise", "clock", "binary", "analog"}) && !rest.empty() && (rest[0] == '"' || std::isalpha(static_cast<unsigned char>(rest[0])))) return say_failed(l.no, "PlantUML's timing diagrams are not drawn");
        if (word == "salt" || word == "nwdiag") return say_failed(l.no, "PlantUML's " + undrawn(word) + " diagrams are not drawn");
        if (word == "archimate") return say_failed(l.no, "PlantUML's Archimate diagrams are not drawn");
    }
    if (p.lines.empty()) return say_failed(b.line, "nothing in it");
    switch (kind_of(p.lines)) {
        case kSequence: return written("sequenceDiagram", puml_sequence);
        case kClass: return written("classDiagram", puml_class);
        case kActivity: return written(p.dir == "LR" ? "flowchart LR" : "flowchart TD", puml_activity);
        case kState: return written("stateDiagram-v2", puml_state);
        default: return written(p.dir == "LR" ? "flowchart LR" : "flowchart TD", puml_parts);
    }
}

}  // namespace

std::vector<DiagramSaid> plantuml_read(std::string_view source) {
    std::vector<DiagramSaid> out;
    for (const Block& b : blocks_of(source)) out.push_back(read_one(b));
    return out;
}

}  // namespace blit
