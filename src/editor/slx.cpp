#include "slx.hpp"

#include <cctype>
#include <functional>
#include <set>

#include "archive.hpp"
#include "xmltree.hpp"

namespace blit {

bool is_slx_path(std::string_view path) {
    if (path.size() < 4) return false;
    std::string e(path.substr(path.size() - 4));
    for (char& c : e) c = static_cast<char>(std::tolower(static_cast<unsigned char>(c)));
    return e == ".slx";
}

namespace {

// Parameters that say where a block is drawn, not what it does.
bool drawn(const std::string& p) {
    static const std::set<std::string> k = {"Position", "ZOrder", "Ports", "BackgroundColor", "ForegroundColor", "ShowName", "NamePlacement", "Orientation",
                                            "FontName", "FontSize", "DropShadow", "BlockMirror", "BlockRotation", "LibraryVersion", "SID", "IconDisplay",
                                            "Location", "Open", "ScreenColor", "ReportName", "PaperOrientation", "TiledPaperMargins", "ZoomFactor", "PortBlocksUseCompactNotation"};
    return k.contains(p);
}

void lines_of(const XmlNode& n, const std::string& src, std::vector<SlxLine>* out) {
    std::string s = src;
    for (const auto& k : n.kids)
        if (k->name == "P" && k->attr("Name") == "Src") s = k->text;
    for (const auto& k : n.kids) {
        if (k->name == "P" && k->attr("Name") == "Dst" && !s.empty()) out->push_back({s, k->text});
        else if (k->name == "Branch") lines_of(*k, s, out);
    }
}

void system_of(const XmlNode& sys, SlxSystem* out, std::vector<std::pair<std::string, const XmlNode*>>* inline_kids) {
    for (const auto& k : sys.kids) {
        if (k->name == "Block") {
            SlxBlock b;
            b.sid = k->attr("SID"), b.name = k->attr("Name"), b.type = k->attr("BlockType");
            for (const auto& p : k->kids) {
                if (p->name == "P" && !drawn(p->attr("Name"))) b.params.emplace_back(p->attr("Name"), p->text);
                else if (p->name == "System") {
                    b.system = p->attr("Ref");
                    if (b.system.empty()) {  // (inline: an older model's)
                        b.system = "system_" + b.sid;
                        inline_kids->emplace_back(b.system, p.get());
                    }
                }
            }
            out->blocks.push_back(std::move(b));
        } else if (k->name == "Line") {
            lines_of(*k, {}, &out->lines);
        }
    }
}

const XmlNode* find(const XmlNode& n, std::string_view name) {
    if (n.name == name) return &n;
    for (const auto& k : n.kids)
        if (const XmlNode* f = find(*k, name)) return f;
    return nullptr;
}

std::string mid(const std::string& s) {
    std::string id = "b";
    for (char c : s) id += std::isalnum(static_cast<unsigned char>(c)) ? c : '_';
    return id;
}

std::string label(const std::string& s) {
    std::string t;
    for (char c : s) t += c == '"' ? '\'' : c == '\n' ? ' ' : c;
    return t;
}

std::string cell(const std::string& s) {
    std::string t;
    for (char c : s) {
        if (c == '|') t += "\\|";
        else if (c == '\n') t += ' ';
        else t += c;
    }
    return t.size() > 80 ? t.substr(0, 80) + "\xE2\x80\xA6" : t;
}

}  // namespace

SlxModel slx_from_parts(const std::map<std::string, std::string>& parts, const std::string& name) {
    SlxModel m;
    m.name = name;
    std::map<std::string, std::unique_ptr<XmlNode>> trees;
    std::map<std::string, const XmlNode*> systems;  // id: its <System>
    for (const auto& [path, xml] : parts) {
        if (!path.starts_with("simulink/systems/") || !path.ends_with(".xml")) continue;
        auto t = xml_parse(xml);
        if (const XmlNode* s = find(*t, "System")) systems[path.substr(17, path.size() - 21)] = s;
        trees[path] = std::move(t);
    }
    if (const auto bd = parts.find("simulink/blockdiagram.xml"); bd != parts.end()) {
        auto t = xml_parse(bd->second);
        if (const XmlNode* model = find(*t, "Model")) {
            if (!model->attr("Name").empty()) m.name = model->attr("Name");
            if (!systems.contains("system_root"))
                for (const auto& k : model->kids)
                    if (k->name == "System" && k->attr("Ref").empty()) systems["system_root"] = k.get();
        }
        trees["simulink/blockdiagram.xml"] = std::move(t);
    }
    // From the root down, each subsystem's after its parent's.
    std::vector<std::pair<std::string, std::string>> todo = {{"system_root", m.name}};
    std::set<std::string> seen;
    while (!todo.empty()) {
        auto [id, path] = todo.front();
        todo.erase(todo.begin());
        if (!seen.insert(id).second) continue;
        const auto s = systems.find(id);
        if (s == systems.end()) continue;
        SlxSystem out;
        out.id = id, out.path = path;
        std::vector<std::pair<std::string, const XmlNode*>> kids;
        system_of(*s->second, &out, &kids);
        for (const auto& [kid, node] : kids) systems[kid] = node;
        for (const SlxBlock& b : out.blocks)
            if (!b.system.empty()) todo.emplace_back(b.system, path + "/" + b.name);
        m.systems.push_back(std::move(out));
    }
    return m;
}

bool slx_read(std::string bytes, const std::string& name, SlxModel* out, std::string* why) {
    Archive a;
    if (!archive_read(std::move(bytes), "model.zip", &a, why)) {
        *why = "not a Simulink model (" + *why + ")";
        return false;
    }
    std::map<std::string, std::string> parts;
    for (const ArchiveEntry& e : a.entries) {
        if (e.dir || !e.path.starts_with("simulink/") || !e.path.ends_with(".xml")) continue;
        std::string xml;
        if (!archive_take(a, e, &xml, why)) return false;
        parts[e.path] = std::move(xml);
    }
    if (!parts.contains("simulink/blockdiagram.xml")) {
        *why = "not a Simulink model (no simulink/blockdiagram.xml in it)";
        return false;
    }
    *out = slx_from_parts(parts, name);
    return true;
}

DiagramPage slx_page(const SlxModel& m, const std::string& path) {
    size_t nb = 0;
    for (const SlxSystem& s : m.systems) nb += s.blocks.size();
    DiagramPage page;
    page.title = "Simulink: " + m.name;
    page.heading = "Simulink model " + m.name;
    const std::string about = std::to_string(m.systems.size()) + (m.systems.size() == 1 ? " system, " : " systems, ") + std::to_string(nb) + " blocks, read from " +
                 path.substr(path.rfind('/') + 1) + " (Simulink not needed to read it; to run it, \"Run the Simulink model (sim)\").";
    std::map<std::string, int> part_of;  // a system's id -> its diagram
    for (size_t k = 0; k < m.systems.size(); ++k) part_of[m.systems[k].id] = static_cast<int>(k);
    std::string& md = page.details;
    md = "# Simulink model " + m.name + "\n\n" + about + "\n\n";
    for (size_t si = 0; si < m.systems.size(); ++si) {
        const SlxSystem& s = m.systems[si];
        DiagramPart part;
        part.name = s.path;
        md += "## " + s.path + "\n\n";
        if (s.blocks.empty()) {
            part.why = "No blocks.";
            page.diagrams.push_back(std::move(part));
            md += "No blocks.\n\n";
            continue;
        }
        std::map<std::string, const SlxBlock*> by_sid;
        for (const SlxBlock& b : s.blocks) by_sid[b.sid] = &b;
        if (s.blocks.size() <= 60) {
            part.source = "graph LR\n";
            for (const SlxBlock& b : s.blocks) {
                const std::string text = label(b.name) + "<br/><i>" + label(b.type) + "</i>";
                part.source += "  " + mid(b.sid) + (b.system.empty() ? "[\"" + text + "\"]" : "[[\"" + text + "\"]]") + "\n";
            }
            for (const SlxLine& l : s.lines) {
                const std::string a = l.src.substr(0, l.src.find('#')), b = l.dst.substr(0, l.dst.find('#'));
                if (!by_sid.contains(a) || !by_sid.contains(b)) continue;
                const size_t pa = l.src.find(':'), pb = l.dst.find(':');
                const std::string ports = (pa == std::string::npos ? "" : l.src.substr(pa + 1)) + "\xE2\x86\x92" + (pb == std::string::npos ? "" : l.dst.substr(pb + 1));
                part.source += "  " + mid(a) + " -->|" + ports + "| " + mid(b) + "\n";
            }
        } else {
            part.why = "Too many blocks to draw (" + std::to_string(s.blocks.size()) + "): its blocks are in its tables (t).";
        }
        for (const SlxBlock& b : s.blocks) {
            std::string ps;
            for (const auto& [k, v] : b.params) ps += (ps.empty() ? "" : "; ") + k + " = " + v;
            const auto into = b.system.empty() ? part_of.end() : part_of.find(b.system);
            page.nodes.push_back({si, mid(b.sid), b.name + ": " + b.type + (ps.empty() ? std::string() : " \xC2\xB7 " + ps), {}, 0, into == part_of.end() ? -1 : into->second});
        }
        page.diagrams.push_back(std::move(part));
        md += "| Block | Type | Parameters |\n|---|---|---|\n";
        for (const SlxBlock& b : s.blocks) {
            std::string ps;
            for (const auto& [k, v] : b.params) ps += (ps.empty() ? "" : "; ") + cell(k) + " = " + cell(v);
            md += "| " + cell(b.name) + " | " + cell(b.type) + (b.system.empty() ? "" : " (below)") + " | " + ps + " |\n";
        }
        md += "\n";
    }
    return page;
}

}  // namespace blit
