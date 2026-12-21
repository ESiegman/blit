// A debugged program's value in a view of its own: one a script gives its
// type (blit.debug.view: a table, a plot, text or a tree), else the value
// as a tree; and a linked structure as a graph of where its pointers go.
#include <algorithm>
#include <cctype>
#include <cstdio>
#include <map>
#include <memory>
#include <set>
#include <string>
#include <vector>

#include "appdebug.hpp"
#include "diagrampage.hpp"
#include "doc.hpp"
#include "debugger.hpp"
#include "fsio.hpp"
#include "scripthooks.hpp"
#include "tabletabs.hpp"

namespace blit {

namespace {

using Node = Debugger::ValueNode;

std::string trim(std::string s) {
    while (!s.empty() && (s.back() == ' ' || s.back() == '\t')) s.pop_back();
    size_t i = 0;
    while (i < s.size() && (s[i] == ' ' || s[i] == '\t')) ++i;
    return s.substr(i);
}

// A type's name as a view is given it: no const, volatile, struct, class,
// union or enum, and no * or & after it ("const struct ring *" is "ring").
std::string type_name(std::string t) {
    for (const char* w : {"const ", "volatile ", "struct ", "class ", "union ", "enum "})
        for (size_t at; (at = t.find(w)) != std::string::npos && (at == 0 || t[at - 1] == ' ' || t[at - 1] == '<' || t[at - 1] == ',');) t.erase(at, std::char_traits<char>::length(w));
    t = trim(t);
    while (!t.empty() && (t.back() == '*' || t.back() == '&' || t.back() == ' ')) t.pop_back();
    if (t.ends_with(" const")) t.resize(t.size() - 6);
    return trim(t);
}

// Does a view given `want` take a value of type `type`? The same name; or
// the same without its namespace ("Ring" for "dsp::Ring"), or without its
// template's arguments ("Ring" for "Ring<int, 8>").
bool type_takes(const std::string& want, const std::string& type) {
    std::string t = type_name(type);
    if (t.empty()) return false;
    if (t == want) return true;
    if (want.find('<') == std::string::npos)
        if (const size_t lt = t.find('<'); lt != std::string::npos) t.resize(lt);
    if (t == want) return true;
    return t.ends_with("::" + want);
}

std::string cell(std::string s) {
    std::string out;
    for (const char c : s) out += c == '|' ? std::string("\\|") : c == '\n' ? std::string(" ") : std::string(1, c);
    return out;
}

// The built-in view: the value as a tree, each member a line.
void tree_lines(const Node& n, int depth, std::string& out, u32& lines) {
    if (++lines > 2000) return;
    out += std::string(static_cast<size_t>(depth) * 2, ' ') + "- **" + cell(n.name) + "**";
    if (!n.value.empty()) out += " = `" + cell(n.value) + "`";
    if (!n.type.empty()) out += " *" + cell(n.type) + "*";
    if (n.pointer && n.points && n.kids.empty()) out += " (shown already)";
    if (n.cut) out += " (more, not read)";
    out += "\n";
    for (const std::shared_ptr<Node>& k : n.kids) tree_lines(*k, depth + 1, out, lines);
}

// ------------------------------------------------ the graph

struct Graph {
    std::map<u64, std::string> ids;  // a place's node
    std::vector<std::string> nodes, edges;
    std::vector<std::pair<std::string, std::string>> said;  // (each node's id, and what the diagram tab says of it chosen)
    std::set<std::string> drawn;
    std::string id_of(u64 at) {
        const auto [it, fresh] = ids.try_emplace(at, "n" + std::to_string(ids.size()));
        return it->second;
    }
    static std::string label(const std::string& s) {
        std::string out;
        for (const char c : s) out += c == '"' ? std::string("#quot;") : c == '<' ? std::string("#lt;") : c == '>' ? std::string("#gt;") : std::string(1, c);
        return out;
    }
    // A record's lines (its members not pointers, by their names; embedded
    // structs' and arrays' members after their names), and an edge for each
    // pointer, the place it points at read in turn.
    void members(const Node& n, const std::string& prefix, const std::string& id, std::vector<std::string>& lines) {
        for (const std::shared_ptr<Node>& k : n.kids) {
            const std::string name = prefix.empty() ? k->name : k->name.starts_with("[") ? prefix + k->name : prefix + "." + k->name;
            if (k->pointer) {
                if (!k->points) {
                    lines.push_back(name + " = NULL");
                    continue;
                }
                const std::string to = id_of(k->points);
                edges.push_back("    " + id + " -->|" + label(name) + "| " + to);
                if (!k->kids.empty()) record(*k, k->points, to);
            } else if (!k->kids.empty()) {
                members(*k, name, id, lines);
            } else {
                lines.push_back(name + " = " + k->value);
            }
        }
    }
    void record(const Node& n, u64 at, const std::string& id) {
        if (!drawn.insert(id).second || nodes.size() >= 60) return;
        std::vector<std::string> lines;
        members(n, "", id, lines);
        char where[24];
        std::snprintf(where, sizeof where, "0x%llx", static_cast<unsigned long long>(at));
        std::string text = label(type_name(n.type)) + (at ? std::string(" @ ") + where : std::string());
        for (size_t i = 0; i < lines.size() && i < 12; ++i) text += "<br/>" + label(lines[i]);
        if (lines.size() > 12) text += "<br/>\xE2\x80\xA6";
        nodes.push_back("    " + id + "[\"" + text + "\"]");
        std::string about = type_name(n.type) + (at ? std::string(" at ") + where : std::string());
        for (size_t i = 0; i < lines.size() && i < 4; ++i) about += (i ? ", " : ": ") + lines[i];
        if (lines.size() > 4) about += ", \xE2\x80\xA6";
        said.emplace_back(id, std::move(about));
    }
};

}  // namespace

// "Show the value at the cursor in its own view" (graph: "...as a graph of
// its links", in a diagram tab: appdiagramview.cpp): the expression at the
// cursor read whole while paused, and a report made of it.
void DebugFeature::value_view(bool graph) {
    if (!ui_) return status_.notify("Nothing is being debugged", 1);
    const std::string expr = notebooks_.nb_expr_at_cursor();
    if (expr.empty()) return status_.notify("No name at the cursor", 1);
    status_.notify("Reading " + expr + "\xE2\x80\xA6");
    dbg().debug_value_tree(expr, [this, expr, graph](std::shared_ptr<Node> v, const std::string& why) {
        status_.unnotify("Reading " + expr + "\xE2\x80\xA6");
        if (!v) return status_.notify(expr + ": " + why, 1);
        std::string md = "# " + expr + "\n\n";
        if (!v->type.empty()) md += "`" + v->type + "`\n\n";
        std::string said;
        std::string csv;
        if (graph) {
            if (v->kids.empty()) return status_.notify(expr + " has no members to follow (" + (v->value.empty() ? std::string("no value") : v->value) + ")", 1);
            Graph g;
            const u64 at = v->pointer ? v->points : v->addr;
            const std::string id = at ? g.id_of(at) : std::string("root");
            g.record(*v, at, id);
            // (A place pointed at and not read: its address alone.)
            for (const auto& [place, nid] : g.ids)
                if (!g.drawn.count(nid)) {
                    char where[24];
                    std::snprintf(where, sizeof where, "0x%llx", static_cast<unsigned long long>(place));
                    g.nodes.push_back("    " + nid + "[\"" + std::string(where) + "\"]");
                }
            DiagramPage page;
            page.title = "Graph: " + expr;
            page.heading = expr;
            page.about = (v->type.empty() ? std::string() : type_name(v->type) + ". ") + "Each box a place in memory, each arrow a pointer to another, by its member's name.";
            std::string chart = "flowchart LR\n";
            for (const std::string& n : g.nodes) chart += n + "\n";
            for (const std::string& e : g.edges) chart += e + "\n";
            page.diagrams.push_back({"", std::move(chart), {}, {}});
            for (auto& [nid, about] : g.said) page.nodes.push_back({0, nid, std::move(about), {}, 0, -1});
            panels_.open_diagram(std::move(page));
            status_.notify(expr + ": " + std::to_string(g.drawn.size()) + (g.drawn.size() == 1 ? " node, " : " nodes, ") + std::to_string(g.edges.size()) + (g.edges.size() == 1 ? " link" : " links"));
            return;
        } else {
            // A script's view of its type, the first given; else the tree.
            int fn = script::kNoRef;
            std::string view;
            ScriptUi* const script = scripts_.script_ui();
            if (script)
                for (const ScriptUi::DebugView& d : script->debug_views)
                    if (fn == script::kNoRef && type_takes(d.type, v->type)) fn = d.fn, view = d.type;
            if (fn != script::kNoRef) {
                ScriptDebugView got;
                if (!scripts_.script_debug_view(fn, view, *v, &got)) return;
                const std::string& kind = got.kind;
                const std::vector<std::string>& columns = got.columns;
                const std::vector<std::vector<std::string>>& rows = got.rows;
                const std::string &text = got.text, &tree = got.tree;
                md += "Shown by the view of `" + view + "`\n\n";
                if (kind == "table" || (kind == "plot" && rows.empty())) {
                    size_t width = columns.size();
                    for (const auto& r : rows) width = std::max(width, r.size());
                    if (width == 0) width = 1;
                    md += "|";
                    for (size_t c = 0; c < width; ++c) md += " " + cell(c < columns.size() ? columns[c] : std::string()) + " |";
                    md += "\n|";
                    for (size_t c = 0; c < width; ++c) md += " --- |";
                    md += "\n";
                    for (const auto& r : rows) {
                        md += "|";
                        for (size_t c = 0; c < width; ++c) md += " " + cell(c < r.size() ? r[c] : std::string()) + " |";
                        md += "\n";
                    }
                    said = expr + ": " + std::to_string(rows.size()) + (rows.size() == 1 ? " row" : " rows");
                } else if (kind == "plot") {
                    for (size_t c = 0; c < columns.size(); ++c) csv += (c ? "," : "") + columns[c];
                    csv += "\n";
                    for (const auto& r : rows) {
                        for (size_t c = 0; c < r.size(); ++c) csv += (c ? "," : "") + r[c];
                        csv += "\n";
                    }
                    said = expr + ": " + std::to_string(rows.size()) + " values plotted";
                } else if (kind == "tree") {
                    md += tree;
                    said = expr + ": shown as a tree";
                } else {
                    md += "```\n" + text + (text.ends_with('\n') ? "" : "\n") + "```\n";
                    said = expr + ": shown as text";
                }
            } else {
                u32 lines = 0;
                tree_lines(*v, 0, md, lines);
                said = expr + ": no view given its type (" + (v->type.empty() ? std::string("?") : type_name(v->type)) + "), shown as a tree";
            }
        }
        std::string err;
        const std::string dir = project_state(!layout_.panel_root_dir().empty() ? layout_.panel_root_dir() : workspace_.default_workdir(), "debug");
        (void)fs_mkdirs(dir, &err);  // (what is made in it says if this failed)
        std::string name;
        for (const char c : expr) name += std::isalnum(static_cast<unsigned char>(c)) || c == '_' ? c : '-';
        if (name.size() > 60) name.resize(60);
        const std::string path = dir + "/" + (graph ? "graph-" : "view-") + name + (csv.empty() ? ".md" : ".csv");
        if (!fs_write(path, csv.empty() ? md : csv, &err)) return status_.notify("Could not write " + path + ": " + err, 1);
        session_.reload_changed();
        if (!docs_.open_file(path)) return;
        if (!csv.empty()) {
            std::vector<u32> ys;
            for (u32 c = 1; c < std::max<u32>(2, static_cast<u32>(std::count(csv.begin(), csv.begin() + static_cast<std::ptrdiff_t>(csv.find('\n')), ',') + 1)); ++c) ys.push_back(c);
            if (Doc* d = docs_.front_doc(); d && d->table) TableTabs::plot_when_read(*d->table, 0, ys);
        } else {
            if (Doc* d = docs_.front_doc()) d->read_only = true;
            pages_.markdown_view();
        }
        status_.notify(said);
        status_.redraw();
    });
}

}  // namespace blit
