// PlantUML's diagrams of things and relations (plantuml.hpp): classes,
// objects and entities as Mermaid's class diagrams; use cases, components
// and deployments as flowcharts whose nodes have their own shapes.
#include <algorithm>
#include <cctype>
#include <map>

#include "plantuml.hpp"
#include "strutil.hpp"

namespace blit {

namespace {

// A thing declared, or named at a relation's end: "a name" as X <<what>> #colour.
struct Named {
    std::string key, label;
    std::string bracket;  // how it was written: "[" a component, "(" a use case, ":" an actor, "()" an interface
    std::vector<std::string> stereotypes;
    std::string css;
    std::string tail;  // what follows it all
};

// A name at the front of s, taken off it.
bool take_name(std::string_view* s, std::string* name, std::string* bracket) {
    std::string_view t = say_trim(*s);
    if (t.empty()) return false;
    if (t.starts_with("()")) {
        t = say_trim(t.substr(2));
        std::string inner;
        if (!take_name(&t, name, &inner)) return false;
        *bracket = "()", *s = t;
        return true;
    }
    const char close = t[0] == '"' ? '"' : t[0] == '[' ? ']' : t[0] == '(' ? ')' : t[0] == ':' ? ':' : 0;
    if (close) {
        const size_t e = t.find(close, 1);
        if (e == std::string_view::npos) return false;
        *name = std::string(say_trim(t.substr(1, e - 1)));
        if (t[0] != '"') *bracket = std::string(1, t[0]);
        *s = t.substr(e + 1);
        if (s->starts_with('/')) s->remove_prefix(1);  // (business use cases and actors: (x)/ )
        return true;
    }
    size_t e = 0;
    int angle = 0;  // (List<K, V>: its spaces are the name's)
    while (e < t.size() && (angle > 0 || (t[e] != ' ' && t[e] != '\t' && t[e] != '{' && t[e] != '"'))) {
        if (t.substr(e).starts_with("<<") || (t[e] == '#' && e > 0)) break;
        if (t[e] == '<') ++angle;
        if (t[e] == '>') --angle;
        ++e;
    }
    if (e == 0) return false;
    *name = std::string(t.substr(0, e));
    *s = t.substr(e);
    return true;
}

bool read_named(std::string_view s, Named* n) {
    std::string first;
    if (!take_name(&s, &first, &n->bracket)) return false;
    n->key = n->label = first;
    for (;;) {
        s = say_trim(s);
        if (say_starts(s, "as")) {
            s = say_trim(s.substr(2));
            const bool quoted = s.starts_with('"');
            std::string second;
            if (!take_name(&s, &second, &n->bracket)) return false;
            if (quoted) n->key = first, n->label = second;  // (X as "a long name")
            else n->key = second, n->label = first;
            continue;
        }
        if (s.starts_with("<<")) {
            const size_t e = s.find(">>");
            if (e == std::string_view::npos) return false;
            std::string_view what = say_trim(s.substr(2, e - 2));
            if (what.starts_with('(')) what = say_trim(what.substr(std::min(what.find(')') + 1, what.size())));  // (a letter in a circle)
            if (!what.empty() && what[0] != '$') n->stereotypes.emplace_back(what);
            s = s.substr(e + 2);
            continue;
        }
        if (s.starts_with('#')) {
            size_t e = 0;
            while (e < s.size() && s[e] != ' ' && s[e] != '{') ++e;
            n->css = puml_colours(s.substr(0, e));
            s = s.substr(e);
            continue;
        }
        if (s.starts_with('$')) {  // (a tag)
            s = s.substr(std::min(s.find(' '), s.size()));
            continue;
        }
        if (s.starts_with("[[")) {  // (a link)
            const size_t e = s.find("]]");
            s = e == std::string_view::npos ? std::string_view() : s.substr(e + 2);
            continue;
        }
        break;
    }
    n->tail = std::string(s);
    return !n->key.empty();
}

// A relation's two ends, how many at each ("1", "0..*"), and what it says.
struct Relation {
    PumlArrow arrow;
    std::string left, right, card_left, card_right, label, css;
};
bool read_relation(std::string_view s, Relation* r) {
    const size_t colon = puml_colon(s);
    std::string_view head = s.substr(0, colon);
    if (!puml_arrow(head, &r->arrow)) return false;
    std::string after(say_trim(s.substr(r->arrow.to)));
    // (B #line:red;line.dashed : what it says)
    if (const size_t h = after.find(" #"); h != std::string::npos && h < std::min(after.find('"', h), after.find(" :", h)) && after.find('"', h) == std::string::npos) {
        const size_t e = std::min(after.find(' ', h + 1), after.size());
        std::string how;
        for (const std::string& p : say_split(std::string_view(after).substr(h + 1, e - h - 1), ';')) {
            const std::string l = str_lower(p);
            if (const size_t dot = l.find("line."); dot != std::string::npos) how += "," + l.substr(dot + 5);
            else if (const size_t c = l.find("line:"); c != std::string::npos) how += ",#" + l.substr(c + 5);
            else if (l.find("text:") == std::string::npos) how += "," + p;
        }
        if (!how.empty()) r->arrow.style += r->arrow.style.empty() ? how.substr(1) : how;
        after.erase(h, e - h);
    }
    const std::string_view all = after;
    std::string_view right = all, label;
    if (const size_t c = puml_colon(all); c != std::string_view::npos) right = say_trim(all.substr(0, c)), label = say_trim(all.substr(c + 1));
    std::string_view left = say_trim(s.substr(0, r->arrow.from));
    if (left.ends_with('"') && left.size() > 1) {
        const size_t q = left.rfind('"', left.size() - 2);
        if (q != std::string_view::npos && q > 0) r->card_left = std::string(left.substr(q + 1, left.size() - q - 2)), left = say_trim(left.substr(0, q));
    }
    if (right.starts_with('"')) {
        const size_t q = right.find('"', 1);
        if (q != std::string_view::npos) {
            const std::string_view rest = say_trim(right.substr(q + 1));
            if (!rest.empty() && !rest.starts_with("<<") && !rest.starts_with('#') && !say_starts(rest, "as")) r->card_right = std::string(right.substr(1, q - 1)), right = rest;
        }
    }
    // (< and > beside what it says: which way to read it)
    std::string said(label);
    if (said.starts_with("< ") || said.starts_with("> ")) said = said.substr(2);
    if (said.ends_with(" >") || said.ends_with(" <")) said = said.substr(0, said.size() - 2);
    r->left = std::string(left), r->right = std::string(right), r->label = puml_text(say_unquoted(said));
    return !left.empty() && !right.empty();
}

// A note's head: "left of X", "as N", "\"text\" as N", "on link".
struct NoteHead {
    std::string side, of, as, text;
    bool on_link = false;
};
NoteHead note_head(std::string_view rest) {
    NoteHead n;
    if (const size_t h = rest.rfind(" #"); h != std::string_view::npos && rest.find('"', h) == std::string_view::npos) rest = say_trim(rest.substr(0, h));
    if (rest.starts_with('"')) {
        const size_t e = rest.find('"', 1);
        n.text = std::string(rest.substr(1, e == std::string_view::npos ? std::string_view::npos : e - 1));
        rest = e == std::string_view::npos ? std::string_view() : say_trim(rest.substr(e + 1));
    }
    if (say_starts(rest, "as")) return n.as = std::string(say_trim(rest.substr(2))), n;
    std::string side;
    std::string_view more = say_word(rest, &side);
    if (side == "on") return n.on_link = true, n;
    n.side = side;
    if (say_starts(more, "on")) return n.on_link = true, n;
    if (say_starts(more, "of")) more = say_trim(more.substr(2));
    n.of = std::string(more);
    return n;
}

// A statement whose quotes or [ go on over more lines, joined.
std::string whole(const std::vector<SayLine>& lines, size_t* k) {
    std::string s(say_trim(lines[*k].text));
    auto open = [&] { return std::ranges::count(s, '"') % 2 == 1; };
    if (!open()) return s;
    const std::string first = s;
    size_t j = *k;
    while (open() && j + 1 < lines.size() && j < *k + 60) s += "\n" + std::string(say_trim(lines[++j].text));
    if (open()) return first;
    *k = j;
    return s;
}

// ---------------------------------------------------------------- classes

class Classes {
public:
    explicit Classes(PumlSource& p) : p_(p), out_(*p.out) {}
    bool read(std::string* why, u32* at);

private:
    struct Class {
        std::string key, label, css;
        std::vector<std::string> notes, members;
        std::vector<u32> member_lines;
        int package = -1;
        u32 line = 0;
        std::string kind;
    };
    struct Package {
        std::string key, label;
        int parent = -1;
        u32 line = 0;
    };
    struct Said {
        std::string text;
        u32 line;
    };
    struct Note {
        std::string text;
        int of = -1;
        u32 line = 0;
    };
    int class_of(std::string_view name, u32 line);
    void member(Class& c, std::string_view s, u32 line);
    bool relation(std::string_view s, u32 line, std::string* why);

