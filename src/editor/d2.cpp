// D2 diagrams (diagramlang.hpp): the maps of its text (d2.hpp) made into
// things, connections and what is set of them, then said as Mermaid: a
// flowchart, or a sequence diagram where one is asked for. Its layers,
// scenarios and steps are diagrams of their own.
#include "d2.hpp"

#include <algorithm>
#include <cctype>
#include <cstdlib>
#include <map>
#include <set>

#include "diagramsay.hpp"
#include "strutil.hpp"

namespace blit {

namespace {

struct Attr {
    std::string text, language;
    u32 line = 0;
};
using Attrs = std::map<std::string, Attr>;  // ("shape", "style.fill", "target-arrowhead.shape")

struct Thing {
    std::string key;
    int parent = -1;
    u32 line = 0;
    Attrs attrs;
    std::vector<std::string> classes;
    std::vector<int> kids;
    std::vector<const D2Map*> maps;  // what was said in it (a sequence diagram is read from them again, in order)
    bool gone = false;
};
struct Link {
    int from = 0, to = 0;
    std::string arrow;
    u32 line = 0;
    Attrs attrs;
    std::vector<std::string> classes;
    bool gone = false;
};

bool reserved(const std::string& w) {
    static const std::set<std::string> kWords = {"label", "shape", "style", "near", "direction", "tooltip", "link", "icon", "width", "height", "top", "left", "constraint", "class", "source-arrowhead", "target-arrowhead",
                                                 "grid-rows", "grid-columns", "grid-gap", "vertical-gap", "horizontal-gap", "classes", "vars", "layers", "scenarios", "steps", "desc"};
    return kWords.contains(w);
}

// Markdown as a label has it: headings and **words** bold, bullets, no
// other marks.
std::string from_markdown(const std::string& s) {
    std::string out;
    for (const SayLine& l : say_lines(s)) {
        std::string t(say_trim(l.text));
        bool head = false;
        if (const size_t h = t.find_first_not_of('#'); h != std::string::npos && h > 0 && h < 7 && t[h] == ' ') t = std::string(say_trim(std::string_view(t).substr(h))), head = true;
        if (t.starts_with("- ") || t.starts_with("* ")) t = "\xE2\x80\xA2 " + t.substr(2);
        std::string line;
        for (size_t i = 0; i < t.size(); ++i) {
            if (t[i] == '`') continue;
            if (t.compare(i, 2, "**") == 0 || t.compare(i, 2, "__") == 0) {
                if (!head) line += '\x02';
                ++i;
                continue;
            }
            if (t[i] == '[')  // [words](a link)
                if (const size_t e = t.find("](", i); e != std::string::npos && t.find(')', e) != std::string::npos) {
                    line += t.substr(i + 1, e - i - 1), i = t.find(')', e);
                    continue;
                }
            if (t[i] == '*' && ((i + 1 < t.size() && t[i + 1] != ' ') || (i > 0 && t[i - 1] != ' '))) {
                line += '\x03';
                continue;
            }
            line += t[i];
        }
        if (head) line = "\x02" + line + "\x02";
        out += (out.empty() ? "" : "\n") + line;
    }
    return out;
}

class Board {
public:
    Board() { things_.push_back({}); }
    bool read(const D2Map& m);
    void write(std::vector<DiagramSaid>* out, const std::string& name, int depth);

    std::string why;
    u32 at = 0;

private:
    bool fail(u32 line, const std::string& w) {
        if (why.empty()) why = w, at = line;
        return false;
    }
    void leave(u32 line, const std::string& what) {  // (once in all the boards that build on this one)
        if (said_.insert({line, what}).second) notes_.push_back({line, what});
    }
    void variables(const D2Map& m, const std::string& before);
    std::string filled(const std::string& s, u32 line);
    bool into(int thing, const D2Map& m);
    bool classes(const D2Map& m);
    int child(int of, const D2Word& w, u32 line);
    int descend(int from, const D2Path& p, u32 line);
    bool set(int thing, const D2Path& p, const D2Value& v, u32 line);
    void attr(Attrs* a, std::vector<std::string>* classes, const std::string& key, const D2Value& v, u32 line);
    void take(Attrs* a, std::vector<std::string>* classes, const D2Map& m, const std::string& before);
    bool connect(int scope, const D2Entry& e);

    static std::string get(const Attrs& a, const std::string& key) {
        const auto it = a.find(key);
        return it == a.end() ? std::string() : it->second.text;
    }
    Attrs whole(const Attrs& own, const std::vector<std::string>& classes) const {
        Attrs a = own;
        for (size_t k = classes.size(); k-- > 0;)
            if (const auto it = classes_.find(classes[k]); it != classes_.end()) a.insert(it->second.begin(), it->second.end());
        return a;
    }
    std::string label_of(const Attrs& a, const std::string& otherwise);
    std::string css_of(const Attrs& a, bool link, char* line);
    void not_drawn(const Attrs& a, bool root);
    bool table(int thing, const Attrs& a) const {
        const std::string s = str_lower(get(a, "shape"));
        return thing > 0 && (s == "sql_table" || s == "class");
    }
    std::string rows(int thing, const Attrs& a);
    DiagramSaid flowchart(const std::string& name, std::vector<std::pair<int, std::string>>* sequences);
    DiagramSaid sequence(const std::vector<const D2Map*>& maps, const std::string& name, const std::string& title);
    void finish(SaySource* out) {
        for (const auto& [line, what] : notes_) out->left_out(line, what);
        notes_.clear();
    }

