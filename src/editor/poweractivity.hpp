#pragma once
// Power from a simulation's activity: the tools that work out a design's
// power with how often its nets changed in a simulation (a SAIF file,
// saif.hpp), each a row of power_tools(): the files it takes a design from,
// and the Tcl that has it read one, find the design's instance among the
// simulation's, and report. What it reports is read by fpgaresults.hpp.
// Knows no window; runs nothing.
#include <functional>
#include <span>
#include <string>
#include <string_view>
#include <vector>

#include "common.hpp"
#include "saif.hpp"

namespace blit {

// A file a tool may take the design from.
struct PowerDesign {
    std::string path;  // from the project's folder
    i64 when = 0;      // when it was written
};

struct PowerAsk {
    std::string design;  // the file, as the tool is to open it (its whole path)
    std::string folder;  // the folder the design's own script runs in
    std::string saif;    // the activity, its whole path
    std::string of;      // what it is of, in words ("tb.vcd, 0 ps to 125 ns")
    std::vector<SaifScope> scopes;
};

struct PowerTool {
    std::string_view name, program;
    std::string_view ends;     // the design files' names end with this (".dcp")
    std::string_view what;     // and what they are, in words
    bool plain_names;          // (SaifAsk's)
    bool (*is)(std::string_view text);  // whether a file so named is one, by its text: a script, which is run (null: its name says so)
    int (*stage)(std::string_view path);  // how far through its build a design is by its name (null: it does not say): the last in a folder is used
    std::string (*script)(const PowerAsk& ask);
    std::string (*command)(std::string_view script);  // (its word quoted)
};
std::span<const PowerTool> power_tools();

// Of a tool's design files, those worth asking about: the last stage's in
// each folder, the furthest and the newest first.
std::vector<PowerDesign> power_designs(const PowerTool& tool, std::vector<PowerDesign> found);

// The folder a script that reads a design is to run in: where the files it
// names are, its own folder's or the project's (`there`: whether a file is).
std::string power_script_folder(std::string_view text, const std::string& script, const std::string& root, const std::function<bool(const std::string&)>& there);

}  // namespace blit