    PumlSource& p_;
    SaySource& out_;
    std::vector<Class> classes_;
    std::map<std::string, int> ids_, packages_by_;
    std::vector<Package> packages_;
    std::vector<int> open_;
    std::vector<Said> relations_;
    std::vector<Note> notes_;
    std::map<std::string, size_t> note_ids_;
};

int Classes::class_of(std::string_view name, u32 line) {
    std::string key = say_unquoted(name);
    const bool outer = key.size() > 1 && key[0] == '.' && key[1] != '.';  // (.Foo: the one outside any package)
    if (outer) key.erase(0, 1);
    if (const size_t m = key.find("::"); m != std::string::npos && !ids_.contains(key)) key.resize(m);  // (A::member: the class)
    const auto [it, fresh] = ids_.try_emplace(key, static_cast<int>(classes_.size()));
    if (fresh) {
        Class c;
        c.key = c.label = key, c.line = line;
        c.package = open_.empty() || outer ? -1 : open_.back();
        classes_.push_back(std::move(c));
    }
    return it->second;
}

void Classes::member(Class& c, std::string_view s, u32 line) {
    s = say_trim(s);
    std::string tags;
    // A rule across: -- .. == __, with words in it or not.
    for (const char* r : {"--", "..", "==", "__"})
        if (s.starts_with(r) && (s.size() == 2 || s.ends_with(r) || s.find_first_not_of(r[0]) == std::string_view::npos)) {
            std::string_view t = s;
            while (!t.empty() && t.front() == r[0]) t.remove_prefix(1);
            while (!t.empty() && t.back() == r[0]) t.remove_suffix(1);
            c.members.push_back("@{ rule } " + say_bare(puml_text(say_trim(t))));
            c.member_lines.push_back(line);
            return;
        }
    std::string text(s);
    bool field = false, method = false;
    for (bool more = true; more;) {
        more = false;
        for (const auto& [mark, tag] : {std::pair{"{static}", "static "}, std::pair{"{classifier}", "static "}, std::pair{"{abstract}", "abstract "}, std::pair{"{field}", ""}, std::pair{"{method}", ""}})
            if (const size_t at = str_lower(text).find(mark); at != std::string::npos) {
                field = field || std::string_view(mark) == "{field}", method = method || std::string_view(mark) == "{method}";
                text.erase(at, std::string_view(mark).size());
                if (at > 0 && at < text.size() && text[at - 1] == ' ' && text[at] == ' ') text.erase(at, 1);
                tags += tag;
                more = true;
            }
    }
    if (!field && (method || text.find('(') != std::string::npos)) tags += "method ";
    text = std::string(say_trim(text));
    if (text.starts_with('\\')) text.erase(0, 1);  // (\#: a mark as it is)
    c.members.push_back("@{ " + tags + "} " + say_bare(puml_text(text)));
    c.member_lines.push_back(line);
}

bool Classes::relation(std::string_view s, u32 line, std::string* why) {
    Relation r;
    if (!read_relation(s, &r)) return *why = "a class is wanted either side of the arrow", false;
    // A note's line: the note goes beside it.
    for (const bool turned : {false, true}) {
        const std::string a = say_unquoted(turned ? r.right : r.left), b = say_unquoted(turned ? r.left : r.right);
        const auto n = note_ids_.find(a);
        if (n == note_ids_.end()) continue;
        if (note_ids_.contains(b)) return true;
        Note& note = notes_[n->second];
        if (note.of < 0) note.of = class_of(b, line);
        else notes_.push_back({note.text, class_of(b, line), note.line});  // (beside several: said beside each)
        return true;
    }
    if (r.left.starts_with('(') || r.right.starts_with('(')) return out_.left_out(line, "an association class's line, (A, B) .. C, is not drawn"), true;
    if (packages_by_.contains(say_unquoted(r.left)) || packages_by_.contains(say_unquoted(r.right))) return out_.left_out(line, "a package's own arrows are not drawn"), true;
    Named left, right;
    if (!read_named(r.left, &left) || !read_named(r.right, &right)) return *why = "a class is wanted either side of the arrow", false;
    const int a = class_of(left.key, line), b = class_of(right.key, line);
    if (!right.css.empty()) classes_[static_cast<size_t>(b)].css = right.css;
    // The ends, as Mermaid's class diagrams have them.
    auto end = [&](const std::string& m, bool at_left) -> std::string {
        static constexpr std::string_view kSame[] = {"<|", "|>", "<", ">", "*", "o", "()", "||", "|o", "o|", "}o", "o{", "}|", "|{"};
        for (const std::string_view k : kSame)
            if (m == k) return m;
        if (m == "^") return at_left ? "<|" : "|>";
        if (m == "<<" || m == ">>") return at_left ? "<" : ">";
        if (m == "0" || m == "@" || m == "(0" || m == "0)" || m == "(" || m == ")") return "()";
        if (!m.empty()) out_.left_out(line, "an arrow's end \"" + m + "\" is not drawn");
        return {};
    };
    std::string ea = end(r.arrow.left, true), eb = end(r.arrow.right, false);
    std::string ca = r.card_left, cb = r.card_right;
    int x = a, y = b;
    // (the end at the other side of the line, turned round: "<|" as "|>")
    auto turned = [](std::string e) {
        std::reverse(e.begin(), e.end());
        for (char& c : e) c = c == '<' ? '>' : c == '>' ? '<' : c == '{' ? '}' : c == '}' ? '{' : c == '(' ? ')' : c == ')' ? '(' : c;
        return e;
    };
    if (r.arrow.way == 'u') {
        std::swap(x, y), std::swap(ca, cb);
        const std::string t = turned(ea);
        ea = turned(eb), eb = t;
    }
    char kind = r.arrow.body == '.' || r.arrow.body == '~' ? '.' : '-';
    if (!r.arrow.style.empty()) {
        char l = '-';
        if (!puml_line_css(r.arrow.style, &l).empty() || l == '=') out_.left_out(line, "a relation's colour is not drawn");
        if (l == '.') kind = '.';
        if (l == '~') return true;  // (hidden: a hint for PlantUML's layout)
    }
    auto quote = [](const std::string& c) { return c.empty() ? std::string() : " \"" + c + "\""; };
    relations_.push_back({"n" + std::to_string(x) + quote(ca) + " " + ea + (kind == '.' ? ".." : "--") + eb + quote(cb) + " n" + std::to_string(y) + (r.label.empty() ? "" : " : " + say_bare(r.label)), line});
    return true;
}

bool Classes::read(std::string* why, u32* at) {
    const std::vector<SayLine>& ls = p_.lines;
    if (!p_.dir.empty()) out_.add("direction " + p_.dir, 1);
    int last = -1;
    std::vector<u32> open_at;
    for (size_t k = 0; k < ls.size(); ++k) {
        const u32 no = ls[k].no;
        const std::string joined = whole(ls, &k);
        const std::string_view s = joined;
        auto fail = [&](const std::string& w) { return *why = w, *at = no, false; };
        std::string word;
        std::string_view rest = say_word(s, &word);
        if (s == "}") {
            if (open_.empty()) return fail("a } with nothing to end");
            open_.pop_back(), open_at.pop_back();
            continue;
        }
        if (word == "note") {
            const size_t colon = puml_colon(s);
            const NoteHead h = note_head(colon == std::string_view::npos ? rest : say_trim(s.substr(4, colon - 4)));
            std::string text = !h.text.empty() ? h.text : colon == std::string_view::npos ? puml_block(ls, &k, "end note") : std::string(say_trim(s.substr(colon + 1)));
            if (h.on_link) {
                out_.left_out(no, "a note on a relation is not drawn");
                continue;
            }
            Note n{puml_text(text), -1, no};
            if (h.as.empty()) n.of = h.of.empty() ? last : class_of(h.of, no);
            else note_ids_[h.as] = notes_.size();
            notes_.push_back(std::move(n));
            continue;
        }
        if (word == "together" && s.ends_with('{')) {  // (a hint for PlantUML's layout)
            open_.push_back(open_.empty() ? -1 : open_.back()), open_at.push_back(no);
            continue;
        }
        const bool package = word == "package" || word == "namespace" || ((word == "folder" || word == "frame" || word == "rectangle" || word == "node" || word == "cloud" || word == "database") && s.ends_with('{'));
        if (package) {
            std::string_view head = rest;
            const bool block = head.ends_with('{');
            if (block) head = say_trim(head.substr(0, head.size() - 1));
            Named n;
            if (!read_named(head, &n) && block) n.key = n.label = "package " + std::to_string(packages_.size() + 1);
            if (n.key.empty()) return fail("a package's name is wanted");
            const auto [it, fresh] = packages_by_.try_emplace(n.key, static_cast<int>(packages_.size()));
            if (fresh) packages_.push_back({n.key, puml_text(n.label), open_.empty() ? -1 : open_.back(), no});
            if (!n.css.empty()) out_.left_out(no, "a package's colour is not drawn");
            if (block) open_.push_back(it->second), open_at.push_back(no);
            continue;
        }
        static constexpr std::pair<const char*, const char*> kKinds[] = {{"class", ""}, {"interface", "interface"}, {"enum", "enumeration"}, {"annotation", "annotation"}, {"entity", ""}, {"object", "object"}, {"map", "map"},
                                                                         {"struct", "struct"}, {"exception", "exception"}, {"protocol", "protocol"}, {"metaclass", "metaclass"}, {"record", "record"}, {"dataclass", "dataclass"},
                                                                         {"stereotype", "stereotype"}, {"circle", ""}, {"diamond", ""}, {"abstract", "abstract"}, {"static", ""}, {"usecase", "use case"}, {"actor", "actor"}, {"component", "component"}, {"json", "JSON"}};
        const std::pair<const char*, const char*>* kind = nullptr;
        for (const auto& kd : kKinds)
            if (word == kd.first) kind = &kd;
        PumlArrow arrow;
        const size_t colon = puml_colon(s);
        const bool linked = puml_arrow(s.substr(0, colon), &arrow);
        if (kind && !(linked && !s.ends_with('{')) && !rest.starts_with(':')) {
            std::string note = kind->second;
            if (word == "abstract" || word == "static") {
                std::string next;
                const std::string_view more = say_word(rest, &next);
                if (next == "class") rest = more;
            }
            std::string_view head = rest;
            std::string body;
            bool block = false, closed = false;
            if (const size_t b = head.rfind('{'); b != std::string_view::npos && head.find('"', b) == std::string_view::npos) {
                block = true, body = std::string(say_trim(head.substr(b + 1))), head = say_trim(head.substr(0, b));
                if (body.ends_with('}')) closed = true, body = std::string(say_trim(std::string_view(body).substr(0, body.size() - 1)));
            }
            Named n;
            if (!read_named(head, &n)) return fail("a name is wanted after " + word);
            // (List<T>: known by List too)
            std::string key = n.key;
            if (n.label == n.key)
                if (const size_t lt = key.find('<'); lt != std::string::npos && lt > 0) key.resize(lt);
            const int c = class_of(key, no);
            last = c;
            Class& cl = classes_[static_cast<size_t>(c)];
            cl.label = puml_text(n.label), cl.kind = word, cl.line = no;
            if (cl.package < 0 && !open_.empty()) cl.package = open_.back();
            if (!note.empty()) cl.notes.push_back(note);
            for (std::string& st : n.stereotypes) cl.notes.push_back(st);
            if (!n.css.empty()) cl.css = n.css;
            // extends and implements
            std::string_view tail = say_trim(n.tail);
            while (!tail.empty()) {
                std::string how;
                std::string_view list = say_word(tail, &how);
                if (how != "extends" && how != "implements") return fail("\"" + std::string(tail.substr(0, 20)) + "\" is not understood after a class's name");
                size_t end = list.size();
                for (const char* w : {" extends ", " implements "}) end = std::min(end, str_lower(list).find(w));
                for (const std::string& parent : say_split(list.substr(0, end))) {
                    const size_t lt = parent.find('<');
                    relations_.push_back({"n" + std::to_string(class_of(std::string_view(parent).substr(0, lt), no)) + (how == "extends" ? " <|-- n" : " <|.. n") + std::to_string(c), no});
                }
                tail = say_trim(list.substr(std::min(end, list.size())));
            }
            if (!body.empty()) member(classes_[static_cast<size_t>(c)], body, no);
            if (block && !closed) {
                int depth = 0;
                size_t j = k + 1;
                for (; j < ls.size(); ++j) {
                    const std::string_view m = say_trim(ls[j].text);
                    if (m == "}" && depth == 0) break;
                    if (m.ends_with('{')) ++depth;  // (a JSON's own)
                    if (m.starts_with('}')) --depth;
                    if (m != "{") member(classes_[static_cast<size_t>(c)], m, ls[j].no);
                }
                if (j >= ls.size()) return fail("a } is wanted for this");
                k = j;
            }
            continue;
        }
        if (linked) {
            std::string w;
            if (!relation(s, no, &w)) return fail(w);
            Relation r;
            if (read_relation(s, &r))
                if (const auto it = ids_.find(say_unquoted(r.right)); it != ids_.end()) last = it->second;
            continue;
        }
        if (colon != std::string_view::npos) {  // A : +member
            member(classes_[static_cast<size_t>(class_of(s.substr(0, colon), no))], s.substr(colon + 1), no);
            continue;
        }
        return fail("a class, a relation or a member is wanted at \"" + std::string(s.substr(0, 24)) + "\"");
    }
    if (!open_.empty()) return *why = "a } is wanted for this", *at = open_at.back(), false;
    if (classes_.empty()) return *why = "no classes in it", *at = 0, false;
    // Written: each package's classes in it, then the relations and notes.
    auto put = [&](int package) {
        for (size_t c = 0; c < classes_.size(); ++c) {
            const Class& cl = classes_[c];
            if (cl.package != package) continue;
            const std::string id = "n" + std::to_string(c);
            out_.add("class " + id + "[" + say_quoted(cl.label) + "] {", cl.line);
            for (const std::string& n : cl.notes) out_.add("<<" + n + ">>", cl.line);
            // (ruled off by hand: as they are written, not its methods apart)
            const bool ruled = std::ranges::any_of(cl.members, [](const std::string& m) { return m.starts_with("@{ rule }"); });
            for (size_t m = 0; m < cl.members.size(); ++m) {
                std::string said = cl.members[m];
                if (const size_t tag = said.find("method "); ruled && tag < said.find('}')) said.erase(tag, 7);
                out_.add(said, cl.member_lines[m]);
            }
            out_.add("}", cl.line);
            out_.node(id, cl.label, cl.line);
        }
    };
    put(-1);
    std::vector<std::vector<int>> kids(packages_.size() + 1);
    for (size_t g = 0; g < packages_.size(); ++g) kids[static_cast<size_t>(packages_[g].parent + 1)].push_back(static_cast<int>(g));
    std::vector<std::pair<int, size_t>> stack{{-1, 0}};
    while (!stack.empty()) {
        auto& [g, next] = stack.back();
        const std::vector<int>& in = kids[static_cast<size_t>(g + 1)];
        if (next < in.size()) {
            const int c = in[next++];
            out_.add("namespace g" + std::to_string(c) + "[" + say_quoted(packages_[static_cast<size_t>(c)].label) + "] {", packages_[static_cast<size_t>(c)].line);
            stack.push_back({c, 0});
            put(c);
            continue;
        }
        if (g >= 0) out_.add("}", packages_[static_cast<size_t>(g)].line);
        stack.pop_back();
    }
    for (const Said& r : relations_) out_.add(r.text, r.line);
    for (const Note& n : notes_) out_.add(n.of < 0 ? "note " + say_quoted(n.text) : "note for n" + std::to_string(n.of) + " " + say_quoted(n.text), n.line);
    for (size_t c = 0; c < classes_.size(); ++c)
        if (!classes_[c].css.empty()) out_.add("style n" + std::to_string(c) + " " + classes_[c].css, classes_[c].line);
    return true;
}

// ---------------------------------------------------------------- use cases, components, deployments

struct PartKind {
    const char* word;
    const char* shape;
    bool plain;  // (as a box round others: its name alone, not what it is)
};
constexpr PartKind kParts[] = {
    {"actor", "actor", false}, {"person", "person", false}, {"usecase", "ellipse", false}, {"component", "component", false}, {"interface", "interface", false}, {"circle", "interface", false},
    {"node", "cube", false}, {"cloud", "cloud", false}, {"database", "cylinder", false}, {"storage", "stadium", false}, {"artifact", "page", false}, {"file", "page", false},
    {"folder", "folder", true}, {"package", "folder", true}, {"frame", "rect", true}, {"rectangle", "rect", true}, {"agent", "rect", false}, {"card", "rounded", true}, {"queue", "queue", false},
    {"stack", "st-rect", false}, {"collections", "st-rect", false}, {"boundary", "boundary", false}, {"control", "control", false}, {"entity", "entity", false}, {"hexagon", "hex", false},
    {"process", "step", false}, {"label", "text", false}, {"action", "rounded", false}, {"port", "sm-circ", false}, {"portin", "sm-circ", false}, {"portout", "sm-circ", false}, {"participant", "rect", false},
    {"class", "rect", false}, {"object", "rect", false}, {"abstract", "rect", false}, {"enum", "rect", false}};
const PartKind* part_kind(std::string_view word) {
    for (const PartKind& k : kParts)
        if (word == k.word) return &k;
    return nullptr;
}

class Parts {
public:
    explicit Parts(PumlSource& p) : out_(*p.out), lines_(p.lines) {}
    bool read(std::string* why, u32* at);

private:
    int end(std::string_view s, u32 line);  // a relation's end: a node, or a subgraph

