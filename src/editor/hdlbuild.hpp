#pragma once
// The Build tab's tasks for hardware written in a language that writes
// Verilog (hdlgen.hpp): a Veryl project's, with its own tests and their
// waves; a SpinalHDL project's programs, each that writes Verilog or
// simulates, run through sbt or mill; an Amaranth project's components,
// each written as Verilog, and its simulations. How a folder is known to be
// such a project is here too (hdlgen.hpp's languages ask it). Reading here,
// none of their tools run.
#include <functional>
#include <string>
#include <string_view>
#include <vector>

#include "build.hpp"
#include "fsio.hpp"

namespace blit {

// Whether a folder is a project of each: the names in it, and a file's text.
using ReadNamed = std::function<std::string(const std::string&)>;
bool veryl_project(const std::vector<std::string>& names, const ReadNamed& read);
bool spinal_project(const std::vector<std::string>& names, const ReadNamed& read);
bool amaranth_project(const std::vector<std::string>& names, const ReadNamed& read);
// Whether a Python source uses Amaranth: it imports it.
bool amaranth_text(std::string_view text);

// Each adds its tasks for the project at root, whose top folder's entries
// are `files`; false if it is no such project.
bool find_veryl(const std::string& root, const std::vector<FsEntry>& files, std::vector<BuildTask>& out);
bool find_spinal(const std::string& root, const std::vector<FsEntry>& files, std::vector<BuildTask>& out);
bool find_amaranth(const std::string& root, const std::vector<FsEntry>& files, std::vector<BuildTask>& out);

// The programs of a Scala source: each object with a main of its own, by
// its whole name (counter.TopVerilog), and what it does.
struct ScalaProgram {
    enum Does : u8 { kRuns, kGenerates, kSimulates } does = kRuns;
    std::string name;
};
std::vector<ScalaProgram> scala_programs(std::string_view text);

// The tests a Veryl source declares: #[test(NAME)].
std::vector<std::string> veryl_tests(std::string_view text);

// An Amaranth source: whether it simulates, writes Verilog itself when it
// is run, and the components it has that can be made with no arguments.
struct AmaranthSource {
    bool simulates = false, writes = false;
    std::vector<std::string> components;
    std::vector<std::string> uses;  // (what its classes call by a name with a capital: those they have instances of)
};
AmaranthSource amaranth_source(std::string_view text);

// The Python that writes a component of a file as Verilog, given to -c,
// with the file, the component and the Verilog's path after it.
std::string amaranth_verilog_script();

}  // namespace blit
