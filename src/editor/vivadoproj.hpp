#pragma once
// A Vivado project read (appfpgagen.cpp imports it): what its .xpr says of
// the part, the tops, the files by kind, the include folders and defines.
#include <string>
#include <string_view>
#include <utility>
#include <vector>

namespace blit {

// What a Vivado project (.xpr, XML) says: its part, its design's and
// simulation's tops, and its files by kind, each as a path (its $PPRDIR
// and $PSRCDIR made the project's folder and NAME.srcs in it).
struct Xpr {
    std::string part, top, sim_top;
    std::vector<std::string> sources, sim, constraints, ips, bds, other;  // (bds: block designs; other: memory files...: named, not read)
    std::vector<std::string> incdirs, defines;  // the design's include folders (VerilogDir) and Verilog defines (VerilogDefine: NAME or NAME=value)
};

// What the .xpr's text says, of the project NAME.xpr in the folder dir.
Xpr xpr_read(std::string_view text, const std::string& dir, const std::string& name);

// What importing the project writes beside it (base: NAME.xpr, in dir): each
// file's path from dir, and its text. A file list of its sources (files.f,
// the simulation's after them); a build.tcl that builds it in non-project
// mode; and the script of its own runs. The project's names are words of a
// shell, Tcl or JSON there, whatever is in them.
std::vector<std::pair<std::string, std::string>> xpr_files(const Xpr& x, const std::string& dir, const std::string& base);

// The Build tab's tasks for it, each its label and its JSON, for .blit/tasks.json
// of the working folder: that build, the project's own runs, its testbench in
// xsim. `cwd`: the project's folder from the working one, which the tasks run
// in and are named with ("": the working folder itself).
std::vector<std::pair<std::string, std::string>> xpr_tasks(const Xpr& x, const std::string& dir, const std::string& cwd);

}  // namespace blit
