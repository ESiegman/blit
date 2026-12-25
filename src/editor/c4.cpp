// C4 diagrams (people, systems, containers, components, what they are
// deployed on, and the relations between them), written with C4's macros:
// Person(id, "name", "what it is"), System_Boundary(id, "name") { ... },
// Rel(from, to, "does", "over"). Mermaid's own (C4Context, C4Container,
// C4Component, C4Dynamic, C4Deployment) and C4-PlantUML's (!include
// <C4/C4_Container>) are the same macros, read by the one table here and
// drawn as a flowchart (diagramsay.hpp) in C4's own colours: a person dark
// blue, a system, a container and a component each lighter, what is
// outside grey.
#include <algorithm>
#include <cctype>

#include "diagramsay.hpp"
#include "strutil.hpp"

namespace blit {

namespace {

struct Colours {
    const char *fill, *stroke, *text;
};
constexpr Colours kPersonC{"#08427b", "#073b6f", "#ffffff"}, kSystemC{"#1168bd", "#3c7fc0", "#ffffff"}, kContainerC{"#438dd5", "#3c7fc0", "#ffffff"},
    kComponentC{"#85bbf0", "#78a8d8", "#000000"}, kOutsidePersonC{"#686868", "#8a8a8a", "#ffffff"}, kOutsideC{"#999999", "#8a8a8a", "#ffffff"},
    kOutsideComponentC{"#cccccc", "#bfbfbf", "#000000"};

// What a macro makes: a box (its kind's name, whether it says a
// technology before what it is), whatever Db, Queue and _Ext are after it.
struct Element {
    const char* macro;
    const char* kind;
    bool technology;
    Colours in, out;
};
constexpr Element kElements[] = {
    {"person", "Person", false, kPersonC, kOutsidePersonC},
    {"system", "Software System", false, kSystemC, kOutsideC},
    {"container", "Container", true, kContainerC, kOutsideC},
    {"component", "Component", true, kComponentC, kOutsideComponentC},
};

// What holds others.
struct Holder {
    const char* macro;
    const char* kind;  // (none: its third argument says)
};
constexpr Holder kHolders[] = {{"enterprise_boundary", "Enterprise"}, {"system_boundary", "System"},   {"container_boundary", "Container"}, {"boundary", ""},
                               {"deployment_node", ""},               {"deployment_node_l", ""},       {"deployment_node_r", ""},           {"node", ""},
                               {"node_l", ""},                        {"node_r", ""}};
bool deployed_on(std::string_view macro) { return macro.find("node") != std::string_view::npos; }

// A call's arguments: in order, and those named ($techn="Go").
struct Args {
    std::vector<std::string> list;
    std::map<std::string, std::string> named;
    std::string at(size_t k, const char* name) const {
        if (const auto it = named.find(name); it != named.end()) return it->second;
        return k < list.size() ? list[k] : std::string();
    }
};
Args args_of(std::string_view s) {
    Args a;
    for (const std::string& part : say_split(s)) {
        const size_t eq = part.starts_with('$') ? part.find('=') : std::string::npos;
        if (eq != std::string::npos) a.named[str_lower(say_trim(std::string_view(part).substr(1, eq - 1)))] = say_unquoted(std::string_view(part).substr(eq + 1));
        else a.list.push_back(say_unquoted(part));
    }
    return a;
}

std::string bold(const std::string& s) { return s.empty() ? s : "\x02" + s + "\x02"; }

// The way a relation asks to go: Rel_U, Rel_Down, Lay_L...
char way(std::string_view after) {
    if (after == "u" || after == "up") return 'u';
    if (after == "d" || after == "down") return 'd';
    if (after == "l" || after == "left") return 'l';
    if (after == "r" || after == "right") return 'r';
    return 0;
}

class C4 {
public:
    explicit C4(SaySource* out) : out_(out) {}
    bool line(const SayLine& l, std::string* why);
    void head(std::string_view kind) { dynamic_ = kind.find("dynamic") != std::string_view::npos; }
    bool plain(std::string_view s, u32 no);  // (a line of PlantUML's own among the macros)
    bool done(std::string* why, u32* at);
    bool mermaid = false;
    SayFlow flow;

private:
    bool call(std::string_view name, const Args& a, bool opens, u32 no, std::string* why);
    // An end of a relation: a box or a boundary by its alias, or nothing yet (made).
    struct Rel {
        std::string from, to, label, css;
        std::string head_from = "none", head_to = "arrow";
        char line = '-';
        bool up = false;
        u32 no = 0;
    };
    SaySource* out_;
    std::vector<int> open_;  // the boundaries read into (-2: a { with none)
    std::vector<u32> open_at_;
    std::vector<Rel> rels_;
    std::vector<std::pair<std::string, std::string>> styles_;
    bool dynamic_ = false;
    int step_ = 1;
    int pending_ = -1;  // a boundary whose { is on the next line
};

bool C4::call(std::string_view macro, const Args& a, bool opens, u32 no, std::string* why) {
    const int parent = open_.empty() ? -1 : open_.back();
    // A boundary or a deployment node.
    for (const Holder& h : kHolders) {
        if (macro != h.macro) continue;
        const std::string key = a.at(0, "alias"), label = a.at(1, "label"), type = *h.kind ? std::string(h.kind) : a.at(2, "type"), about = a.at(3, "descr");
        if (key.empty()) return *why = "a name is wanted in " + std::string(macro) + "(...)", false;
        std::string said = label.empty() ? key : label;
        if (!type.empty()) said += "\n[" + type + "]";
        if (!about.empty()) said += "\n" + about;
        if (flow.find_group(key) >= 0 || flow.find(key) >= 0) return *why = "two things are called " + key, false;
        const int g = flow.group(key, said, parent, no);
        flow.groups[static_cast<size_t>(g)].css = deployed_on(macro) ? "" : "stroke-dasharray:6 4,fill:none";
        if (opens) open_.push_back(g), open_at_.push_back(no);
        else pending_ = g;
        return true;
    }
    // A box.
    {
        std::string_view m = macro;
        const bool outside = m.ends_with("_ext");
        if (outside) m.remove_suffix(4);
        const bool queue = m.ends_with("queue"), db = m.ends_with("db");
        if (queue) m.remove_suffix(5);
        if (db) m.remove_suffix(2);
        for (const Element& e : kElements) {
            if (m != e.macro) continue;
            const std::string key = a.at(0, "alias"), label = a.at(1, "label"), technology = e.technology ? a.at(2, "techn") : a.at(99, "techn"), about = a.at(e.technology ? 3 : 2, "descr");
            if (key.empty()) return *why = "a name is wanted in " + std::string(macro) + "(...)", false;
            if (flow.find_group(key) >= 0 || flow.find(key) >= 0) return *why = "two things are called " + key, false;
            SayFlow::Node& n = flow.nodes[static_cast<size_t>(flow.node(key, no))];
            const std::string name = label.empty() ? key : label, kind = (outside ? "External " : "") + std::string(e.kind);
            n.label = bold(name) + "\n[" + kind + (technology.empty() ? "" : ": " + technology) + "]" + (about.empty() ? "" : "\n" + about);
            n.about = name + " \xC2\xB7 " + kind + (technology.empty() ? "" : ", " + technology);
            n.shape = std::string_view(e.macro) == "person" ? "person" : db ? "cylinder" : queue ? "queue" : "rounded";
            const Colours& c = outside ? e.out : e.in;
            n.css = std::string("fill:") + c.fill + ",stroke:" + c.stroke + ",color:" + c.text;
            n.group = parent;
            for (const char* extra : {"sprite", "tags", "link"})
                if (a.named.contains(extra)) out_->left_out(no, std::string("$") + extra + " is not drawn");
            if (opens) open_.push_back(-2), open_at_.push_back(no);
            return true;
        }
    }
    // A relation.
    const bool both = macro.starts_with("birel");
    if (both || macro.starts_with("rel")) {
        std::string_view after = macro.substr(both ? 5 : 3);
        const bool index = after == "index";
        if (after.starts_with('_')) after.remove_prefix(1);
        const bool back = after.starts_with("back");
        if (!index && !after.empty() && !way(after) && !back && after != "neighbor") return *why = "no such relation as " + std::string(macro), false;
        const size_t k = index ? 1 : 0;
        Rel r;
        r.from = a.at(k, "from"), r.to = a.at(k + 1, "to"), r.no = no;
        if (r.from.empty() || r.to.empty()) return *why = "a relation is between two: Rel(from, to, \"what it does\")", false;
        const std::string technology = a.at(k + 3, "techn"), about = a.at(k + 4, "descr");
        r.label = a.at(k + 2, "label");
        if (index) r.label = a.at(0, "e_index") + ": " + r.label;
        else if (dynamic_) r.label = std::to_string(step_) + ": " + r.label;
        ++step_;
        if (!technology.empty()) r.label += (r.label.empty() ? "" : "\n") + std::string("[") + technology + "]";
        if (!about.empty()) r.label += "\n" + about;
        if (both) r.head_from = "arrow";
        if (back) r.head_from = "arrow", r.head_to = "none";
        r.up = way(after) == 'u' || back;
        rels_.push_back(std::move(r));
        return true;
    }
    if (macro.starts_with("lay_")) {  // (a layout hint: an edge that is not drawn)
        const char w = macro.starts_with("lay_distance") ? 'd' : way(macro.substr(4));
        Rel r;
        r.from = a.at(0, "from"), r.to = a.at(1, "to"), r.no = no;
        r.line = '~', r.head_to = "none", r.up = w == 'u';
        if ((w == 'u' || w == 'd') && !r.from.empty() && !r.to.empty()) rels_.push_back(std::move(r));
        return true;
    }
    if (macro == "layout_left_right" || macro == "layout_landscape") return flow.dir = "LR", true;
    if (macro == "layout_top_down") return flow.dir = "TD", true;
    if (macro == "updateelementstyle" && mermaid) {
        std::string css;
        for (const auto& [name, key] : {std::pair{"bgcolor", "fill:"}, std::pair{"bordercolor", "stroke:"}, std::pair{"fontcolor", "color:"}})
            if (const auto it = a.named.find(name); it != a.named.end()) css += (css.empty() ? "" : ",") + std::string(key) + it->second;
        styles_.push_back({a.at(0, "elementname"), css});
        return true;
    }
    if (macro == "updaterelstyle" && mermaid) {
        const std::string from = a.at(0, "from"), to = a.at(1, "to");
        for (Rel& r : rels_) {
            if (r.from != from || r.to != to) continue;
            if (const auto it = a.named.find("linecolor"); it != a.named.end()) r.css += (r.css.empty() ? "" : ",") + std::string("stroke:") + it->second;
            if (const auto it = a.named.find("textcolor"); it != a.named.end()) r.css += (r.css.empty() ? "" : ",") + std::string("color:") + it->second;
        }
        if (a.named.contains("offsetx") || a.named.contains("offsety")) out_->left_out(no, "$offsetX and $offsetY are not used (labels are placed by blit)");
        return true;
    }
    if (macro == "updatelayoutconfig") return out_->left_out(no, "UpdateLayoutConfig is not used (blit places the boxes)"), true;
    if (macro.starts_with("show_") || macro.starts_with("layout_with_legend") || macro.starts_with("layout_as_sketch") || macro.starts_with("hide_"))
        return out_->left_out(no, macro.find("legend") != std::string_view::npos ? "the legend is not drawn (each box says its kind)" : std::string(macro) + " is not drawn"), true;
    if (macro.starts_with("add") || macro.starts_with("update") || macro.starts_with("set")) return out_->left_out(no, "tags and styles of one's own (" + std::string(macro) + ") are not drawn"), true;
    return *why = "blit does not know " + std::string(macro) + "(...)", false;
}

bool C4::line(const SayLine& l, std::string* why) {
    std::string_view s = say_trim(l.text);
    if (s.empty()) return true;
    if (s == "{") {
        if (pending_ < 0) return *why = "a { with nothing before it", false;
        open_.push_back(pending_), open_at_.push_back(l.no);
        pending_ = -1;
        return true;
    }
    pending_ = -1;
    if (s.starts_with('}')) {
        if (open_.empty()) return *why = "a } with nothing to end", false;
        open_.pop_back(), open_at_.pop_back();
        s = say_trim(s.substr(1));
        return s.empty() || line({l.no, std::string(s)}, why);
    }
    std::string word;
    (void)say_word(s, &word);
    if (word == "title") return out_->title = say_unquoted(s.substr(5)), true;
    if (word == "acctitle" || word == "accdescr") return true;
    const size_t open = s.find('(');
    if (open == std::string_view::npos || say_trim(s.substr(0, open)).size() != word.size()) {
        if (plain(s, l.no)) return true;
        return *why = "a C4 element or relation is wanted at \"" + std::string(s.substr(0, 24)) + "\"", false;
    }
    // Its closing bracket, outside quotes.
    size_t close = open;
    int depth = 0;
    bool quoted = false;
    for (; close < s.size(); ++close) {
        if (s[close] == '"') quoted = !quoted;
        if (quoted) continue;
        if (s[close] == '(') ++depth;
        if (s[close] == ')' && --depth == 0) break;
    }
    if (close >= s.size()) return *why = quoted ? "a \" is wanted" : "a ) is wanted", false;
    std::string_view rest = say_trim(s.substr(close + 1));
    const bool opens = rest.starts_with('{');
    if (!call(word, args_of(s.substr(open + 1, close - open - 1)), opens, l.no, why)) return false;
    if (opens) rest = say_trim(rest.substr(1));
    return rest.empty() || rest == ";" || line({l.no, std::string(rest)}, why);
}

bool C4::plain(std::string_view s, u32 no) {
    if (mermaid) {
        std::string word;
        const std::string_view rest = say_word(s, &word);
        if (word != "direction") return false;
        flow.dir = str_lower(rest) == "lr" ? "LR" : str_lower(rest) == "rl" ? "RL" : str_lower(rest) == "bt" ? "BT" : "TD";
        return true;
    }
    if (s == "left to right direction") return flow.dir = "LR", true;
    if (s == "top to bottom direction") return flow.dir = "TD", true;
    for (const char* w : {"skinparam", "!theme", "legend", "footer", "header", "caption", "hide", "show", "scale", "!pragma"})
        if (say_starts(s, w)) return out_->left_out(no, std::string(w) + " is not drawn"), true;
    if (s.starts_with('!')) return out_->left_out(no, std::string(s.substr(0, s.find_first_of(" (<"))) + " is not followed"), true;
    return false;
}

bool C4::done(std::string* why, u32* at) {
    if (!open_.empty()) return *why = "a } is wanted for this", *at = open_at_.back(), false;
    auto end = [&](const std::string& key, u32 no) {
        if (const int g = flow.find_group(key); g >= 0) return SayFlow::of_group(g);
        if (flow.find(key) < 0) out_->left_out(no, "nothing is called " + key + " (drawn as a box)");
        return flow.node(key, no);
    };
    for (const Rel& r : rels_) {
        SayFlow::Edge e;
        e.from = end(r.from, r.no), e.to = end(r.to, r.no);
        e.label = r.label, e.head_from = r.head_from, e.head_to = r.head_to, e.line = r.line, e.css = r.css, e.up = r.up, e.at = r.no;
        flow.edge(std::move(e));
    }
    for (const auto& [key, css] : styles_) {
        const int n = flow.find(key), g = flow.find_group(key);
        if (css.empty() || (n < 0 && g < 0)) continue;
        std::string& to = n >= 0 ? flow.nodes[static_cast<size_t>(n)].css : flow.groups[static_cast<size_t>(g)].css;
        to += (to.empty() ? "" : ",") + css;
    }
    // A boundary or a deployment node with nothing in it: a box.
    flow.boxed([](int) { return std::string("cube"); });
    if (flow.nodes.empty()) return *why = "nothing in it", *at = 0, false;
    return true;
}

// Mermaid's first line of a C4 diagram, in lower case (else empty).
std::string mermaid_kind(std::string_view s) {
    std::string word;
    (void)say_word(s, &word);
    for (const char* k : {"c4context", "c4container", "c4component", "c4dynamic", "c4deployment"})
        if (word == k) return word;
    return {};
}

}  // namespace

bool c4_mermaid(std::string_view source) {
    bool front = false;
    for (const SayLine& l : say_lines(source)) {
        const std::string_view s = say_trim(l.text);
        if (s == "---") front = !front;
        else if (!s.empty() && !front && !s.starts_with("%%")) return !mermaid_kind(s).empty();
    }
    return false;
}

std::vector<DiagramSaid> c4_read(std::string_view source) {
    SaySource out("flowchart TD");
    C4 c(&out);
    c.mermaid = c4_mermaid(source);
    bool front = false, comment = false;
    u32 last = 1;
    for (SayLine l : say_lines(source)) {
        const std::string_view s = say_trim(l.text);
        last = l.no;
        if (s == "---" && c.mermaid) {
            front = !front;
            continue;
        }
        if (front) {
            if (say_starts(s, "title:")) out.title = say_unquoted(s.substr(6));
            continue;
        }
        if (comment || s.starts_with("/'")) {
            comment = s.find("'/") == std::string_view::npos;
            continue;
        }
        if (s.starts_with("%%") || s.starts_with('\'')) continue;
        if (const std::string kind = mermaid_kind(s); !kind.empty()) {
            c.head(kind);
            continue;
        }
        if (s.starts_with("@start") || s.starts_with("@end")) {
            if (const size_t sp = s.find(' '); sp != std::string_view::npos) out.name = say_unquoted(s.substr(sp + 1));
            continue;
        }
        if (s.starts_with("!include")) {  // (the macros themselves: known)
            const std::string file = str_lower(s);
            if (file.find("c4") == std::string::npos) out.left_out(l.no, "!include is not followed (nothing else is read)");
            if (file.find("c4_sequence") != std::string::npos) return {say_failed(l.no, "C4's sequence diagrams are not drawn (write a sequence diagram)")};
            c.head(file);
            continue;
        }
        std::string why;
        if (!c.line(l, &why)) return {say_failed(l.no, why)};
    }
    std::string why;
    u32 at = last;
    if (!c.done(&why, &at)) return {say_failed(at, why)};
    SaySource drawn("flowchart " + c.flow.dir);
    drawn.title = out.title, drawn.name = out.name;
    drawn.take_left_out(out);
    c.flow.write(&drawn);
    return {drawn.done()};
}

}  // namespace blit
