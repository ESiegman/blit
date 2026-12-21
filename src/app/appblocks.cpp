// "Show the block diagram" (hdlblocks.hpp): a module's instances and the
// bundles between them, as a flowchart in a diagram tab (appdiagramview.cpp),
// each box's place its source, a box's module a level down a diagram of the
// same tab (Enter goes into it); its instances and connections, linked to
// their places, as its tables.
#include <map>
#include <memory>

#include "apphdl.hpp"
#include "cdc.hpp"
#include "diagrampage.hpp"
#include "doc.hpp"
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

void HdlFeature::hdl_blocks_show(const std::string& want) {
    const std::shared_ptr<const HdlIndex> ix = hdl_index_now();
    if (!ix || ix->modules.empty()) return status_.notify("No Verilog modules found: no file list (files.f) in the working folder, and none beside the file in front", 1);
    std::string module = want;
    if (module.empty() && docs_.front_doc()) {  // (the module the cursor is in, else the top)
        const Editor& ed = docs_.front_doc()->ed;
        const std::string here = full_path(ed.path);
        const u32 line = static_cast<u32>(ed.buf.line_of(ed.cursor())) + 1;
        u32 best = 0;
        for (const auto& [name, m] : ix->modules)
            if (m.at.file == here && m.at.line <= line && m.at.line >= best && !m.instances.empty()) best = m.at.line, module = name;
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
    page.about = "One box per instance, from the sources (not elaborated). Ports sharing a prefix are one bundle, drawn thick, with its protocol and width; "
                 "widths not written with numbers count as ?. A box's border is its clock's colour.";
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
            page.nodes.push_back({pi, "B" + std::to_string(k), said, x.at.file, x.at.line, down == part_of.end() ? -1 : static_cast<int>(down->second)});
            md += "- **" + md_esc(x.name) + "**: " + md_esc(x.module) + (x.clock.empty() ? "" : ", clock " + md_esc(x.clock)) + (x.reset.empty() ? "" : ", reset " + md_esc(x.reset)) + ". " +
                  place_link(x.at, root) + (x.has_module ? "" : " (its module isn't in the sources)") + "\n";
        }
        md += "\n## Connections\n\n";
        if (pb.edges.empty()) md += "None between the instances.\n";
        for (const HdlEdge& e : pb.edges) {
            const std::string from = e.from ? pb.boxes[e.from].name : pb.module + "'s ports", to = e.to ? pb.boxes[e.to].name : pb.module + "'s ports";
            std::string nets;
            for (size_t k = 0; k < e.nets.size() && k < 8; ++k) nets += (k ? ", " : "") + e.nets[k];
            if (e.nets.size() > 8) nets += ", \xE2\x80\xA6";
            md += "- " + md_esc(from) + " \xE2\x86\x92 " + md_esc(to) + ": **" + md_esc(e.bundle) + "**" + (e.protocol.empty() ? "" : " (" + md_esc(e.protocol) + ")") + ", " +
                  (e.width_known ? std::to_string(e.width) : std::string("?")) + (e.width == 1 && e.width_known ? " bit" : " bits") + " on " + md_esc(nets) + ". " + place_link(e.at, root) + "\n";
        }
    }
    panels_.open_diagram(std::move(page));
}

// "Show the clock domains and their crossings" (cdc.hpp): the design
// elaborated and flattened by yosys, its flip-flops by clock, each crossing
// with the synchronizer recognized there (or flagged), the resets.
void HdlFeature::hdl_cdc_show() {
    status_.notify("Reading the design with yosys\xE2\x80\xA6");
    hdl_flat_netlist([this](std::shared_ptr<const Netlist> nl, const std::string& why, const std::string& root) {
        status_.unnotify("Reading the design with yosys\xE2\x80\xA6");
        if (!nl) return status_.notify("Clock domains: " + why, 1);
        const CdcReport r = cdc_report(*nl);
        if (!r.why.empty()) return status_.notify("Clock domains: " + r.why, 1);
        auto link = [&](const std::string& file, u32 line) {
            if (file.empty()) return std::string();
            const std::string full = file.starts_with("/") ? file : root + "/" + file;
            std::string shown = full.starts_with(root + "/") ? full.substr(root.size() + 1) : full;
            return " [" + md_esc(shown) + ":" + std::to_string(line) + "](" + full + "#L" + std::to_string(line) + ")";
        };
        size_t flagged = 0;
        for (const CdcCrossing& c : r.crossings) flagged += c.kind == CdcCrossing::kNone;
        std::string md = "# Clock domains and their crossings\n\nFrom the design as yosys elaborates and flattens it: each flip-flop by its clock, and each one fed (through logic) from a flip-flop on another clock. "
                         "Synchronizers are recognized by their shape: flip-flops in a row, the first fed straight from the other domain (one bit, or a bus that is Gray-coded by its name), "
                         "or a bus taken in under an enable that comes through one. The rest are flagged.\n\n## Domains\n\n| Clock | Flip-flops | Registers |\n|---|---:|---|\n";
        for (const CdcDomain& d : r.domains) {
            std::string regs;
            for (const std::string& x : d.registers) regs += (regs.empty() ? "" : ", ") + md_esc(x);
            md += "| " + md_esc(d.clock) + " | " + std::to_string(d.flops) + " | " + regs + (d.registers.size() >= 6 ? ", \xE2\x80\xA6" : "") + " |\n";
        }
        md += "\n## Crossings\n\n";
        if (r.crossings.empty()) md += "None: no flip-flop is fed from another clock's.\n";
        for (const CdcCrossing& c : r.crossings)
            md += "- " + std::string(c.kind == CdcCrossing::kNone ? "\xE2\x9C\x97 " : "\xE2\x9C\x93 ") + md_esc(c.from_reg) + " (" + md_esc(c.from_domain) + ") \xE2\x86\x92 " + md_esc(c.to_reg) + " (" + md_esc(c.to_domain) + "), " +
                  std::to_string(c.bits) + (c.bits == 1 ? " bit: " : " bits: ") + md_esc(c.what) + "." + link(c.file, c.line) + "\n";
        md += "\n## Resets\n\n";
        if (r.resets.empty()) md += "No asynchronous resets.\n";
        for (const CdcReset& x : r.resets) {
            std::string doms;
            for (const std::string& d : x.domains) doms += (doms.empty() ? "" : ", ") + md_esc(d);
            md += "- " + std::string(x.flagged ? "\xE2\x9C\x97 " : "\xE2\x9C\x93 ") + "**" + md_esc(x.net) + "**, used asynchronously in " + doms + ": " + md_esc(x.what) + ".\n";
        }
        const std::string dir = project_state(root, "hdl");
        std::string err;
        if (!fs_mkdirs(dir, &err)) return status_.notify("Could not make " + dir + ": " + err, 1);
        const std::string path = dir + "/clock-domains.md";
        if (!fs_write(path, md, &err)) return status_.notify("Could not write " + path + ": " + err, 1);
        if (!panels_.open_report(path, nullptr)) return;
        status_.notify(std::to_string(r.domains.size()) + (r.domains.size() == 1 ? " clock domain, " : " clock domains, ") + std::to_string(r.crossings.size()) + (r.crossings.size() == 1 ? " crossing" : " crossings") +
                   (flagged ? ", " + std::to_string(flagged) + " with no synchronizer recognized" : ""));
    });
}

}  // namespace blit
