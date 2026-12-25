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

// The values a type of block has where a block of it says none.
void defaults_of(const XmlNode& n, SlxModel* m) {
    const XmlNode* const all = find(n, "BlockParameterDefaults");
    if (!all) return;
    for (const auto& b : all->kids)
        if (b->name == "Block")
            for (const auto& p : b->kids)
                if (p->name == "P") m->defaults[b->attr("BlockType")][p->attr("Name")] = p->text;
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
            defaults_of(*model, &m);
            if (!systems.contains("system_root"))
                for (const auto& k : model->kids)
                    if (k->name == "System" && k->attr("Ref").empty()) systems["system_root"] = k.get();
        }
        trees["simulink/blockdiagram.xml"] = std::move(t);
    }
    if (const auto d = parts.find("simulink/bddefaults.xml"); d != parts.end()) defaults_of(*xml_parse(d->second), &m);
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

bool slx_read(std::string bytes, const std::string& name, SlxModel* out, std::string* why, u64 most) {
    Archive a;
    if (!archive_read(std::move(bytes), "model.zip", &a, why)) {
        *why = "not a Simulink model (" + *why + ")";
        return false;
    }
    std::map<std::string, std::string> parts;
    u64 left = most;
    const auto too_large = [&] { return *why = "a Simulink model with more than " + std::to_string(most >> 20) + " MB of XML in it", false; };
    for (const ArchiveEntry& e : a.entries) {
        if (e.dir || !e.path.starts_with("simulink/") || !e.path.ends_with(".xml")) continue;
        std::string xml;
        if (e.size > left) return too_large();
        if (!archive_take(a, e, &xml, why)) return false;
        if (xml.size() > left) return too_large();
        left -= xml.size();
        parts[e.path] = std::move(xml);
    }
    if (!parts.contains("simulink/blockdiagram.xml")) {
        *why = "not a Simulink model (no simulink/blockdiagram.xml in it)";
        return false;
    }
    *out = slx_from_parts(parts, name);
    return true;
}

}  // namespace blit
