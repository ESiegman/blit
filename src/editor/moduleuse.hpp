#pragma once
// What each module of an FPGA design uses: LUTs, registers, block RAM and
// DSPs, as a tree of instances, each with what it uses itself and with all
// that is in it; whatever tool counted. module_use_read reads one from what
// a tool wrote; a tool's file is a row of module_formats():
//   - a yosys netlist (write_json, synth_* -json: moduleuseyosys.cpp). Its
//     cells are counted by instance, also in a design that was flattened
//     ($scopeinfo cells and hdlname say what was where);
//   - yosys's stat, text or -json: each module's cells, and how many of
//     each module it holds. By module, not by instance: a module held
//     twice is one row, "x2" (moduleuseyosys.cpp);
//   - Vivado's report_utilization -hierarchical (moduleuse.cpp): its
//     "Instance | Module | Total LUTs | ... | FFs | RAMB36 | ..." table,
//     each column a row of kColumns there.
// Then: one set against another, by instance, and which modules grew;
// their treemap; kept as JSON. Knows no window.
#include <array>
#include <set>
#include <string>
#include <string_view>
#include <utility>
#include <vector>

#include "common.hpp"

namespace blit {

enum class UseKind : u8 { kLut, kFf, kBram, kUram, kDsp };
constexpr size_t kUseKinds = 5;
std::string_view use_kind_name(UseKind k);  // "LUT", "FF", "BRAM", "URAM", "DSP" (FpgaUse::kind's)

using UseCounts = std::array<double, kUseKinds>;

struct ModuleNode {
    std::string name;  // the instance ("u_mac0"; the top's, or a module counted by type, the module's)
    std::string type;  // the module ("mac"; "": not said)
    u32 parent = 0;
    std::vector<u32> kids;
    u32 count = 1;           // so many of it (counted by type)
    UseCounts all{}, own{};  // with what is in it, and itself alone
    std::string file;        // its module's source, as the tool was given it ("": not said)
    u32 line = 0;            // from 1
    bool was = false;        // set against another: it was there, and what it used
    UseCounts all_before{}, own_before{};
};

struct ModuleUse {
    std::string tool;   // "yosys", "Vivado"
    std::string stage;  // Vivado's Design State ("Routed")
    u8 rank = 0;        // of two a run wrote, the higher is taken (a later stage, or by instance)
    bool by_type = false;   // counted by module, not by instance
    bool compared = false;  // (module_use_compare)
    std::array<bool, kUseKinds> has{};  // the kinds it says anything of
    std::vector<ModuleNode> nodes;      // [0] the top
    bool empty() const { return nodes.empty(); }
    std::string path(u32 n) const;  // "u_fir/u_mac0"; the top's: its name
    u32 add(u32 parent, std::string name, std::string type);
};

struct ModuleFormat {
    std::string_view name;
    bool (*is)(std::string_view text);  // (from the text's start, 64 KB of it at least, or the whole)
    bool (*read)(std::string_view text, ModuleUse* out, std::string* why);
};
const std::vector<ModuleFormat>& module_formats();
bool module_use_is(std::string_view text);
bool module_use_read(std::string_view text, ModuleUse* out, std::string* why);

bool yosys_netlist_is(std::string_view text);  // (moduleuseyosys.cpp)
bool yosys_netlist_read(std::string_view text, ModuleUse* out, std::string* why);
bool yosys_stat_is(std::string_view text);
bool yosys_stat_read(std::string_view text, ModuleUse* out, std::string* why);

// For the readers: `all` made from `own` up the tree (parents come before
// their children in `nodes`), `has` from what is used; each node's children
// the largest first.
void module_use_total(ModuleUse* m);
// Each node's children sorted by one kind, the largest first (set against
// another: what grew or shrank most first).
void module_use_sort(ModuleUse* m, UseKind by);

// `now` given what each instance used in `before`; those gone are added,
// using nothing.
void module_use_compare(ModuleUse* now, const ModuleUse& before);

// The modules whose own use of a kind differs (what is in them left out),
// the most grown first, those that shrank last.
struct ModuleGrowth {
    std::string path, type;
    double before = 0, now = 0;
    bool added = false;  // (it was not there before)
};
std::vector<ModuleGrowth> modules_grown(const ModuleUse& compared, UseKind kind);
std::vector<ModuleGrowth> modules_grown(const ModuleUse& now, const ModuleUse& before, UseKind kind);
// "u_fir/u_mac0 and 3 more (mac) +60 each, u_buf (buffer) +12, 3 more"; those that grew only ("" none did).
std::string modules_grown_words(const std::vector<ModuleGrowth>& g, size_t most);

// The treemap of what is in a node (its own use a box too), `depth` levels
// down, in a w x h box. Set against another, `now` or before, the larger:
// what has gone keeps a box.
struct ModuleBox {
    u32 node = 0;
    bool own = false;  // the node's own use, not what is in it
    float x = 0, y = 0, w = 0, h = 0;
    int level = 1;
};
std::vector<ModuleBox> module_treemap(const ModuleUse& m, u32 node, UseKind kind, float w, float h, int depth);

// A count in words: "1,204", "2.5" (half a block RAM); with its sign: "+60".
std::string use_words(double n);
std::string use_change(double by);

// The tree as a tab's text, a column a kind: the open nodes' children, each
// indented ("(itself)": what a module uses beside what is in it), each
// number set against the other's where there is one, and the chosen kind's
// share of the whole. Its colours as PanelHost::view_fill takes them (1
// less than before, 2 more, 3 the accent, 4 quieter), and each line's node
// (kNoModule: none).
constexpr u32 kNoModule = ~0u;
struct UseView {
    std::set<u32> open;   // (nodes whose children are shown)
    std::string filter;   // only names and types with this in them, and what they are in
    UseKind kind = UseKind::kLut;
    std::string from;     // where it was read, for the heading
    std::string against;  // what it is set against ("": nothing)
};
struct UseText {
    std::string text;
    std::vector<u32> off;
    std::vector<u8> style;
    std::vector<u32> node;
};
UseText module_use_text(const ModuleUse& m, const UseView& v);  // (moduleusetext.cpp)

// Kept between sessions. More modules than are kept (4,000): the smallest's use is their parents' own.
std::string module_use_json(const ModuleUse& m);
bool module_use_parse(std::string_view json, ModuleUse* m);

}  // namespace blit
