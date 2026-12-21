#pragma once
// What a SystemVerilog testbench's sources say of UVM and of randomization,
// read from their text (no elaboration; appsv.cpp shows it): the classes
// and what each extends, the factory's overrides and the objects made
// through it (type_id::create), uvm_config_db's set and get calls (each get
// matched with the sets of its field whose path could reach it), the TLM
// ports connected in connect_phase, and a class's random variables and
// constraint blocks; a small test that randomizes a class over and over,
// for the simulator to run, and what the simulator says when randomize()
// fails (which constraints conflict), with blit's own look at simple bounds.
// Knows no window.
#include <string>
#include <string_view>
#include <vector>

#include "common.hpp"
#include "diagrampage.hpp"
#include "hdlindex.hpp"

namespace blit {

struct SvFile {
    std::string path, text;
};

struct SvClass {
    std::string name, base;  // base: "" none
    std::string package;     // the package it is in ("" none)
    HdlPlace at;
};
std::vector<SvClass> sv_classes(const std::vector<SvFile>& files);

// The classes as a tree: each base that is not one of the project's (a
// UVM class) at the left, the classes under what they extend; a row each.
struct SvClassRow {
    u32 depth = 0;
    std::string name;
    bool outside = false;  // (a base the sources do not declare: uvm_test, ...)
    HdlPlace at;
};
std::vector<SvClassRow> sv_class_tree(const std::vector<SvClass>& classes);

// A call of UVM's that the sources make.
struct UvmCall {
    enum Kind : u8 { kTypeOverride, kInstOverride, kCreate, kSet, kGet, kConnect } kind;
    std::string a, b;     // an override: the type replaced and its replacement; create: the type; connect: the port and what it is connected to
    std::string path;     // an inst override's path, a create's name, a set's or get's instance path
    std::string context;  // a set's or get's first argument (this, null, ...)
    std::string field, type;  // a set's or get's field and its #(type)
    std::string in_class;     // the class the call is in
    HdlPlace at;
    std::string text;  // the line, trimmed
};
std::vector<UvmCall> uvm_calls(const std::vector<SvFile>& files);

// Each get's sets: those of the same field (a literal; one not a literal
// matches any) whose path, as a glob (* and ?), can name the getter: one of
// the names its class is made by (create("name", ...)), with the get's own
// instance path after it.
struct CdbMatch {
    size_t get = 0;              // (in calls)
    std::vector<size_t> sets;
    bool by_field_only = false;  // (its class is made nowhere the sources say: matched by field)
};
std::vector<CdbMatch> uvm_config_match(const std::vector<UvmCall>& calls);
bool glob_ends(std::string_view glob, std::string_view tail);  // (some path ending with tail matches glob)

// The connects as a Mermaid flowchart: the components, each port's link;
// each component's node for a diagram tab (where it is first connected).
std::string uvm_tlm_mermaid(const std::vector<UvmCall>& calls, std::vector<DiagramNode>* nodes = nullptr);

// A class's random variables and constraint blocks.
struct SvRandVar {
    std::string name, type;
    bool randc = false;
    bool scalar = true;  // (no unpacked dimensions, not a class handle: printed by the preview)
};
struct SvConstraint {
    std::string name, body;
    std::vector<std::string> vars;  // the random variables it names
    HdlPlace at;
};
struct SvRandClass {
    std::string name, package;
    HdlPlace at;
    std::vector<SvRandVar> vars;
    std::vector<SvConstraint> constraints;
};
// The class around a line of a file (or of that name, when name is given).
bool sv_rand_class(const std::vector<SvFile>& files, const std::string& file, u32 line, const std::string& name, SvRandClass* out);

// A module that makes the class and randomizes it n times, printing
// "BLIT_RAND i a=1 b=2" (or "BLIT_RAND_FAIL i") each time; `include_file`
// "" when the file list compiles the class already.
std::string sv_rand_test(const SvRandClass& c, u32 n, const std::string& include_file);
// Its printed samples: the variables' values, a row each; failures counted.
std::vector<std::vector<std::string>> sv_rand_samples(std::string_view output, const std::vector<std::string>& vars, u32* failed);

// What the simulator said of a randomize() that failed: the constraints
// it names as conflicting, each with its place where it gives one.
struct SvConflict {
    std::string name, text, file;
    u32 line = 0;
};
std::vector<SvConflict> sv_rand_conflicts(std::string_view output);
// blit's own look: bounds on one variable (a < 4, a >= 10, a inside
// {[1:3]}, a == 5) from two constraint blocks that cannot both hold.
std::vector<std::string> sv_rand_bounds(const SvRandClass& c);

}  // namespace blit
