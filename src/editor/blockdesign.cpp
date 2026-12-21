#include "blockdesign.hpp"

#include <cstdlib>
#include <algorithm>
#include <map>
#include <set>
#include <vector>

#include "json.hpp"

namespace blit {

namespace {

// "xilinx.com:ip:processing_system7:5.5" -> ("processing_system7", "5.5")
std::pair<std::string, std::string> ip_of(std::string_view vlnv) {
    std::vector<std::string_view> parts;
    for (size_t at = 0; at <= vlnv.size();) {
        const size_t c = std::min(vlnv.find(':', at), vlnv.size());
        parts.push_back(vlnv.substr(at, c - at));
        at = c + 1;
    }
    if (parts.size() >= 4) return {std::string(parts[2]), std::string(parts[3])};
    return {std::string(vlnv), {}};
}

std::string cell(std::string s) {
    for (char& c : s)
        if (c == '|' || c == '\n') c = ' ';
    return s;
}

// A Mermaid label's text: its quotes made safe.
std::string label(std::string s) {
    for (char& c : s)
        if (c == '"') c = '\'';
    return s;
}

}  // namespace

DiagramPage bd_page(std::string_view text, std::string* why) {
    json::Doc doc;
    if (!doc.parse(std::string(text))) {
        if (why) *why = text.find("<?xml") != std::string_view::npos ? "an XML block design (Vivado before 2017): open it in Vivado to save it as JSON" : "not a block design (not JSON)";
        return {};
    }
    const json::Value d = doc.root()["design"];
    if (!d.is_object() || !d["components"].exists()) {
        if (why) *why = "not a block design (no \"design\" with \"components\")";
        return {};
    }
    const json::Value info = d["design_info"];
    const std::string name = info["name"].str().empty() ? std::string("block design") : std::string(info["name"].str());

    // The nodes: each block, and each port of the design's own.
    std::map<std::string, std::string> id;  // block or port name -> node id
    std::string chart = "flowchart LR\n";
    std::vector<std::vector<std::string>> blocks;
    DiagramPage page;
    int n = 0;
    for (const json::Value c : d["components"]) {
        const std::string b(c.key());
        const auto [ip, ver] = ip_of(c["vlnv"].str());
        const bool hier = c["components"].exists();
        id[b] = "b" + std::to_string(n++);
        chart += "  " + id[b] + "[\"" + label(b) + " \xC2\xB7 " + label(hier ? std::string("hierarchy") : ip) + "\"]\n";
        size_t inner = 0;
        if (hier)
            for (const json::Value k : c["components"]) (void)k, ++inner;
        blocks.push_back({b, hier ? "hierarchy of " + std::to_string(inner) + (inner == 1 ? " block" : " blocks") : ip, ver});
        page.nodes.push_back({0, id[b], b + " \xC2\xB7 " + blocks.back()[1] + (ver.empty() ? std::string() : " " + ver), {}, 0, -1});
    }
    // (A port of the design's: in or out by its mode or direction.)
    std::map<std::string, bool> port_out;
    for (const char* kind : {"interface_ports", "ports"})
        for (const json::Value p : d[kind]) {
            const std::string pn(p.key());
            const std::string_view mode = p["mode"].str(), dir = p["direction"].str();
            port_out[pn] = mode == "Master" || dir == "O";
            id[pn] = "p" + std::to_string(n++);
            chart += "  " + id[pn] + "([\"" + label(pn) + "\"])\n";
            page.nodes.push_back({0, id[pn], "The design's port " + pn + (port_out[pn] ? " (out)" : " (in)"), {}, 0, -1});
        }
    auto node_of = [&](std::string_view pin, std::string* port) -> std::string {
        const size_t slash = pin.find('/');
        const std::string owner(pin.substr(0, slash));
        if (port) *port = slash == std::string_view::npos ? std::string() : std::string(pin.substr(slash + 1));
        const auto it = id.find(owner);
        return it == id.end() ? std::string() : it->second;
    };
    // The connections: interface nets thick, a net to three pins or fewer
    // thin (from the first named, which Vivado writes as its driver); one
    // to more listed below.
    auto join = [&](const std::vector<std::string>& pins, const char* line) {
        if (pins.size() < 2) return;
        std::string fp;
        std::string from = node_of(pins[0], &fp);
        size_t first = 0;
        // (A design port that comes in drives; one that goes out is driven.)
        if (pins[0].find('/') == std::string::npos && port_out.contains(pins[0]) && port_out[pins[0]]) first = 1;
        for (size_t k = 0; k < pins.size(); ++k)
            if (pins[k].find('/') == std::string::npos && port_out.contains(pins[k]) && !port_out[pins[k]]) first = k;
        from = node_of(pins[first], &fp);
        for (size_t k = 0; k < pins.size(); ++k) {
            if (k == first) continue;
            std::string tp;
            const std::string to = node_of(pins[k], &tp);
            if (from.empty() || to.empty() || from == to) continue;
            const std::string what = !fp.empty() ? fp : tp;
            chart += "  " + from + " " + line + (what.empty() ? std::string() : "|\"" + label(what) + "\"|") + " " + to + "\n";
        }
    };
    for (const json::Value net : d["interface_nets"]) {
        std::vector<std::string> pins;
        for (const json::Value p : net["interface_ports"]) pins.emplace_back(p.str());
        join(pins, "==>");
    }
    std::vector<std::vector<std::string>> wide;
    for (const json::Value net : d["nets"]) {
        std::vector<std::string> pins;
        for (const json::Value p : net["ports"]) pins.emplace_back(p.str());
        if (pins.size() <= 3) {
            join(pins, "-->");
        } else {
            std::string to;
            for (size_t k = 1; k < pins.size(); ++k) to += (k > 1 ? ", " : "") + pins[k];
            wide.push_back({std::string(net.key()), pins[0], to});
        }
    }

    std::string about;
    if (!info["device"].str().empty()) about += std::string(info["device"].str());
    if (!info["tool_version"].str().empty()) about += (about.empty() ? "" : " \xC2\xB7 ") + std::string("Vivado ") + std::string(info["tool_version"].str());
    about += (about.empty() ? "" : " \xC2\xB7 ") + std::to_string(blocks.size()) + (blocks.size() == 1 ? " block" : " blocks");
    if (info["validated"].str() == "true") about += " \xC2\xB7 validated";
    page.title = "Block design: " + name;
    page.heading = name;
    page.about = about + ". Thick lines are interfaces (AXI, GPIO, DDR...), thin ones single nets; nets to more than three pins are in its tables (t).";
    page.diagrams.push_back({"", chart, {}, {}});

    std::string md = "# " + name + "\n\n" + about + "\n\n";
    md += "## Blocks\n\n| Block | IP | Version |\n|---|---|---|\n";
    for (const auto& b : blocks) md += "| " + cell(b[0]) + " | " + cell(b[1]) + " | " + cell(b[2]) + " |\n";
    md += "\n";

    // The address map: each master's address spaces and what is in them, by offset.
    std::vector<std::vector<std::string>> addr;
    for (const json::Value m : d["addressing"]) {
        std::string master(m.key());
        if (master.starts_with('/')) master.erase(0, 1);
        for (const json::Value sp : m["address_spaces"])
            for (const json::Value seg : sp["segments"]) {
                std::string slave(seg["address_block"].str());
                if (slave.starts_with('/')) slave.erase(0, 1);
                addr.push_back({master, std::string(sp.key()), slave, std::string(seg["offset"].str()), std::string(seg["range"].str())});
            }
    }
    if (!addr.empty()) {
        std::ranges::stable_sort(addr, [](const auto& a, const auto& b) {
            if (a[0] != b[0]) return a[0] < b[0];
            return std::strtoull(a[3].c_str(), nullptr, 0) < std::strtoull(b[3].c_str(), nullptr, 0);
        });
        md += "## Address map\n\n| Master | Space | Slave | Offset | Range |\n|---|---|---|---|---|\n";
        for (const auto& a : addr) md += "| " + cell(a[0]) + " | " + cell(a[1]) + " | " + cell(a[2]) + " | `" + cell(a[3]) + "` | " + cell(a[4]) + " |\n";
        md += "\n";
    }
    if (!wide.empty()) {
        md += "## Nets to many pins\n\n| Net | From | To |\n|---|---|---|\n";
        for (const auto& w : wide) md += "| " + cell(w[0]) + " | " + cell(w[1]) + " | " + cell(w[2]) + " |\n";
        md += "\n";
    }
    page.details = std::move(md);
    return page;
}

}  // namespace blit
