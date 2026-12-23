#pragma once
// A part of a large netlist, taken out to be drawn: one module, the cells
// of a timing path, or what is around a cell, across the design's modules.
// Only that part is ever laid out, however large the design is: a module's
// pins are put in order the first time something in it is asked about, and
// a net is followed up and down the hierarchy when a cell on it is drawn.
// Made from any Netlist (vendornet.hpp reads a vendor's). Knows no window.
#include <memory>
#include <mutex>
#include <optional>
#include <string>
#include <string_view>
#include <unordered_map>
#include <vector>

#include "common.hpp"
#include "netlist.hpp"

namespace blit {

struct TimingPath;  // (timingpaths.hpp)

// A cell in its place in the design: an instance (0: the top) and the
// cell's number in that instance's module.
struct NetCell {
    u32 inst = 0, cell = 0;
    bool operator==(const NetCell&) const = default;
    auto operator<=>(const NetCell&) const = default;
};

// What of the design is shown.
struct NetShown {
    bool flat = false;            // cells of any modules, their nets followed through the hierarchy; else one module
    u32 inst = 0;                 // that module
    std::vector<NetCell> cells;   // the cells shown (of a module, none: all of them)
};

// It taken out: a netlist of one module, its cells for schematic_build
// (those with `drawn` false only say that something out of it drives a net).
struct NetPart {
    Netlist netlist;
    std::vector<bool> drawn;
    std::vector<NetCell> cells;  // each cell's place in the design
};

class NetView {
public:
    // (places: each cell's place in the sources by its full name, where the netlist has none.)
    explicit NetView(std::shared_ptr<const Netlist> nl, std::unordered_map<std::string, std::string> places = {});

    const Netlist& netlist() const { return *nl_; }
    const NlModule& module(u32 inst);
    const NlCell& cell(NetCell c);
    std::string path(u32 inst);      // "u_fir/u_mac0" ("": the top)
    std::string name(NetCell c);     // with its instance's
    std::string source(NetCell c);   // "file:line.col" ("": not said)
    u32 parent(u32 inst);
    std::optional<u32> into(NetCell c);  // the instance a cell is, where it is a module's
    u64 total();                         // the primitives of the whole design

    // A cell by its full name, its parts divided by / or . as the tool that
    // names it has them (a name may have either in it).
    std::optional<NetCell> find(std::string_view name);
    // The next cell after `from` (none: from the first) with `what` in its full name, any case.
    std::optional<NetCell> search(std::string_view what, std::optional<NetCell> from);

    // What drives a cell's inputs, and what its outputs drive: primitives,
    // whatever modules they are in. A net of more than `fanout` pins (a
    // clock, a reset) is not followed.
    std::vector<NetCell> drivers(NetCell c, u32 fanout = 64);
    std::vector<NetCell> loads(NetCell c, u32 fanout = 64);
    // A cell and those `levels` from it both ways, `most` at most.
    std::vector<NetCell> around(NetCell c, u32 levels, size_t most);
    // A module's cells back from its outputs, `most` at most.
    std::vector<NetCell> back(u32 inst, size_t most);
    // A timing path's cells in their order; how many of its cells are not in the design.
    std::vector<NetCell> path_cells(const TimingPath& p, u32* missing);

    NetPart part(const NetShown& what);

private:
    struct Pin {
        i64 bit;
        u32 cell, conn, at;  // (cell kPort: the module's own port `conn`)
    };
    struct NameAt {
        i64 bit;
        u32 net, at;
    };
    struct Index {  // a module's, made when first asked for
        bool made = false, named = false;
        std::vector<Pin> pins;       // by their bit
        std::vector<NameAt> nets;    // by their bit
        std::unordered_map<std::string_view, u32> cells;
    };
    struct Inst {
        u32 parent, cell, module;
        std::string path;
        u32 depth;
    };
    struct Net {  // through the hierarchy
        i64 constant = 0;  // (below 0: it is this constant)
        u32 inst = 0;      // where it is named: the least deep
        i64 bit = 0;
        std::vector<std::pair<u32, Pin>> pins;  // the primitives' (and the top's ports', cell kPort)
    };
    static constexpr u32 kPort = ~0u;

    const NlModule& mod(u32 inst) const { return nl_->modules[insts_[inst].module]; }
    Index& index(u32 module);
    std::pair<const Pin*, const Pin*> pins_of(u32 module, i64 bit);
    const std::unordered_map<std::string_view, u32>& names_of(u32 module);
    std::optional<u32> child(NetCell c);
    std::string bit_name(u32 module, i64 bit, bool whole);
    u32 net(u32 inst, i64 bit);
    std::optional<NetCell> find_in(u32 inst, std::string_view rest);
    std::string name_of(NetCell c) const;
    std::vector<NetCell> beside(NetCell c, bool drivers, u32 fanout);
    NetPart flat_part(const NetShown& what);
    NetPart module_part(const NetShown& what);
    NlCell copy(NetCell c, bool full_name);

    std::mutex mu_;  // (drawn from on a thread, asked of on another)
    std::shared_ptr<const Netlist> nl_;
    std::unordered_map<std::string, std::string> places_;
    std::unordered_map<std::string_view, u32> modules_;
    std::vector<Index> index_;
    std::vector<Inst> insts_;
    std::unordered_map<u64, u32> children_;  // (an instance and a cell of it: the instance that is)
    std::unordered_map<u64, u32> net_at_;    // (an instance and a bit of it: its net)
    std::vector<Net> nets_;
};

}  // namespace blit
