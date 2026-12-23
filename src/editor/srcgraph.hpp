#pragma once
// What an HDL build reads, as a graph: its sources in the order they are
// read, the files they include, the macros one file defines and another
// uses, and the packages one needs of another; with the files that are not
// there, those read twice, and what is used before it is read.
//
// Two steps. What says what is read becomes a plan (SrcPlan): a file list
// (filelist.hpp), or a build script, whose tool is a few rows of a table of
// commands (kCommands in srcplan.cpp: Vivado, Quartus, Radiant, Diamond and
// yosys; another tool's is rows more). Then the plan's files are read as a
// compiler's preprocessor reads them (src_graph), one after another, with
// one set of macros for them all.
#include <functional>
#include <stop_token>
#include <string>
#include <string_view>
#include <vector>

#include "common.hpp"
#include "diagrampage.hpp"

namespace blit {

struct FileList;

// The files as they are: a machine's, with what is typed in open tabs.
struct SrcIo {
    std::function<bool(const std::string& path, std::string* text)> read;
    std::function<int(const std::string& path)> kind;  // 0 not there, 1 a file, 2 a folder
    std::function<std::vector<std::string>(const std::string& dir)> names;  // a folder's files
    std::function<std::string(const std::string& name)> env;
};

struct SrcRead {
    enum Kind : u8 { kList, kSource, kConstraint } kind = kSource;
    std::string path;
    std::string from;  // the list or script that says so ("": nothing does)
    u32 line = 0, col = 0;
    bool there = true;
    bool maybe = false;  // it is in an `if` of a script: whether it is read is not known
};
struct SrcDefine {
    std::string name, value, from;
    u32 line = 0;
};
struct SrcPlan {
    std::string name;    // what says it: "files.f", "build.tcl"; "" none does: the files are those blit finds
    std::string script;  // its path
    std::vector<SrcRead> reads;
    std::vector<std::string> incdirs, libdirs;
    std::vector<SrcDefine> defines;
    std::string run_dir;  // where the tool runs
    std::string top;
    bool by_name = false;  // an include is also found by its name among the files read (Vivado's projects)
    std::vector<std::pair<u32, std::string>> not_told;  // the script's lines that read what blit cannot work out
};
SrcPlan src_plan_list(const FileList& fl, const std::string& list, const std::string& run_dir);
SrcPlan src_plan_files(const std::vector<std::string>& files);
bool src_script_name(std::string_view path);  // a build script's, by its name (.tcl, .ys, .qsf)
// (no reads: the script reads no sources)
SrcPlan src_plan_script(const std::string& path, std::string_view text, const SrcIo& io);

struct SrcInclude {
    std::string name;  // as written
    u32 line = 0, col = 0;
    int to = -1;  // in SrcGraph::files; -1: it could not be found
};
struct SrcFile {
    std::string path;
    enum Kind : u8 { kList, kSource, kHeader, kConstraint } kind = kSource;
    u32 order = 0;  // a source's place in the order (from 1)
    bool there = true;
    bool twice = false;  // its contents are read more than once in what is compiled as one
    std::vector<SrcRead> read;  // where it is said to be read
    std::vector<SrcInclude> includes;
    std::vector<std::string> declares;  // "module uart", "package bus_pkg"
};
struct SrcMacro {
    std::string name;
    struct At {
        int file = -1;  // (-1: a define of the list's or the script's)
        std::string from;
        u32 line = 0;
        std::string value;
    };
    std::vector<At> defined;
    std::vector<std::pair<int, u32>> used;  // a file, the first line there
};
struct SrcEdge {
    enum Kind : u8 { kReads, kIncludes, kMacro, kUnit } kind = kReads;
    int from = 0, to = 0;
    u32 line = 0;  // in `from` (kReads, kIncludes), else in `to`, where it is used
    std::vector<std::string> names;  // the macros, the packages
    bool wrong = false;  // it is used before it is read
};
struct SrcProblem {
    std::string file;
    u32 line = 0, col = 0;
    bool warning = false;
    std::string message;
};
struct SrcGraph {
    std::vector<SrcFile> files;  // the lists, the sources in order, and what they include, as each is first met
    std::vector<SrcMacro> macros;  // by name
    std::vector<SrcEdge> edges;
    std::vector<SrcProblem> problems;
};
SrcGraph src_graph(const SrcPlan& plan, const SrcIo& io, std::stop_token stop = {});

// The graph as a diagram tab's page: paths from `root`, the file `chosen` (its path, or "") chosen.
DiagramPage src_graph_page(const SrcPlan& plan, const SrcGraph& g, const std::string& root, const std::string& chosen);

}  // namespace blit
