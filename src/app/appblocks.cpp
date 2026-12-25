// "Show the block diagram" (hdlblocks.hpp): a module's instances and the
// bundles between them, as a flowchart in a diagram tab (appdiagramview.cpp),
// each box's place its source, a box's module a level down a diagram of the
// same tab (Enter goes into it); its instances and connections, linked to
// their places, as its tables.
#include <map>
#include <memory>

#include "apphdl.hpp"
#include "diagrampage.hpp"
#include "doc.hpp"
#include "fsio.hpp"
#include "hdlblocks.hpp"
#include "hdlgen.hpp"
#include "hdlindex.hpp"

namespace blit {

namespace {
std::string md_esc(const std::string& s) {
    std::string out;
    for (const char c : s) {
        if (c == '|' || c == '*' || c == '_' || c == '[' || c == ']' || c == '<' || c == '`') out += '\\';
        out += c;
    }
    return out;
}
std::string place_link(const HdlPlace& p, const std::string& root) {
    const std::string full = p.file.starts_with("/") || root.empty() ? p.file : root + "/" + p.file;  // (a source the tools name from the root: its link a whole path)
    std::string shown = full;
    if (!root.empty() && shown.starts_with(root + "/")) shown = shown.substr(root.size() + 1);
    return "[" + md_esc(shown) + ":" + std::to_string(p.line) + "](" + full + "#L" + std::to_string(p.line) + ")";
}
}  // namespace

void HdlFeature::hdl_blocks_show(const std::string& want) {
    if (hdl_wait_far([this, want] { hdl_blocks_show(want); })) return;
    const HdlView view = hdl_view();
    const std::shared_ptr<const HdlIndex> ix = view.ix;
    auto original = [&](HdlPlace at) {  // (of a design other sources made: the place there)
        if (view.from) view.from->place(HdlPlace(at), &at);
        return at;
    };
    if (!ix || ix->modules.empty()) return status_.notify("No Verilog modules found: no file list (files.f) in the working folder, and none beside the file in front", 1);
    std::string module = want;
    if (module.empty() && docs_.front_doc()) {  // (the module the cursor is in, else the top)
        const Editor& ed = docs_.front_doc()->ed;
        const std::string here = full_path(ed.path);
        const u32 line = static_cast<u32>(ed.buf.line_of(ed.cursor())) + 1;
        u32 best = 0;
        for (const auto& [name, m] : ix->modules)
            if (m.at.file == here && m.at.line <= line && m.at.line >= best && !m.instances.empty()) best = m.at.line, module = name;
        if (view.from)
            for (const HdlModule* m : view.from->made_here(here, line))
                if (!m->instances.empty()) module = m->name;
    }
    if (module.empty() && !ix->tops.empty()) module = ix->tops.front();
    const HdlBlocks b = hdl_blocks(*ix, module);
    if (!b.why.empty()) return status_.notify("Block diagram: " + b.why, 1);
    if (b.boxes.size() < 2) return status_.notify(module + " has no instances to draw", 1);
    const std::string* rootp = workspace_.open_folder();
    const std::string root = rootp ? *rootp : std::string();
    static const char* const kNames[] = {"red", "blue", "green", "orange", "purple", "teal", "pink", "brown"};
    DiagramPage page;
    page.title = "Block diagram: " + module;
    page.heading = "Block diagram: " + module;
    std::string& md = page.details;
    md = "# Block diagram: " + md_esc(module) + "\n\n";
    // The module, then each module a level down that has instances of its
    // own, a diagram each (Enter on a box goes into its module's).
    std::vector<HdlBlocks> parts;
    std::map<std::string, size_t> part_of;
    parts.push_back(b);
    part_of[module] = 0;
    for (size_t at = 0; at < parts.size() && parts.size() < 64; ++at)
        for (size_t k = 1; k < parts[at].boxes.size(); ++k) {
            const std::string& sub = parts[at].boxes[k].module;
            const auto it = ix->modules.find(sub);
            if (part_of.contains(sub) || it == ix->modules.end() || it->second.instances.empty()) continue;
            HdlBlocks down = hdl_blocks(*ix, sub);
            if (!down.why.empty() || down.boxes.size() < 2) continue;
            part_of[sub] = parts.size();
            parts.push_back(std::move(down));
        }
    for (size_t pi = 0; pi < parts.size(); ++pi) {
        const HdlBlocks& pb = parts[pi];
        DiagramPart dp;
        dp.name = pb.module;
        dp.source = hdl_blocks_mermaid(pb);
        if (!pb.clocks.empty()) {
            dp.about = "Clocks:";
            for (size_t k = 0; k < pb.clocks.size(); ++k) dp.about += std::string(k ? "," : "") + " " + pb.clocks[k] + " (" + kNames[k % std::size(kNames)] + ")";
            dp.about += ".";
        }
        page.diagrams.push_back(std::move(dp));
        page.nodes.push_back({pi, "P", pb.module + "'s own ports", {}, 0, -1});
        if (pi) md += "\n# " + md_esc(pb.module) + "\n\n";
        md += "## Instances\n\n";
        for (size_t k = 1; k < pb.boxes.size(); ++k) {
            const HdlBox& x = pb.boxes[k];
            const std::string said = x.name + ": " + x.module + (x.clock.empty() ? "" : ", clock " + x.clock) + (x.reset.empty() ? "" : ", reset " + x.reset) +
                                     (x.has_module ? std::string() : " (its module isn't in the sources)");
            const auto down = part_of.find(x.module);
            const HdlPlace at = original(x.at);
            page.nodes.push_back({pi, "B" + std::to_string(k), said, at.file, at.line, down == part_of.end() ? -1 : static_cast<int>(down->second)});
            md += "- **" + md_esc(x.name) + "**: " + md_esc(x.module) + (x.clock.empty() ? "" : ", clock " + md_esc(x.clock)) + (x.reset.empty() ? "" : ", reset " + md_esc(x.reset)) + ". " +
                  place_link(at, root) + (x.has_module ? "" : " (its module isn't in the sources)") + "\n";
        }
        md += "\n## Connections\n\n";
        if (pb.edges.empty()) md += "None between the instances.\n";
        for (const HdlEdge& e : pb.edges) {
            const std::string from = e.from ? pb.boxes[e.from].name : pb.module + "'s ports", to = e.to ? pb.boxes[e.to].name : pb.module + "'s ports";
            std::string nets;
            for (size_t k = 0; k < e.nets.size() && k < 8; ++k) nets += (k ? ", " : "") + e.nets[k];
            if (e.nets.size() > 8) nets += ", \xE2\x80\xA6";
            md += "- " + md_esc(from) + " \xE2\x86\x92 " + md_esc(to) + ": **" + md_esc(e.bundle) + "**" + (e.protocol.empty() ? "" : " (" + md_esc(e.protocol) + ")") + ", " +
                  (e.width_known ? std::to_string(e.width) : std::string("?")) + (e.width == 1 && e.width_known ? " bit" : " bits") + " on " + md_esc(nets) + ". " + place_link(original(e.at), root) + "\n";
        }
    }
    panels_.open_diagram(std::move(page));
}

}  // namespace blit
