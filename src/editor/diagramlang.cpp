// The languages diagrams are written in besides Mermaid (diagramlang.hpp):
// the table of them, and what their readers share (diagramsay.hpp).
#include "diagramlang.hpp"

#include <algorithm>
#include <cctype>
#include <cstdlib>

#include "diagramsay.hpp"
#include "queuemodel.hpp"
#include "sysblocks.hpp"

namespace blit {

namespace {

// Mermaid's, WaveDrom's and a memory map's own: as they are.
std::vector<DiagramSaid> as_it_is(std::string_view source) {
    DiagramSaid d;
    d.mermaid = std::string(source);
    d.why = "Nothing in it";  // (of an empty one)
    return {d};
}

std::vector<DiagramSaid> mermaid_read(std::string_view source) { return c4_mermaid(source) ? c4_read(source) : as_it_is(source); }

constexpr DiagramLanguage kLanguages[] = {
    {"Mermaid", "mermaid", ".mmd .mermaid", mermaid_read},
    {"WaveDrom", "wavedrom", ".wavedrom .wavejson", as_it_is},
    {"PlantUML", "plantuml puml", ".puml .plantuml .pu .iuml .wsd", plantuml_read},
    {"D2", "d2", ".d2", d2_read},
    {"C4", "c4", ".c4", c4_read},
    {"blocks", "blocks", ".blocks", sys_said},  // (blit's own: sysblocks.hpp)
    {"Live result", "noteresult", "", as_it_is},  // (what a note's ```result block shows: noteresultdraw.hpp)
    {"queues", "queues", ".queues", queue_said},  // (blit's own: queuemodel.hpp)
    {"Memory map", "memmap", ".memmap .ld .lds", as_it_is},  // (a linker script's made of it by its tab: memmap_from_ld)
};

// Whether `word` is one of a list's, apart by spaces.
bool listed(std::string_view list, std::string_view word) {
    for (size_t at = 0; at < list.size();) {
        const size_t sp = std::min(list.find(' ', at), list.size());
        if (sp > at && list.substr(at, sp - at) == word) return true;
        at = sp + 1;
    }
    return false;
}

}  // namespace

const DiagramLanguage* diagram_fence(std::string_view word) {
    const std::string w = say_lower(word);
    for (const DiagramLanguage& l : kLanguages)
        if (!w.empty() && listed(l.fences, w)) return &l;
    return nullptr;
}

const DiagramLanguage* diagram_file_language(std::string_view path) {
    const std::string_view name = path.substr(path.find_last_of('/') + 1);  // (npos + 1: 0)
    const size_t dot = name.rfind('.');
    if (dot == std::string_view::npos || dot == 0) return nullptr;
    const std::string end = say_lower(name.substr(dot));
    for (const DiagramLanguage& l : kLanguages)
        if (listed(l.files, end)) return &l;
    return nullptr;
}

bool diagram_fences_in(std::string_view markdown) {
    for (size_t at = 0; at < markdown.size();) {
        const size_t nl = std::min(markdown.find('\n', at), markdown.size());
        std::string_view l = markdown.substr(at, nl - at);
        at = nl + 1;
        const size_t tick = std::min(l.find("```"), l.find("~~~"));
        if (tick == std::string_view::npos) continue;
        l = l.substr(tick);
        l.remove_prefix(std::min(l.find_first_not_of(l[0]), l.size()));
        l = say_trim(l);
        if (diagram_fence(l.substr(0, l.find_first_of(" \t{")))) return true;
    }
    return false;
}

std::string diagram_mistake(const std::string& mermaid, const std::vector<u32>& lines, const std::string& err) {
    if (lines.empty() || !err.starts_with("line ")) return err;
    char* end = nullptr;
    size_t k = std::strtoul(err.c_str() + 5, &end, 10);
    // (a title's front matter is counted by the kinds that nest by their
    // indentation, not by the others)
    if (mermaid.starts_with("---\n") && (mermaid.find("\n---\nmindmap") != std::string::npos || mermaid.find("\n---\ngantt") != std::string::npos)) k = k > 3 ? k - 3 : 1;
    if (k == 0) return err;
    return "line " + std::to_string(lines[std::min(k, lines.size()) - 1]) + end;
}

// ---------------------------------------------------------------- what readers share

std::string_view say_trim(std::string_view s) {
    while (!s.empty() && (s.front() == ' ' || s.front() == '\t' || s.front() == '\r')) s.remove_prefix(1);
    while (!s.empty() && (s.back() == ' ' || s.back() == '\t' || s.back() == '\r')) s.remove_suffix(1);
    return s;
}

std::string say_lower(std::string_view s) {
    std::string out(s);
    for (char& c : out) c = static_cast<char>(std::tolower(static_cast<unsigned char>(c)));
    return out;
}

std::vector<SayLine> say_lines(std::string_view src) {
    std::vector<SayLine> out;
    u32 no = 0;
    for (size_t at = 0; at < src.size();) {
        const size_t nl = std::min(src.find('\n', at), src.size());
        std::string_view l = src.substr(at, nl - at);
        if (l.ends_with('\r')) l.remove_suffix(1);
        out.push_back({++no, std::string(l)});
        at = nl + 1;
    }
    return out;
}

bool say_starts(std::string_view s, std::string_view word) {
    if (s.size() < word.size()) return false;
    for (size_t i = 0; i < word.size(); ++i)
        if (std::tolower(static_cast<unsigned char>(s[i])) != std::tolower(static_cast<unsigned char>(word[i]))) return false;
    if (s.size() == word.size() || word.empty()) return true;
    const unsigned char last = static_cast<unsigned char>(word.back()), next = static_cast<unsigned char>(s[word.size()]);
    return !(std::isalnum(last) || last == '_') || !(std::isalnum(next) || next == '_' || next >= 0x80);
}

std::string_view say_word(std::string_view s, std::string* word) {
    s = say_trim(s);
    size_t i = 0;
    while (i < s.size() && (std::isalnum(static_cast<unsigned char>(s[i])) || s[i] == '_' || static_cast<unsigned char>(s[i]) >= 0x80)) ++i;
    *word = say_lower(s.substr(0, i));
    return say_trim(s.substr(i));
}

std::vector<std::string> say_split(std::string_view s, char by) {
    std::vector<std::string> out;
    if (say_trim(s).empty()) return out;
    int depth = 0;
    bool quoted = false;
    size_t from = 0;
    for (size_t i = 0; i <= s.size(); ++i) {
        if (i < s.size()) {
            const char c = s[i];
            if (c == '"') quoted = !quoted;
            if (!quoted && (c == '(' || c == '[' || c == '{')) ++depth;
            if (!quoted && (c == ')' || c == ']' || c == '}')) --depth;
            if (c != by || quoted || depth > 0) continue;
        }
        out.emplace_back(say_trim(s.substr(from, i - from)));
        from = i + 1;
    }
    return out;
}

std::string say_unquoted(std::string_view s) {
    s = say_trim(s);
    if (s.size() >= 2 && s.front() == '"' && s.back() == '"') s = s.substr(1, s.size() - 2);
    return std::string(s);
}

std::string say_bare(std::string_view s) {
    std::string out;
    for (size_t i = 0; i < s.size(); ++i) {
        const char c = s[i];
        if (c == '"') out += "#quot;";
        else if (c == '\n') out += "<br>";
        else if (c == '\t') out += "#9;";
        else if (c == '%') out += "#37;";
        else if (c == ';') out += "#59;";
        else if (c == '`') out += "#96;";
        else if (c == '\r') continue;
        else if (c == '#') out += "#35;";
        else if (c == '&') out += "#38;";
        else if (c == '|') out += "#124;";
        else if (c == '\\' && i + 1 < s.size() && s[i + 1] == 'n') out += "<br>", ++i;
        else if (c == '<' && s.substr(i).starts_with("<br")) out += c;
        else if (c == '<') out += "#60;";
        else out += c;
    }
    return out;
}

std::string say_quoted(std::string_view s) { return "\"" + say_bare(s) + "\""; }

void SaySource::left_out(u32 line, const std::string& what) {
    for (auto& [said, at] : out_)
        if (said == what) {
            if (at.empty() || at.back() != line) at.push_back(line);
            return;
        }
    out_.push_back({what, {line}});
}

DiagramSaid SaySource::done() {
    DiagramSaid d;
    d.name = name.empty() ? title : name;
    if (!title.empty()) {  // (one line, front matter reads no more)
        std::string t = title;
        std::replace(t.begin(), t.end(), '\n', ' ');
        d.mermaid = "---\ntitle: " + t + "\n---\n";
    }
    d.mermaid += text_;
    d.lines = lines_;
    d.nodes = nodes_;
    // In the order of their lines, each with all of them (a few).
    std::stable_sort(out_.begin(), out_.end(), [](const auto& a, const auto& b) { return a.second.front() < b.second.front(); });
    for (const auto& [what, at] : out_) {
        std::string s = at.size() == 1 ? "line " : "lines ";
        const size_t show = std::min<size_t>(at.size(), 4);
        for (size_t i = 0; i < show; ++i) s += (i == 0 ? "" : i + 1 == at.size() ? " and " : ", ") + std::to_string(at[i]);
        if (at.size() > show) s += " and " + std::to_string(at.size() - show) + " more";
        d.left_out.push_back(s + ": " + what);
    }
    return d;
}

DiagramSaid say_failed(u32 line, const std::string& why) {
    DiagramSaid d;
    d.why = (line ? "line " + std::to_string(line) + ": " : std::string()) + why;
    return d;
}

int SayFlow::find(const std::string& key) const {
    const auto it = ids_.find(key);
    return it == ids_.end() ? -1 : it->second;
}

int SayFlow::find_group(const std::string& key) const {
    const auto it = group_ids_.find(key);
    return it == group_ids_.end() ? -1 : it->second;
}

int SayFlow::node(const std::string& key, u32 line) {
    const auto [it, fresh] = ids_.try_emplace(key, static_cast<int>(nodes.size()));
    if (fresh) {
        Node n;
        n.key = n.label = key;
        n.line = line;
        nodes.push_back(std::move(n));
    }
    return it->second;
}

int SayFlow::group(const std::string& key, const std::string& label, int parent, u32 line) {
    const auto [it, fresh] = group_ids_.try_emplace(key, static_cast<int>(groups.size()));
    if (fresh) groups.push_back({key, label, {}, {}, parent, line});
    return it->second;
}

void SayFlow::boxed(const std::function<std::string(int group)>& shape) {
    std::vector<bool> holds(groups.size(), false);
    for (const Node& n : nodes)
        if (n.group >= 0) holds[static_cast<size_t>(n.group)] = true;
    for (const Group& g : groups)
        if (g.parent >= 0) holds[static_cast<size_t>(g.parent)] = true;
    std::vector<int> to(groups.size());  // (a subgraph's new number, or its node as an end)
    std::vector<Group> kept;
    for (size_t g = 0; g < groups.size(); ++g) {
        if (holds[g]) {
            to[g] = of_group(static_cast<int>(kept.size()));
            kept.push_back(groups[g]);
            continue;
        }
        to[g] = static_cast<int>(nodes.size());
        Node n;
        n.key = groups[g].key, n.label = groups[g].label, n.css = groups[g].css, n.line = groups[g].line;
        n.shape = shape(static_cast<int>(g)), n.group = groups[g].parent;
        nodes.push_back(std::move(n));
    }
    auto moved = [&](int g) { return g < 0 ? -1 : -to[static_cast<size_t>(g)] - 1; };  // (one that holds something)
    for (Group& g : kept) g.parent = moved(g.parent);
    for (Node& n : nodes) {
        n.group = moved(n.group);
        if (n.beside_group < 0) continue;
        const int end = to[static_cast<size_t>(n.beside_group)];
        n.beside_group = end < 0 ? -end - 1 : -1;
        if (end >= 0) n.beside = end;
    }
    for (Edge& e : edges)
        for (int* end : {&e.from, &e.to})
            if (*end < 0) *end = to[static_cast<size_t>(-*end - 1)];
    groups = std::move(kept);
    ids_.clear(), group_ids_.clear();
    for (size_t k = 0; k < nodes.size(); ++k) ids_[nodes[k].key] = static_cast<int>(k);
    for (size_t k = 0; k < groups.size(); ++k) group_ids_[groups[k].key] = static_cast<int>(k);
}

void SayFlow::write(SaySource* out) const {
    auto name = [](int ref) { return ref >= 0 ? "n" + std::to_string(ref) : "g" + std::to_string(-ref - 1); };
    // The nodes in their subgraphs, each subgraph within the one it is in.
    std::vector<std::vector<int>> in(groups.size() + 1), kids(groups.size() + 1);
    for (size_t k = 0; k < nodes.size(); ++k) in[static_cast<size_t>(nodes[k].group + 1)].push_back(static_cast<int>(k));
    for (size_t k = 0; k < groups.size(); ++k) kids[static_cast<size_t>(groups[k].parent + 1)].push_back(static_cast<int>(k));
    std::vector<std::string> css;
    std::vector<u32> css_at;
    struct Step {
        int group;
        size_t next;
    };
    auto begin = [&](int g) {
        if (g >= 0) {
            const Group& gr = groups[static_cast<size_t>(g)];
            out->add("subgraph g" + std::to_string(g) + "[" + say_quoted(gr.label) + "]", gr.line);
            if (!gr.dir.empty()) out->add("direction " + gr.dir, gr.line);
            if (!gr.css.empty()) css.push_back("style g" + std::to_string(g) + " " + gr.css), css_at.push_back(gr.line);
        }
        for (const int k : in[static_cast<size_t>(g + 1)]) {
            const Node& n = nodes[static_cast<size_t>(k)];
            const std::string id = "n" + std::to_string(k);
            std::string at = id + "@{ shape: " + n.shape + ", label: " + say_quoted(n.label);
            if (n.beside >= 0) at += ", beside: " + name(n.beside) + (n.left ? ", side: left" : "");
            else if (n.beside_group >= 0) at += ", beside: " + name(of_group(n.beside_group)) + (n.left ? ", side: left" : "");
            out->add(at + " }", n.line);
            if (!n.css.empty()) css.push_back("style " + id + " " + n.css), css_at.push_back(n.line);
            std::string about = n.about.empty() ? n.label : n.about;
            for (const char* mark : {"\x02", "\x03"})
                for (size_t p; (p = about.find(mark)) != std::string::npos;) about.erase(p, 1);
            std::replace(about.begin(), about.end(), '\n', ' ');
            if (n.shape != "note") out->node(id, about, n.line);
        }
    };
    std::vector<Step> open{{-1, 0}};  // (no recursion: a source may nest them hundreds deep)
    begin(-1);
    while (!open.empty()) {
        Step& s = open.back();
        const std::vector<int>& k = kids[static_cast<size_t>(s.group + 1)];
        if (s.next < k.size()) {
            const int g = k[s.next++];
            open.push_back({g, 0});
            begin(g);
            continue;
        }
        if (s.group >= 0) out->add("end", groups[static_cast<size_t>(s.group)].line);
        open.pop_back();
    }
    int count = 0;
    for (const Edge& e : edges) {
        // (each end's head and words, the edge turned round where it goes up)
        const std::string a = name(e.up ? e.to : e.from), b = name(e.up ? e.from : e.to);
        const std::string &head_a = e.up ? e.head_to : e.head_from, &head_b = e.up ? e.head_from : e.head_to;
        const std::string &word_a = e.up ? e.word_to : e.word_from, &word_b = e.up ? e.word_from : e.word_to;
        const char* line = e.line == '.' ? "-.-" : e.line == '=' ? "===" : e.line == '~' ? "~~~" : "---";
        out->add(a + " " + line + (e.label.empty() ? "" : "|" + say_quoted(e.label) + "|") + " " + b, e.at);
        std::string style;
        auto more = [&](const std::string& s) { style += (style.empty() ? "" : ",") + s; };
        if (head_a != "none") more("arrow-start:" + head_a);
        if (head_b != "none") more("arrow-end:" + head_b);
        if (!word_a.empty()) more("text-start:" + say_quoted(word_a));
        if (!word_b.empty()) more("text-end:" + say_quoted(word_b));
        if (!e.css.empty()) more(e.css);
        if (!style.empty()) css.push_back("linkStyle " + std::to_string(count) + " " + style), css_at.push_back(e.at);
        ++count;
    }
    for (size_t k = 0; k < css.size(); ++k) out->add(css[k], css_at[k]);
}

}  // namespace blit
