// "Show the block diagram" (hdlblocks.hpp): a module's instances and the
// bundles between them, as a Mermaid flowchart in a report, each box and
// connection linked to its place, a box's module a level down.
#include "app.hpp"
#include "fsio.hpp"
#include "hdlblocks.hpp"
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
    std::string shown = p.file;
    if (!root.empty() && shown.starts_with(root + "/")) shown = shown.substr(root.size() + 1);
    return "[" + md_esc(shown) + ":" + std::to_string(p.line) + "](" + p.file + "#L" + std::to_string(p.line) + ")";
}
}  // namespace

void App::hdl_blocks_show(const std::string& want) {
    const std::shared_ptr<const HdlIndex> ix = hdl_index_now();
    if (!ix || ix->modules.empty()) return notify("No Verilog modules found: no file list (files.f) in the working folder, and none beside the file in front", 1);
    std::string module = want;
    if (module.empty() && pane_ && pane_->doc) {  // (the module the cursor is in, else the top)
        const Editor& ed = pane_->doc->ed;
        const std::string here = full_path(ed.path);
        const u32 line = static_cast<u32>(ed.buf.line_of(ed.cursor())) + 1;
        u32 best = 0;
        for (const auto& [name, m] : ix->modules)
            if (m.at.file == here && m.at.line <= line && m.at.line >= best && !m.instances.empty()) best = m.at.line, module = name;
    }
    if (module.empty() && !ix->tops.empty()) module = ix->tops.front();
    const HdlBlocks b = hdl_blocks(*ix, module);
    if (!b.why.empty()) return notify("Block diagram: " + b.why, 1);
    if (b.boxes.size() < 2) return notify(module + " has no instances to draw", 1);
    const std::string* rootp = panel_root();
    const std::string root = rootp ? *rootp : std::string();
    static const char* const kNames[] = {"red", "blue", "green", "orange", "purple", "teal", "pink", "brown"};
    std::string md = "# Block diagram: " + md_esc(module) + "\n\nOne box per instance, from the sources (not elaborated). Ports sharing a prefix are one bundle, drawn thick, with its protocol and width; "
                     "widths not written with numbers count as ?. A box's border is its clock's colour.\n\n```mermaid\n" + hdl_blocks_mermaid(b) + "```\n\n";
    if (!b.clocks.empty()) {
        md += "Clocks:";
        for (size_t k = 0; k < b.clocks.size(); ++k) md += std::string(k ? "," : "") + " " + md_esc(b.clocks[k]) + " (" + kNames[k % std::size(kNames)] + ")";
        md += ".\n\n";
    }
    md += "## Instances\n\n";
    for (size_t k = 1; k < b.boxes.size(); ++k) {
        const HdlBox& x = b.boxes[k];
        md += "- **" + md_esc(x.name) + "**: " + md_esc(x.module) + (x.clock.empty() ? "" : ", clock " + md_esc(x.clock)) + (x.reset.empty() ? "" : ", reset " + md_esc(x.reset)) + ". " + place_link(x.at, root);
        const auto it = ix->modules.find(x.module);
        if (it != ix->modules.end() && !it->second.instances.empty()) md += " \xC2\xB7 [a level down](blit-arch:block:" + x.module + ")";
        else if (!x.has_module) md += " (its module isn't in the sources)";
        md += "\n";
    }
    md += "\n## Connections\n\n";
    if (b.edges.empty()) md += "None between the instances.\n";
    for (const HdlEdge& e : b.edges) {
        const std::string from = e.from ? b.boxes[e.from].name : module + "'s ports", to = e.to ? b.boxes[e.to].name : module + "'s ports";
        std::string nets;
        for (size_t k = 0; k < e.nets.size() && k < 8; ++k) nets += (k ? ", " : "") + e.nets[k];
        if (e.nets.size() > 8) nets += ", \xE2\x80\xA6";
        md += "- " + md_esc(from) + " \xE2\x86\x92 " + md_esc(to) + ": **" + md_esc(e.bundle) + "**" + (e.protocol.empty() ? "" : " (" + md_esc(e.protocol) + ")") + ", " +
              (e.width_known ? std::to_string(e.width) : std::string("?")) + (e.width == 1 && e.width_known ? " bit" : " bits") + " on " + md_esc(nets) + ". " + place_link(e.at, root) + "\n";
    }
    const std::string dir = project_state(root.empty() ? parent_of(full_path(pane_->doc->ed.path)) : root, "hdl");
    std::string err;
    if (!fs_mkdirs(dir, &err)) return notify("Could not make " + dir + ": " + err, 1);
    const std::string path = dir + "/block-" + module + ".md";
    if (!fs_write(path, md, &err)) return notify("Could not write " + path + ": " + err, 1);
    reload_changed();
    if (!open_path(path.c_str())) return;
    if (pane_->doc) pane_->doc->read_only = true;
    md_open();
}

}  // namespace blit