    SaySource& out_;
    const std::vector<SayLine>& lines_;
    SayFlow flow_;
    std::vector<int> open_;
    std::map<int, std::string> held_;  // (each subgraph's kind, for one that turns out to hold nothing)
};

int Parts::end(std::string_view s, u32 line) {
    Named n;
    if (!read_named(s, &n)) return INT32_MIN;
    if (const int g = flow_.find_group(n.key); g >= 0) return SayFlow::of_group(g);
    const bool known = flow_.find(n.key) >= 0;
    const int k = flow_.node(n.key, line);
    SayFlow::Node& nd = flow_.nodes[static_cast<size_t>(k)];
    if (!known) {
        nd.label = puml_text(n.label);
        nd.group = open_.empty() ? -1 : open_.back();
        nd.shape = n.bracket == "[" ? "component" : n.bracket == "(" ? "ellipse" : n.bracket == ":" ? "actor" : n.bracket == "()" ? "interface" : "rounded";
        for (const std::string& st : n.stereotypes) nd.label = "«" + st + "»\n" + nd.label;
    }
    if (!n.css.empty()) nd.css = n.css;
    return k;
}

bool Parts::read(std::string* why, u32* at) {
    int last = -1;
    std::vector<u32> open_at;
    for (size_t k = 0; k < lines_.size(); ++k) {
        const u32 no = lines_[k].no;
        const std::string joined = whole(lines_, &k);
        std::string_view s = joined;
        auto fail = [&](const std::string& w) { return *why = w, *at = no, false; };
        std::string word;
        const std::string_view rest = say_word(s, &word);
        const int parent = open_.empty() ? -1 : open_.back();
        if (s == "}") {
            if (open_.empty()) return fail("a } with nothing to end");
            open_.pop_back(), open_at.pop_back();
            continue;
        }
        const size_t colon = puml_colon(s);
        if (word == "note") {
            const NoteHead h = note_head(colon == std::string_view::npos ? rest : say_trim(s.substr(4, colon - 4)));
            const std::string text = !h.text.empty() ? h.text : colon == std::string_view::npos ? puml_block(lines_, &k, "end note") : std::string(say_trim(s.substr(colon + 1)));
            if (h.on_link) {
                out_.left_out(no, "a note on an arrow is not drawn");
                continue;
            }
            const int n = flow_.node(h.as.empty() ? "note@" + std::to_string(no) : h.as, no);
            int of = -1;
            if (h.as.empty()) of = h.of.empty() ? last : end(h.of, no);
            if (of == INT32_MIN) return fail("a note beside what?");
            SayFlow::Node& nd = flow_.nodes[static_cast<size_t>(n)];
            nd.shape = "note", nd.label = puml_text(text), nd.left = h.side == "left", nd.group = parent;
            if (h.as.empty() && (of >= 0 || !h.of.empty())) (of >= 0 ? nd.beside : nd.beside_group) = of >= 0 ? of : -of - 1;
            continue;
        }
        if (word == "together" && s.ends_with('{')) {
            open_.push_back(parent), open_at.push_back(no);
            continue;
        }
        const PartKind* kind = part_kind(word);
        PumlArrow arrow;
        const bool linked = puml_arrow(s.substr(0, colon), &arrow);
        if (linked && !(kind && !rest.empty() && arrow.from == 0)) {
            Relation r;
            std::string_view rs = s;
            if (!read_relation(rs, &r)) return fail("something is wanted at each end of the arrow");
            const int a = end(r.left, no), b = end(r.right, no);
            if (a == INT32_MIN || b == INT32_MIN) return fail("something is wanted at each end of the arrow");
            // A note's line: the note goes beside it (the first), or is joined to it.
            bool beside = false;
            for (const auto& [n, x] : {std::pair{a, b}, std::pair{b, a}}) {
                if (n < 0 || flow_.nodes[static_cast<size_t>(n)].shape != "note") continue;
                SayFlow::Node& nd = flow_.nodes[static_cast<size_t>(n)];
                if (nd.beside >= 0 || nd.beside_group >= 0) break;
                (x >= 0 ? nd.beside : nd.beside_group) = x >= 0 ? x : -x - 1;
                beside = true;
                break;
            }
            if (beside) continue;
            SayFlow::Edge e;
            e.from = a, e.to = b, e.at = no, e.label = r.label, e.word_from = r.card_left, e.word_to = r.card_right;
            const char *ha = puml_head(r.arrow.left), *hb = puml_head(r.arrow.right);
            for (const auto& [h, m] : {std::pair{ha, r.arrow.left}, std::pair{hb, r.arrow.right}})
                if (!h) out_.left_out(no, "an arrow's end \"" + m + "\" is not drawn");
            e.head_from = ha ? ha : "none", e.head_to = hb ? hb : "none";
            e.line = r.arrow.body == '~' ? '.' : r.arrow.body;
            if (!r.arrow.style.empty()) {
                char l = e.line;
                e.css = puml_line_css(r.arrow.style, &l);
                e.line = l;
            }
            e.up = r.arrow.way == 'u';
            // (after the right end: #line:red;line.bold)
            if (e.line != '~' || (a >= 0 && b >= 0)) flow_.edge(std::move(e));
            last = b;
            continue;
        }
        // Something declared.
        std::string_view head = kind ? rest : s;
        if (!kind && !(s.starts_with('[') || s.starts_with('(') || s.starts_with(':'))) {
            if (colon != std::string_view::npos && flow_.find(say_unquoted(s.substr(0, colon))) >= 0) {  // X : what it says
                flow_.nodes[static_cast<size_t>(flow_.find(say_unquoted(s.substr(0, colon))))].label += "\n" + puml_text(say_trim(s.substr(colon + 1)));
                continue;
            }
            return fail("something to draw, or an arrow, is wanted at \"" + std::string(s.substr(0, 24)) + "\"");
        }
        if (word == "abstract") say_word(head, &word), head = word == "class" ? say_trim(head.substr(5)) : head;
        const bool block = head.ends_with('{');
        if (block) head = say_trim(head.substr(0, head.size() - 1));
        std::string more;
        bool lines = false;
        if (!block && head.ends_with('[') ) {  // component X [ several lines ]
            lines = true, head = say_trim(head.substr(0, head.size() - 1));
            for (++k; k < lines_.size() && say_trim(lines_[k].text) != "]"; ++k) {
                const std::string_view t = say_trim(lines_[k].text);
                if (t.find_first_not_of("-=._") != std::string_view::npos) more += (more.empty() ? "" : "\n") + puml_text(t);
            }
            if (k >= lines_.size()) return fail("a ] is wanted for this");
        }
        Named n;
        if (!read_named(head, &n)) {
            if (!block) return fail("a name is wanted after " + word);
            n.key = "group@" + std::to_string(no);
        }
        if (n.tail.starts_with('[') && n.tail.ends_with(']')) more = puml_text(say_trim(std::string_view(n.tail).substr(1, n.tail.size() - 2))), lines = true;
        std::string label = lines && !more.empty() ? more : puml_text(n.label);
        // (what --, == or .. rules off in a long name: lines all the same)
        for (const char* rule : {"\n--\n", "\n==\n", "\n..\n"})
            for (size_t p; (p = label.find(rule)) != std::string::npos;) label.replace(p, 4, "\n");
        for (const std::string& st : n.stereotypes) label = "«" + st + "»\n" + label;
        if (block) {
            if (flow_.find(n.key) >= 0) return fail("two things are called " + n.key);
            if (kind && !kind->plain) label = "«" + word + "»" + (label.empty() ? "" : " " + label);
            const int g = flow_.group(n.key, label, parent, no);
            if (!n.css.empty()) flow_.groups[static_cast<size_t>(g)].css = n.css;
            held_[g] = kind ? kind->shape : "rect";
            open_.push_back(g), open_at.push_back(no);
            continue;
        }
        const int x = flow_.node(n.key, no);
        SayFlow::Node& nd = flow_.nodes[static_cast<size_t>(x)];
        nd.label = label, nd.line = no;
        nd.shape = kind ? kind->shape : n.bracket == "[" ? "component" : n.bracket == "(" ? "ellipse" : n.bracket == ":" ? "actor" : "interface";
        if (!n.css.empty()) nd.css = n.css;
        if (nd.group < 0) nd.group = parent;
        last = x;
    }
    if (!open_.empty()) return *why = "a } is wanted for this", *at = open_at.back(), false;
    if (flow_.nodes.empty() && flow_.groups.empty()) return *why = "nothing in it", *at = 0, false;
    flow_.boxed([&](int g) { return held_[g]; });
    flow_.write(&out_);
    return true;
}

}  // namespace

bool puml_class(PumlSource& p, std::string* why, u32* at) { return Classes(p).read(why, at); }
bool puml_parts(PumlSource& p, std::string* why, u32* at) { return Parts(p).read(why, at); }

}  // namespace blit
