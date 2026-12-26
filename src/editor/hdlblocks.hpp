#pragma once
// An interface-level block diagram of a module (the research notes' A4,
// after Fuhrmann and von Hanxleden, and ELK's port-constrained layouts):
// one box per instance, its ports gathered into bundles (an interface's
// port; ports sharing a prefix, s_axis_*, m_axi_*, rx_*), each bundle
// between two instances one thick edge labelled with its protocol and
// width, each box coloured by its clock. From the sources' index
// (hdlindex.hpp), without elaborating: widths are those written with
// numbers, the rest counted as "?".
#include <string>
#include <string_view>
#include <vector>

#include "hdlindex.hpp"

namespace blit {

// Whether a name says it is about a clock or a reset and not one itself, by
// its last word: clk_en, rst_req, clk_sel_i.
bool hdl_about_clock(std::string_view name);

struct HdlBox {
    std::string name, module;  // u_rx, uart_rx ("" module: the parent's own ports, as "ports")
    std::string clock, reset;  // the parent's nets on its clock and reset ports
    HdlPlace at;
    bool has_module = false;   // (its module is in the sources: a level down)
};

struct HdlEdge {
    size_t from = 0, to = 0;  // boxes
    std::string bundle;       // the bundle's name at `from` ("m_axis", "tx")
    std::string protocol;     // "AXI-Stream", "AXI", "AXI-Lite", "valid/ready", "req/ack", "interface X", "" for plain
    u32 width = 0;            // the bits it carries (where written with numbers)
    bool width_known = true;
    u32 signals = 0;
    std::vector<std::string> nets;  // the parent's nets it is made of
    HdlPlace at;              // a connection of it in the source
};

struct HdlBlocks {
    std::string module;
    std::vector<HdlBox> boxes;  // [0]: the parent's own ports
    std::vector<HdlEdge> edges;
    std::vector<std::string> clocks;  // the clocks, in the order first met
    std::string why;
};

HdlBlocks hdl_blocks(const HdlIndex& ix, const std::string& module);
// A Mermaid flowchart of it (boxes' borders by clock; bundles thick).
std::string hdl_blocks_mermaid(const HdlBlocks& b);

// A bundle's protocol from its ports' names (their last word: tvalid, awaddr, ready).
std::string hdl_bundle_protocol(const std::vector<std::string>& ports);

}  // namespace blit
