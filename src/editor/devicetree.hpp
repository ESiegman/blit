#pragma once
// A devicetree as its sources make it: the board's .dts with the .dtsi
// files it includes and the overlays laid over it (Zephyr's .overlay, the
// Linux kernel's and U-Boot's .dtso, with their fragments), read into the
// final tree. Every node and property keeps the file and line that set it,
// what it was before and who set that, and which of the sources given that
// was (the board's own, the first overlay...). The sources are read as the
// C preprocessor leaves them, whose line markers say where each line is
// from; a source that needs none is read as it is. A compiled tree (.dtb)
// is read too, with no sources to name. Knows no board and no build
// system: text in, a tree out.
#include <functional>
#include <map>
#include <string>
#include <string_view>
#include <vector>

#include "common.hpp"

namespace blit {

// Where something was set. The last set of two has the higher order.
struct DtPlace {
    int file = -1;   // (of DtTree::files; -1: nowhere, a compiled tree's)
    u32 line = 0;    // from 1
    u32 order = 0;
    int layer = 0;   // which of the sources given it came with: 0 the board's, 1 the first overlay
    bool there() const { return file >= 0; }
};

struct DtCell {
    u64 v = 0;
    std::string ref{};  // "&uart0" without its &, or "/soc/uart@0" (empty: a number)
    u32 line = 0;
    bool hex = false;  // (written so, or put together from bits)
};
struct DtValue {
    enum Kind : u8 { kCells, kString, kBytes, kPath } kind = kCells;
    int bits = 32;
    std::vector<DtCell> cells{};  // kCells
    std::string text{};           // kString's; kBytes' in hex; kPath's (what &label stands for outside < >)
    u32 line = 0;
};
struct DtProp {
    std::string name;
    std::vector<DtValue> values;  // (none: it is there, and that is all)
    DtPlace at;
    bool gone = false;  // taken away by a /delete-property/, which is `at`
    struct Before {
        std::vector<DtValue> values;
        DtPlace at;
        bool gone = false;
    };
    std::vector<Before> before;  // what it was, the latest first
    std::vector<DtCell> cells() const;  // of all its < >, one after another
    std::vector<std::string> strings() const;
    std::string string() const;  // the first ("")
};
struct DtNode {
    std::string name;  // "uart@40002000", "" the root
    std::vector<std::string> labels;
    int parent = -1;
    std::vector<int> children;  // (of DtTree::nodes)
    std::vector<DtProp> props;
    DtPlace at;                // where it was first opened
    std::vector<DtPlace> also;  // and again
    bool gone = false;         // deleted: `at` says where
    bool if_used = false;      // (/omit-if-no-ref/)
    bool left_out = false;  // gone for that: nothing uses it, though something might
    const DtProp* prop(std::string_view name) const;  // null: it has none (or no more)
};
struct DtProblem {
    std::string message;
    DtPlace at;
};
struct DtTree {
    std::vector<DtNode> nodes;  // the root first
    std::vector<std::string> files;
    std::vector<std::string> layers;  // the sources given, as their line markers name them
    std::vector<DtProblem> problems;
    std::map<std::string, int, std::less<>> labels;

    std::string path(int node) const;         // "/soc/uart@40002000"
    std::string title(int node) const;        // its first label, else its name
    int find(std::string_view ref) const;     // a label, or a path ("/soc/uart@40002000"); -1: none
    int target(const DtCell& c) const;        // the node a cell names, by its label, its path or its phandle; -1: none
    bool on(int node) const;                  // neither it nor a node it is in is disabled
    const DtProp* status(int node) const;     // the property that says so: its own, else that of the first it is in (null: none)
    bool is(int node, std::string_view pattern) const;  // one of its `compatible` fits ("st,stm32*-pinctrl": * is anything)
    u64 number(int node, std::string_view prop, u64 none) const;
};

// `read`: a file's text, for dtc's own /include/ (null, or nothing: a
// problem at its line). `name`: the file it is, until a line marker says.
struct DtRead {
    std::string name;
    std::function<bool(const std::string& path, std::string* text)> read;
    bool board_only = false;  // the first of the sources given, with nothing laid over it
};
DtTree dt_read(std::string_view text, const DtRead& how);
// A compiled tree; false, with why, where it is not one.
bool dt_read_blob(std::string_view bytes, DtTree* out, std::string* why);

// A property's value as a devicetree source says it, a part to each of its
// values ("<&pinctrl 1>", "\"okay\""), and whole.
std::vector<std::string> dt_parts(const std::vector<DtValue>& values);
std::string dt_text(const std::vector<DtValue>& values);
// Whether a string fits a pattern in which * is anything.
bool dt_fits(std::string_view s, std::string_view pattern);

}  // namespace blit