    std::vector<Thing> things_;  // (0: the diagram itself)
    std::vector<Link> links_;
    std::map<std::string, std::string> vars_;
    std::map<std::string, std::shared_ptr<D2Map>> var_maps_;
    std::map<std::string, Attrs> classes_;
    std::set<std::pair<u32, std::string>> said_;
    std::vector<std::pair<u32, std::string>> notes_;
    std::set<const D2Map*> built_on_;  // (maps whose own boards are not this one's)
};

std::string joined(const D2Path& p, size_t from = 0) {
    std::string s;
    for (size_t k = from; k < p.size(); ++k) s += (k > from ? "." : "") + str_lower(p[k].text);
    return s;
}

void Board::variables(const D2Map& m, const std::string& before) {
    for (const D2Entry& e : m.entries) {
        if (e.path.empty() || !e.ends.empty()) continue;
        std::string key = before;
        for (const D2Word& w : e.path) key += (key.empty() ? "" : ".") + w.text;
        if (key == "d2-config" || key.starts_with("d2-config.")) {
            leave(e.line, "d2-config is not followed (the colours and the layout are blit's)");
            continue;
        }
        if (e.value.kind == D2Value::kText || e.value.kind == D2Value::kBlock) vars_[key] = filled(e.value.text, e.line);
        if (e.value.map) var_maps_[key] = e.value.map, variables(*e.value.map, key);
    }
}

// Its ${name}s replaced.
std::string Board::filled(const std::string& s, u32 line) {
    std::string out;
    for (size_t i = 0; i < s.size(); ++i) {
        if (s.compare(i, 2, "${") != 0) {
            out += s[i];
            continue;
        }
        const size_t e = s.find('}', i);
        if (e == std::string::npos) return out + s.substr(i);
        const std::string name(say_trim(std::string_view(s).substr(i + 2, e - i - 2)));
        const auto it = vars_.find(name);
        if (it == vars_.end()) fail(line, "no variable is called " + name);
        else out += it->second;
        i = e;
    }
    return out;
}

int Board::child(int of, const D2Word& w, u32 line) {
    const std::string low = str_lower(w.text);
    for (const int k : things_[static_cast<size_t>(of)].kids)
        if (str_lower(things_[static_cast<size_t>(k)].key) == low && !things_[static_cast<size_t>(k)].gone) return k;
    const int k = static_cast<int>(things_.size());
    Thing t;
    t.key = w.text, t.parent = of, t.line = line;
    things_.push_back(std::move(t));
    things_[static_cast<size_t>(of)].kids.push_back(k);
    return k;
}

int Board::descend(int from, const D2Path& p, u32 line) {
    for (const D2Word& w : p) {
        if (!w.quoted && w.text == "_") {
            from = std::max(0, things_[static_cast<size_t>(from)].parent);
            continue;
        }
        if (!w.quoted && w.text.find('*') != std::string::npos) return leave(line, "a glob (*) is not followed"), -1;
        if (!w.quoted && reserved(str_lower(w.text))) return fail(line, "\"" + w.text + "\" is a word of D2's own: in quotes, it is a name"), -1;
        from = child(from, w, line);
    }
    return from;
}

void Board::attr(Attrs* a, std::vector<std::string>* classes, const std::string& key, const D2Value& v, u32 line) {
    if (key == "class") {
        if (v.kind == D2Value::kList) classes->insert(classes->end(), v.list.begin(), v.list.end());
        else if (v.kind == D2Value::kText) classes->push_back(filled(v.text, line));
        return;
    }
    if (v.kind == D2Value::kNull) {
        std::erase_if(*a, [&](const auto& kv) { return kv.first == key || kv.first.starts_with(key + "."); });
    } else if (v.kind == D2Value::kText || v.kind == D2Value::kBlock) {
        const std::string to = key.ends_with("-arrowhead") ? key + ".label" : key;
        (*a)[to] = {filled(v.text, line), v.language, line};
    } else if (v.kind == D2Value::kList) {
        std::string all;
        for (const std::string& s : v.list) all += (all.empty() ? "" : ", ") + s;
        (*a)[key] = {all, {}, line};
    }
    if (v.map) take(a, classes, *v.map, key);
}

void Board::take(Attrs* a, std::vector<std::string>* classes, const D2Map& m, const std::string& before) {
    for (const D2Entry& e : m.entries) {
        if (!e.ends.empty() || e.path.empty()) {
            leave(e.line, e.spread.empty() ? "a connection here is not drawn" : "..." + e.spread + " is not followed here");
            continue;
        }
        attr(a, classes, (before.empty() ? "" : before + ".") + joined(e.path), e.value, e.line);
    }
}

bool Board::classes(const D2Map& m) {
    for (const D2Entry& e : m.entries) {
        if (e.path.empty()) continue;
        std::vector<std::string> none;
        Attrs& a = classes_[e.path[0].text];
        if (e.path.size() > 1) attr(&a, &none, joined(e.path, 1), e.value, e.line);
        else if (e.value.map) take(&a, &none, *e.value.map, {});
    }
    return true;
}

bool Board::set(int thing, const D2Path& p, const D2Value& v, u32 line) {
    for (size_t k = 0; k < p.size(); ++k) {
        const D2Word& w = p[k];
        const std::string low = str_lower(w.text);
        if (!w.quoted) {
            if (w.text == "_") {
                thing = std::max(0, things_[static_cast<size_t>(thing)].parent);
                continue;
            }
            if (w.text.starts_with('&') || w.text.starts_with("!&")) return leave(line, "a glob's filter (&) is not followed"), true;
            if (w.text.find('*') != std::string::npos) return leave(line, "a glob (*) is not followed"), true;
            if (reserved(low)) {
                if (low == "vars" || low == "layers" || low == "scenarios" || low == "steps") return true;  // (read apart)
                if (low == "classes") {
                    if (thing == 0 && k + 1 < p.size()) {
                        std::vector<std::string> none;
                        Attrs& a = classes_[p[k + 1].text];
                        if (k + 2 < p.size()) attr(&a, &none, joined(p, k + 2), v, line);
                        else if (v.map) take(&a, &none, *v.map, {});
                    } else if (v.map) {
                        return classes(*v.map);
                    }
                    return true;
                }
                Thing& t = things_[static_cast<size_t>(thing)];
                attr(&t.attrs, &t.classes, joined(p, k), v, line);
                return true;
            }
        }
        thing = child(thing, w, line);
    }
    if (thing == 0) return true;
    if (v.kind == D2Value::kNull) {
        std::vector<int> all{thing};
        for (size_t k = 0; k < all.size(); ++k) {
            Thing& t = things_[static_cast<size_t>(all[k])];
            t.gone = true;
            all.insert(all.end(), t.kids.begin(), t.kids.end());
        }
        return true;
    }
    if (v.kind == D2Value::kText || v.kind == D2Value::kBlock) things_[static_cast<size_t>(thing)].attrs["label"] = {filled(v.text, line), v.language, line};
    if (v.kind == D2Value::kList) leave(line, "a [ ] here is not drawn");
    return !v.map || into(thing, *v.map);
}

bool Board::connect(int scope, const D2Entry& e) {
    scope = descend(scope, e.path, e.line);
    if (scope < 0) return why.empty();
    std::vector<int> ends;
    for (const D2Path& p : e.ends) {
        const int n = descend(scope, p, e.line);
        if (n < 0) return why.empty();
        ends.push_back(n);
    }
    std::vector<size_t> made;
    if (e.index.empty()) {
        for (size_t k = 0; k + 1 < ends.size(); ++k) {
            made.push_back(links_.size());
            links_.push_back({ends[k], ends[k + 1], e.arrows[k], e.line, {}, {}, false});
        }
    } else {
        const int nth = e.index == "*" ? -1 : std::atoi(e.index.c_str());
        int seen = 0;
        for (size_t k = 0; k < links_.size(); ++k)
            if (links_[k].from == ends[0] && links_[k].to == ends[1] && links_[k].arrow == e.arrows[0] && (nth < 0 || seen++ == nth)) made.push_back(k);
        if (made.empty()) return fail(e.line, "there is no such connection yet");
    }
    for (const size_t k : made) {
        Link& l = links_[k];
        if (!e.after.empty()) {
            attr(&l.attrs, &l.classes, joined(e.after), e.value, e.line);
        } else if (e.value.kind == D2Value::kNull) {
            l.gone = true;
        } else {
            if (e.value.kind == D2Value::kText || e.value.kind == D2Value::kBlock) l.attrs["label"] = {filled(e.value.text, e.line), e.value.language, e.line};
            if (e.value.map) take(&l.attrs, &l.classes, *e.value.map, {});
        }
    }
    return why.empty();
}

bool Board::into(int thing, const D2Map& m) {
    things_[static_cast<size_t>(thing)].maps.push_back(&m);
    for (const D2Entry& e : m.entries) {
        if (!e.spread.empty()) {
            if (e.spread.starts_with("${") && e.spread.ends_with('}')) {
                const std::string name(say_trim(std::string_view(e.spread).substr(2, e.spread.size() - 3)));
                const auto it = var_maps_.find(name);
                if (it == var_maps_.end()) return fail(e.line, "no map of variables is called " + name);
                const std::shared_ptr<D2Map> held = it->second;
                if (held.get() == &m || !into(thing, *held)) return fail(e.line, "..." + e.spread + " is within itself");
                continue;
            }
            leave(e.line, "..." + e.spread + " is not followed (no other file is read)");
            continue;
        }
        if (things_.size() > 5000 || links_.size() > 10000) return fail(e.line, "too much to draw");
        if (!e.ends.empty()) {
            if (!connect(thing, e)) return false;
            continue;
        }
        if (e.value.kind == D2Value::kText && !e.value.quoted && e.value.text.starts_with('@')) {
            leave(e.line, e.value.text + " is not followed (no other file is read)");
            if (!e.path.empty() && !set(thing, e.path, {}, e.line)) return false;
            continue;
        }
        if (!set(thing, e.path, e.value, e.line) || !why.empty()) return false;
    }
    return why.empty();
}

bool Board::read(const D2Map& m) {
    for (const D2Entry& e : m.entries)
        if (!e.path.empty() && e.ends.empty() && !e.path[0].quoted && str_lower(e.path[0].text) == "vars") {
            D2Entry in = e;
            in.path.erase(in.path.begin());
            if (!in.path.empty()) {
                D2Map one;
                one.entries.push_back(std::move(in));
                variables(one, {});
            } else if (e.value.map) {
                variables(*e.value.map, {});
            }
        }
    return into(0, m);
}

// ---------------------------------------------------------------- as Mermaid

std::string Board::label_of(const Attrs& a, const std::string& otherwise) {
    const auto it = a.find("label");
    if (it == a.end()) return otherwise;
    const std::string lang = str_lower(it->second.language);
    if (lang == "latex" || lang == "tex") leave(it->second.line, "LaTeX is shown as it is written");
    std::string s = lang == "md" || lang == "markdown" ? from_markdown(it->second.text) : it->second.text;
    if (get(a, "style.bold") == "true" && !s.empty()) s = "\x02" + s + "\x02";
    if (get(a, "style.italic") == "true" && !s.empty()) s = "\x03" + s + "\x03";
    return s;
}

std::string Board::css_of(const Attrs& a, bool link, char* line) {
    std::string css;
    auto add = [&](const std::string& s) { css += (css.empty() ? "" : ",") + s; };
    auto colour = [&](const char* key, const char* as) {
        const auto it = a.find(key);
        if (it == a.end()) return;
        const std::string c = str_lower(say_trim(it->second.text));
        if (c.find("gradient") != std::string::npos || c.find_first_of(",;: ()") != std::string::npos) return leave(it->second.line, "a gradient is not drawn");
        add(std::string(as) + ":" + (c == "transparent" ? "none" : c));
    };
    if (!link) colour("style.fill", "fill");
    colour("style.stroke", "stroke");
    colour("style.font-color", "color");
    if (const std::string w = get(a, "style.stroke-width"); !w.empty() && w.find_first_not_of("0123456789.") == std::string::npos) add("stroke-width:" + w + "px");
    if (const std::string d = get(a, "style.stroke-dash"); !d.empty() && d != "0" && d.find_first_not_of("0123456789.") == std::string::npos) {
        if (line) *line = '.';
        else add("stroke-dasharray:" + d + " " + d);
    }
    return css;
}

// What is set and not drawn, said by its name.
void Board::not_drawn(const Attrs& a, bool root) {
    static const std::set<std::string> kStyles = {"fill", "stroke", "stroke-width", "stroke-dash", "font-color", "bold", "italic", "multiple", "3d", "double-border", "border-radius", "filled"};
    for (const auto& [key, v] : a) {
        if (key == "icon" || key == "tooltip" || key == "link" || key.starts_with("icon.") || key.starts_with("tooltip.")) leave(v.line, "a" + std::string(key[0] == 'i' ? "n " : " ") + key.substr(0, key.find('.')) + " is not drawn");
        else if (key == "width" || key == "height" || key == "top" || key == "left") leave(v.line, key + " is not followed (sizes and places are blit's)");
        else if (key.starts_with("grid-") || key == "vertical-gap" || key == "horizontal-gap") leave(v.line, "a grid is not drawn (laid out like any other container)");
        else if (key == "label.near" || (key == "near" && !root)) leave(v.line, "near is not followed");
        else if (const size_t s = key.find("style."); s != std::string::npos && !kStyles.contains(key.substr(s + 6))) {
            if (v.text != "false" && v.text != "0") leave(v.line, key.substr(s) + " is not drawn");
        }
    }
}

// A table's or a class's lines, its cells apart by tabs.
std::string Board::rows(int thing, const Attrs& a) {
    const bool sql = str_lower(get(a, "shape")) == "sql_table";
    std::string first, second;
    for (const int k : things_[static_cast<size_t>(thing)].kids) {
        const Thing& t = things_[static_cast<size_t>(k)];
        if (t.gone) continue;
        const std::string type = get(t.attrs, "label");
        if (sql) {
            std::string keys;
            for (const std::string& c : say_split(get(t.attrs, "constraint"))) {
                const std::string l = str_lower(c);
                keys += (keys.empty() ? "" : ", ") + (l == "primary_key" ? "PK" : l == "foreign_key" ? "FK" : l == "unique" ? "UNQ" : c);
            }
            first += "\n" + t.key + (type.empty() && keys.empty() ? "" : "\t" + type) + (keys.empty() ? "" : "\t" + keys);
            continue;
        }
        const bool method = t.key.find('(') != std::string::npos;
        const bool marked = !t.key.empty() && std::string_view("+-#~").find(t.key[0]) != std::string_view::npos;
        (method ? second : first) += "\n" + std::string(marked ? "" : "+") + t.key + (type.empty() ? (method ? "\tvoid" : "") : "\t" + type);
    }
    return (first.empty() && second.empty() ? "" : "\n---" + first) + (second.empty() || first.empty() ? "" : "\n---") + second;
}

DiagramSaid Board::flowchart(const std::string& name, std::vector<std::pair<int, std::string>>* sequences) {
    static const std::map<std::string, std::string> kShapes = {
        {"rectangle", "rect"}, {"square", "rect"}, {"page", "page"}, {"parallelogram", "lean-r"}, {"document", "document"}, {"cylinder", "cylinder"}, {"queue", "queue"}, {"package", "package"}, {"step", "step"},
        {"callout", "callout"}, {"stored_data", "stored-data"}, {"person", "person"}, {"c4-person", "person"}, {"diamond", "diamond"}, {"oval", "ellipse"}, {"circle", "circle"}, {"hexagon", "hexagon"},
        {"cloud", "cloud"}, {"text", "text"}, {"code", "rect"}, {"class", "table"}, {"sql_table", "table"}, {"sequence_diagram", "rect"}, {"hierarchy", "rect"}};
    static const std::map<std::string, std::string> kWays = {{"up", "BT"}, {"down", "TD"}, {"left", "RL"}, {"right", "LR"}};
    const Attrs& root = things_[0].attrs;
    SayFlow flow;
    if (const std::string d = str_lower(get(root, "direction")); !d.empty()) {
        if (const auto it = kWays.find(d); it != kWays.end()) flow.dir = it->second;
        else fail(root.at("direction").line, "direction is up, down, left or right");
    }
    SaySource out("flowchart " + flow.dir);
    out.name = name;
    for (const auto& [key, v] : root)
        if (key.starts_with("style.")) leave(v.line, "the whole diagram's " + key + " is not drawn");
    // What each thing is drawn as: a node or a subgraph; or, in a table or a
    // sequence diagram, a part of that.
    std::vector<int> ends(things_.size(), INT32_MIN), part_of(things_.size(), -1);
    for (size_t k = 1; k < things_.size(); ++k) {
        const Thing& t = things_[k];
        if (t.gone) continue;
        const size_t up = static_cast<size_t>(t.parent);
        if (part_of[up] >= 0) {
            part_of[k] = part_of[up], ends[k] = ends[up];
            continue;
        }
        if (t.parent > 0 && ends[up] == INT32_MIN) continue;  // (in what is gone)
        for (const std::string& c : t.classes)
            if (!classes_.contains(c)) leave(t.line, "no class is called " + c);
        const Attrs a = whole(t.attrs, t.classes);
        not_drawn(a, t.parent == 0);
        const int group = t.parent == 0 ? -1 : -ends[up] - 1;
        const std::string shape = str_lower(get(a, "shape"));
        const bool is_table = table(static_cast<int>(k), a), sequence = shape == "sequence_diagram";
        const bool holds = std::ranges::any_of(t.kids, [&](int c) { return !things_[static_cast<size_t>(c)].gone; });
        const std::string label = label_of(a, t.key);
        const auto near = a.find("near");
        if (near != a.end() && t.parent == 0) {
            const bool linked = holds || std::ranges::any_of(links_, [&](const Link& l) { return l.from == static_cast<int>(k) || l.to == static_cast<int>(k); });
            if (!linked && near->second.text == "top-center" && out.title.empty()) {  // (a title, as D2 has one)
                out.title = label;
                for (const char mark : {'\x02', '\x03'}) std::erase(out.title, mark);
                continue;
            }
            leave(near->second.line, "near is not followed (but for a title's top-center)");
        }
        if (holds && !is_table && !sequence) {
            const int g = flow.group("\x01" + std::to_string(k), label, group, t.line);
            SayFlow::Group& gr = flow.groups[static_cast<size_t>(g)];
            gr.css = css_of(a, false, nullptr);
            if (const auto it = kWays.find(str_lower(get(a, "direction"))); it != kWays.end()) gr.dir = it->second;
            if (!shape.empty() && shape != "rectangle" && shape != "square") leave(a.at("shape").line, "a container is drawn as a box, not as " + std::string(shape == "oval" ? "an " : "a ") + shape);
            ends[k] = SayFlow::of_group(g);
            continue;
        }
        const int n = flow.node("\x01" + std::to_string(k), t.line);
        ends[k] = n;
        SayFlow::Node& nd = flow.nodes[static_cast<size_t>(n)];
        nd.label = label, nd.group = group, nd.css = css_of(a, false, nullptr);
        const std::string language = a.contains("label") ? str_lower(a.at("label").language) : std::string();
        if (shape.empty()) {
            nd.shape = language == "md" || language == "markdown" ? "text" : "rect";
        } else if (const auto it = kShapes.find(shape); it != kShapes.end()) {
            nd.shape = it->second;
        } else if (shape == "image") {
            nd.shape = "text", leave(a.at("shape").line, "an image is not drawn (its name is)");
        } else {
            fail(a.at("shape").line, "D2 has no shape called " + shape);
        }
        const bool plain = nd.shape == "rect";
        auto on = [&](const char* key) {
            const std::string v = get(a, key);
            return !v.empty() && v != "false" && v != "0";
        };
        if (plain && on("style.multiple")) nd.shape = "st-rect";
        else if (plain && on("style.3d")) nd.shape = "cube";
        else if (plain && on("style.border-radius")) nd.shape = "rounded";
        else if (nd.shape == "circle" && on("style.double-border")) nd.shape = "dbl-circ";
        if (is_table) {
            nd.about = label, nd.label = label + rows(static_cast<int>(k), a);
            part_of[k] = static_cast<int>(k);
        } else if (sequence) {
            part_of[k] = static_cast<int>(k);
            if (holds) {
                nd.shape = "fr-rect";
                sequences->push_back({static_cast<int>(k), label});
            }
        }
    }
    for (const Link& l : links_) {
        const size_t a = static_cast<size_t>(l.from), b = static_cast<size_t>(l.to);
        if (l.gone || ends[a] == INT32_MIN || ends[b] == INT32_MIN) continue;
        if (part_of[a] >= 0 && part_of[a] == part_of[b] && things_[static_cast<size_t>(part_of[a])].attrs.contains("shape") && !table(part_of[a], things_[static_cast<size_t>(part_of[a])].attrs)) continue;  // (a message of the sequence diagram's)
        auto within = [&](size_t in, size_t of) {
            for (int up = things_[in].parent; up > 0; up = things_[static_cast<size_t>(up)].parent)
                if (static_cast<size_t>(up) == of) return true;
            return false;
        };
        if ((ends[b] < 0 && within(a, b)) || (ends[a] < 0 && within(b, a)) || (ends[a] < 0 && a == b)) {
            leave(l.line, "a connection between a container and what is in it is not drawn");
            continue;
        }
        const Attrs at_ = whole(l.attrs, l.classes);
        not_drawn(at_, false);
        SayFlow::Edge e;
        e.from = ends[a], e.to = ends[b], e.at = l.line;
        e.label = label_of(at_, {});
        e.css = css_of(at_, true, &e.line);
        auto head = [&](bool there, const std::string& key, std::string* h, std::string* words) {
            *h = there ? "arrow" : "none";
            *words = get(at_, key + ".label");
            const std::string s = str_lower(get(at_, key + ".shape")), filled = get(at_, key + ".style.filled");
            if (!there || (s.empty() && filled.empty())) return;
            const bool full = filled == "true";
            if (s == "arrow") *h = "arrow";
            else if (s == "triangle" || s.empty()) *h = filled == "false" ? "triangle" : "arrow";
            else if (s == "diamond") *h = full ? "diamond" : "hollow-diamond";
            else if (s == "circle") *h = full ? "circle" : "ring";
            else if (s == "box") *h = full ? "box" : "hollow-box";
            else if (s == "cross") *h = "cross";
            else if (s == "cf-one") *h = "zero-or-one";
            else if (s == "cf-one-required") *h = "one";
            else if (s == "cf-many") *h = "zero-or-more";
            else if (s == "cf-many-required") *h = "one-or-more";
            else fail(at_.at(key + ".shape").line, "D2 has no arrowhead called " + s);
        };
        head(l.arrow.starts_with('<'), "source-arrowhead", &e.head_from, &e.word_from);
        head(l.arrow.ends_with('>'), "target-arrowhead", &e.head_to, &e.word_to);
        // (a table's column at an end: its name there)
        auto column = [&](size_t end, std::string* words) {
            if (part_of[end] >= 0 && static_cast<size_t>(part_of[end]) != end && words->empty() && things_[end].parent == part_of[end]) *words = things_[end].key;
        };
        column(a, &e.word_from), column(b, &e.word_to);
        flow.edge(std::move(e));
    }
    if (!why.empty()) return say_failed(at, why);
    if (flow.nodes.empty() && flow.groups.empty()) return say_failed(0, "nothing in it");
    flow.write(&out);
    finish(&out);
    return out.done();
}

// Whether a map has a connection in it, at any depth.
bool connected(const D2Map& m) {
    std::vector<const D2Map*> all{&m};
    for (size_t k = 0; k < all.size(); ++k)
        for (const D2Entry& e : all[k]->entries) {
            if (!e.ends.empty()) return true;
            if (e.value.map) all.push_back(e.value.map.get());
        }
    return false;
}

DiagramSaid Board::sequence(const std::vector<const D2Map*>& maps, const std::string& name, const std::string& title) {
    struct Actor {
        std::string key, label, shape;
        u32 line = 0;
    };
    struct Step {
        enum Kind : u8 { kMessage, kGroup, kEnd, kNote } kind = kMessage;
        int from = 0, to = 0;
        std::vector<std::string> spans{};  // (each span this is said in: "0.t1", at any depth of them)
        std::string text{}, arrow{};
        bool dashed = false;
        u32 line = 0;
    };
    std::vector<Actor> actors;
    std::vector<Step> steps;
    std::set<std::string> ends;  // (keys that are an end of a message: spans, not notes)
    SaySource out("sequenceDiagram");
    out.name = name, out.title = title;

    auto known = [&](const std::string& key) {
        for (size_t k = 0; k < actors.size(); ++k)
            if (str_lower(actors[k].key) == str_lower(key)) return static_cast<int>(k);
        return -1;
    };
    auto actor = [&](const D2Word& w, u32 line) {
        if (const int k = known(w.text); k >= 0) return k;
        actors.push_back({w.text, w.text, {}, line});
        return static_cast<int>(actors.size()) - 1;
    };
    struct Open {
        const D2Map* map;
        size_t next;
        bool group;
    };
    // Every message's ends first, then what is said, in order.
    for (std::vector<const D2Map*> all = maps; !all.empty();) {
        const D2Map* m = all.back();
        all.pop_back();
        for (const D2Entry& e : m->entries) {
            for (const D2Path& p : e.ends)
                for (size_t n = 2; n <= p.size(); ++n) ends.insert(joined(D2Path(p.begin(), p.begin() + static_cast<long>(n))));
            if (e.value.map) all.push_back(e.value.map.get());
        }
    }
    for (const D2Map* first : maps) {
        std::vector<Open> open{{first, 0, false}};
        while (!open.empty()) {
            if (open.back().next >= open.back().map->entries.size()) {
                if (open.back().group) steps.push_back({.kind = Step::kEnd, .line = steps.empty() ? 1 : steps.back().line});
                open.pop_back();
                continue;
            }
            const D2Entry& e = open.back().map->entries[open.back().next++];
            if (!e.ends.empty()) {
                if (!e.path.empty() || !e.index.empty()) {
                    leave(e.line, "a message changed after it is said is not followed");
                    continue;
                }
                Attrs a;
                std::vector<std::string> classes;
                if (e.value.map) take(&a, &classes, *e.value.map, {});
                a = whole(a, classes);
                if (e.value.kind == D2Value::kText || e.value.kind == D2Value::kBlock) a["label"] = {filled(e.value.text, e.line), e.value.language, e.line};
                for (const auto& [key, v] : a)
                    if (key != "label" && key != "style.stroke-dash") leave(v.line, "a message's " + key + " is not drawn");
                for (size_t k = 0; k + 1 < e.ends.size(); ++k) {
                    Step s;
                    s.line = e.line, s.arrow = e.arrows[k], s.text = label_of(a, {}), s.dashed = a.contains("style.stroke-dash") && get(a, "style.stroke-dash") != "0";
                    s.from = actor(e.ends[k][0], e.line), s.to = actor(e.ends[k + 1][0], e.line);
                    for (const auto& [p, who] : {std::pair{&e.ends[k], s.from}, std::pair{&e.ends[k + 1], s.to}})
                        for (size_t n = 2; n <= p->size(); ++n) s.spans.push_back(std::to_string(who) + "." + joined(D2Path(p->begin() + 1, p->begin() + static_cast<long>(n))));
                    steps.push_back(std::move(s));
                }
                continue;
            }
            if (e.path.empty()) continue;
            const D2Word& w = e.path[0];
            if (!w.quoted && reserved(str_lower(w.text))) continue;
            if (!w.quoted && w.text.find('*') != std::string::npos) {
                leave(e.line, "a glob (*) is not followed");
                continue;
            }
            if (e.path.size() == 1 && e.value.map && connected(*e.value.map) && known(w.text) < 0) {
                if (open.size() > 50) return say_failed(e.line, "too many groups in one another");
                const std::string text = e.value.kind == D2Value::kText ? filled(e.value.text, e.line) : w.text;
                steps.push_back({.kind = Step::kGroup, .text = text, .line = e.line});
                open.push_back({e.value.map.get(), 0, true});
                continue;
            }
            const int k = actor(w, e.line);
            auto about = [&](const D2Path& p, size_t from, const D2Value& v, u32 line) {
                if (from >= p.size()) return;
                const std::string key = joined(p, from);
                if (p[from].quoted || !reserved(str_lower(p[from].text))) {
                    if (ends.contains(str_lower(actors[static_cast<size_t>(k)].key) + "." + key)) return;  // (a span)
                    const std::string text = v.kind == D2Value::kText || v.kind == D2Value::kBlock ? filled(v.text, line) : p.back().text;
                    steps.push_back({.kind = Step::kNote, .from = k, .text = str_lower(v.language) == "md" ? from_markdown(text) : text, .line = line});
                } else if (key == "shape") {
                    actors[static_cast<size_t>(k)].shape = str_lower(v.text);
                } else if (key == "label") {
                    actors[static_cast<size_t>(k)].label = filled(v.text, line);
                } else {
                    leave(line, "an actor's " + key + " is not drawn");
                }
            };
            if (e.path.size() > 1) {
                about(e.path, 1, e.value, e.line);
                continue;
            }
            if (e.value.kind == D2Value::kText) actors[static_cast<size_t>(k)].label = filled(e.value.text, e.line);
            if (e.value.map)
                for (const D2Entry& in : e.value.map->entries)
                    if (in.ends.empty()) about(in.path, 0, in.value, in.line);
        }
    }
    if (!why.empty()) return say_failed(at, why);
    if (actors.empty()) return say_failed(0, "nothing in it");
    for (size_t k = 0; k < actors.size(); ++k) {
        const Actor& a = actors[k];
        const std::string id = "p" + std::to_string(k);
        const char* type = a.shape == "cylinder" ? "database" : a.shape == "queue" ? "queue" : nullptr;
        out.add((a.shape == "person" || a.shape == "c4-person" ? "actor " : "participant ") + id + (type ? std::string("@{ \"type\": \"") + type + "\" }" : "") + " as " + say_bare(a.label), a.line);
        out.node(id, a.label, a.line);
    }
    // Each span from its first message to its last.
    std::map<std::string, std::pair<size_t, size_t>> spans;
    for (size_t k = 0; k < steps.size(); ++k)
        for (const std::string& s : steps[k].spans) spans.try_emplace(s, k, k).first->second.second = k;
    for (size_t k = 0; k < steps.size(); ++k) {
        const Step& s = steps[k];
        if (s.kind == Step::kEnd) {
            out.add("end", s.line);
        } else if (s.kind == Step::kGroup) {
            out.add("group " + say_bare(s.text), s.line);
        } else if (s.kind == Step::kNote) {
            out.add("note over p" + std::to_string(s.from) + ": " + say_bare(s.text), s.line);
        } else {
            // (what it is said from has begun; what it is said to begins with it)
            const bool back = s.arrow == "<-";
            const int from = back ? s.to : s.from, to = back ? s.from : s.to;
            std::vector<std::string> before, after;
            for (const auto& [name_, range] : spans) {
                const int who = std::atoi(name_.c_str());
                if (range.first == k && std::ranges::find(s.spans, name_) != s.spans.end()) (who == from && from != to ? before : after).push_back("activate p" + std::to_string(who));
            }
            for (const std::string& b : before) out.add(b, s.line);
            const std::string arrow = s.arrow == "<->" ? (s.dashed ? "<<-->>" : "<<->>") : s.arrow == "--" ? (s.dashed ? "-->" : "->") : (s.dashed ? "-->>" : "->>");
            out.add("p" + std::to_string(from) + arrow + "p" + std::to_string(to) + ": " + say_bare(s.text), s.line);
            for (const std::string& b : after) out.add(b, s.line);
            for (const auto& [name_, range] : spans)
                if (range.second == k) out.add("deactivate p" + std::to_string(std::atoi(name_.c_str())), s.line);
        }
    }
    finish(&out);
    return out.done();
}

void Board::write(std::vector<DiagramSaid>* out, const std::string& name, int depth) {
    const std::vector<const D2Map*> maps = things_[0].maps;
    auto say = [&](DiagramSaid d) {
        if (d.name.empty()) d.name = name;
        out->push_back(std::move(d));
    };
    // The boards this one has: layers on their own, scenarios and steps on top of what they are of.
    struct More {
        const D2Map* map;
        std::string name;
        char kind;
    };
    std::vector<More> more;
    for (const D2Map* m : maps)
        for (const D2Entry& e : m->entries) {
            if (built_on_.contains(m) || e.path.size() != 1 || e.path[0].quoted || !e.ends.empty() || !e.value.map) continue;
            const std::string w = str_lower(e.path[0].text);
            if (w != "layers" && w != "scenarios" && w != "steps") continue;
            for (const D2Entry& b : e.value.map->entries)
                if (b.path.size() == 1 && b.value.map) more.push_back({b.value.map.get(), (name.empty() ? "" : name + " / ") + b.path[0].text, w[0] == 'l' ? 'l' : w[1]});
        }
    const Board base = *this;
    if (things_.size() > 1 || more.empty()) {
        std::vector<std::pair<int, std::string>> sequences;
        if (str_lower(get(things_[0].attrs, "shape")) == "sequence_diagram") say(sequence(maps, name, {}));
        else {
            say(flowchart(name, &sequences));
            for (const auto& [k, label] : sequences) say(sequence(things_[static_cast<size_t>(k)].maps, label, label));
        }
    }
    if (depth >= 5) return;
    Board step = base;
    for (const More& m : more) {
        if (out->size() >= 50) break;
        Board b = m.kind == 't' ? step : base;
        b.said_ = said_, b.notes_.clear();
        if (m.kind == 'l') {
            b.things_.assign(1, {}), b.links_.clear();
        } else {
            const std::vector<const D2Map*>& of = b.things_[0].maps;
            b.built_on_.insert(of.begin(), of.end());
        }
        if (!b.read(*m.map)) {
            DiagramSaid d = say_failed(b.at, b.why);
            d.name = m.name;
            out->push_back(std::move(d));
            continue;
        }
        if (m.kind == 't') step = b;
        b.write(out, m.name, depth + 1);
        said_ = b.said_;
    }
}

}  // namespace

std::vector<DiagramSaid> d2_read(std::string_view source) {
    D2Map m;
    std::string why;
    u32 line = 0;
    if (!d2_parse(source, &m, &why, &line)) return {say_failed(line, why)};
    Board b;
    if (!b.read(m)) return {say_failed(b.at, b.why)};
    std::vector<DiagramSaid> out;
    b.write(&out, {}, 0);
    if (out.empty()) out.push_back(say_failed(0, "nothing in it"));
    return out;
}

}  // namespace blit
