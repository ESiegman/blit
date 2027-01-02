#pragma once
// A SystemVerilog project's simulation configurations (.blit/sim.json): each
// a simulator (Verilator, Icarus, Questa, Xcelium, VCS or Vivado's xsim)
// with its own file lists, sources, macros, include folders, plusargs and
// options, and one of them the active one. What the configuration says is
// what the language servers are given (its lists read and put together as
// one: filelist.hpp) and what its runs run: the command line for its
// simulator made here, a compile and a run, the run given a test's name
// (+UVM_TESTNAME) and a seed in the simulator's own words (+ntb_random_seed,
// -sv_seed, -svseed, +verilator+seed+). Knows no window.
//
//   { "active": "questa",
//     "submit": "bsub -I -q normal {cmd}",
//     "configs": [
//       { "name": "questa", "simulator": "questa", "filelists": ["rtl.f", "tb/tb.f"],
//         "top": "tb_top", "defines": ["SIM"], "incdirs": ["tb/inc"],
//         "plusargs": ["+UVM_VERBOSITY=UVM_LOW"], "options": ["-timescale=1ns/1ps"],
//         "run_options": ["-voptargs=+acc"], "bin": "/opt/questa/bin", "waves": true,
//         "prepare": "make -C fw", "images": [ { "elf": "fw/fw.elf", "to": "sim/fw.hex" } ] } ] }
#include <functional>
#include <string>
#include <string_view>
#include <vector>

#include "common.hpp"
#include "filelist.hpp"
#include "namedconfigs.hpp"

namespace blit {

struct SimConfig {
    std::string name;
    std::string tool;  // verilator, icarus, questa, xcelium, vcs, xsim (sim_tool_name says them as people do)
    std::vector<std::string> filelists, files;  // from the project's folder (or whole paths)
    std::vector<std::string> defines, incdirs;
    std::vector<std::string> plusargs;               // given to every run
    std::vector<std::string> options, run_options;   // the compiler's, the run's
    std::string top;
    std::string bin;  // the folder its programs are in, ahead of the PATH ("" the PATH's: another install of the simulator)
    // A command of the project's own in place of blit's (make sim ...), with
    // {test}, {seed}, {plusargs}, {top}, {dir} and {filelist} put in.
    std::string command;
    // What comes before each run (a regression: once, before its jobs), from
    // the project's folder: a command of the project's (its firmware built),
    // then the programs made into files that the design's memories read
    // ($readmemh). What they make is what the design is compiled and run with.
    std::string prepare;
    struct Image {
        std::string elf, to;  // from the project's folder, or whole paths
        u32 bits = 32;        // of the memory's words
        std::string base;     // the address it starts at ("": told from the program)
        u64 words = 0;        // how many it has (0: as many as the program takes)
    };
    std::vector<Image> images;
    // Waves written by blit's own run line ("waves": false in the file: none),
    // for the simulators that write none unless told: Questa (vcd file and
    // vcd add -r /*, the design compiled with +acc to keep its signals) and
    // xsim (open_vcd and log_vcd /TOP/*, elaborated with -debug typical), each
    // into waves.vcd in the run's folder, which the wave tab opens as the
    // run ends (sim_waves_file). Verilator, Icarus, Xcelium and VCS dump
    // what the testbench's $dumpfile and $dumpvars say.
    bool waves = true;
    // How often each assertion was triggered, counted in a regression's jobs
    // ("triggers": false in the file: not): the design compiled and run with
    // what its simulator needs for it (sim_count_options).
    bool triggers = true;
    // C sources the design imports through DPI (blit's own, for a
    // co-simulation: cosim.hpp; not in the file), whole paths. Icarus has
    // no DPI: there these are VPI modules, already built.
    std::vector<std::string> c_files;
};

struct SimConfigs {
    std::vector<SimConfig> configs;
    std::string active;
    // A regression's farm: a job's command handed to this ({cmd} the job's
    // command, {name} its name, {log} its log; without {cmd} the command
    // goes after it as one word). It must wait for the job (bsub -I, srun,
    // qsub -sync y), as the job's log is read when it returns.
    std::string submit;
};

// The simulator a name means ("modelsim", "vsim" and "vlog" are Questa;
// "xrun" and "ius" Xcelium; "iverilog" Icarus), "" for none known.
std::string sim_tool_canon(std::string_view name);
std::string_view sim_tool_name(std::string_view tool);  // "Questa", "Xcelium", ...
std::string_view sim_tool_program(std::string_view tool);  // the first program it runs: "vlog", "xrun", ...

// .blit/sim.json read (false, and why, when it is not one); written back.
bool sim_configs_read(std::string_view json, SimConfigs* out, std::string* why);
std::string sim_configs_text(const SimConfigs& c);
// The file itself: loaded, chosen from and changed through namedconfigs.hpp.
inline constexpr NamedKind<SimConfigs> kSimConfigs{{".blit/sim.json"}, sim_configs_read, sim_configs_text};
// The configuration of that name; "" the active one, else the first. Null: none.
const SimConfig* sim_config_find(const SimConfigs& c, std::string_view name = {});

// What of the project's own a run of it runs, for the box that asks to trust
// the folder: a line each for what comes before it, its command, else its
// simulator with the options it is given, and the farm's (`submit`).
std::string sim_config_runs(const SimConfig& c, std::string_view submit = {});

// A configuration's file lists read and put together, with its own sources,
// macros and include folders after theirs (paths from `root`).
FileList sim_config_list(const SimConfig& c, const std::string& root, const FileListIo& io);
// That list flat, as each simulator reads a -f file: +incdir+, +define+,
// -y, -v, +libext+, then the sources, every path whole (files_only: the
// sources alone, as xvlog's -f takes them; its folders and macros are -i and -d).
std::string sim_flat_list(const FileList& fl, bool files_only = false);

// A run of a configuration: its test (+UVM_TESTNAME), its seed, plusargs
// of its own. {test}, {seed} and {job} in the configuration's plusargs and
// run_options are these ("-gSEED={seed}", a VHDL testbench's generic).
struct SimRun {
    std::string test, seed;
    std::vector<std::string> plusargs;
    // A regression's job: the folder what it leaves goes in ({job}; "" none),
    // and whether how often each assertion held is asked of the simulator
    // too (sim_count_options), in a report there or at the log's end.
    std::string job{};
    bool count = false;
};
// What the compile is given for a run that counts ("" a simulator that
// counts by itself, or not at all). Verilator counts the covers that
// svtrigger.hpp puts beside the assertions.
std::vector<std::string> sim_count_options(std::string_view tool);
// The command that writes the design as the simulator's preprocessor has it
// into `out` (what sva_with_triggers is given: "" for a simulator that needs
// no covers put in), and the list to compile that instead: the sources left
// out, for `counted` in their place.
std::string sim_preprocess_command(const SimConfig& c, const std::string& flat, const std::string& out);
std::string sim_counted_list(const FileList& fl, const std::string& counted);
// The seed as the simulator takes it ("-sv_seed 7", "+ntb_random_seed=7").
std::vector<std::string> sim_seed_args(std::string_view tool, std::string_view seed);
// The shell commands that compile the design (`flat`: the flat list's
// path, `dir`: the folder the build goes into) and run it once. The
// compile is "" for a configuration with a command of its own.
std::string sim_compile_command(const SimConfig& c, const FileList& fl, const std::string& flat, const std::string& dir);
std::string sim_run_command(const SimConfig& c, const std::string& flat, const std::string& dir, const SimRun& run);
// The command for what comes before a run ("": nothing does), run in the
// project's folder; `blit`: the program that makes the images (blit
// --memory-image, memimage.hpp). And a command with that before it.
std::string sim_prepare_command(const SimConfig& c, const std::string& blit);
std::string sim_prepared(const std::string& prepare, const std::string& then);
// The line a terminal runs for one run by itself: `compile` ("": it is
// built), then the run, their output kept in sim_run_log too, and the
// status they ended with the line's own (kept through the pipe). A run
// with a folder of its own (run.job) starts with it empty.
std::string sim_logged_run(const SimConfig& c, const std::string& compile, const std::string& flat, const std::string& dir, const SimRun& run);
std::string sim_run_log(const std::string& dir);  // (`dir`/last.log)
// (the same without the configuration's bin put ahead of the PATH)
std::string sim_compile_line(const SimConfig& c, const FileList& fl, const std::string& flat, const std::string& dir);
std::string sim_run_line(const SimConfig& c, const std::string& flat, const std::string& dir, const SimRun& run);
// The dump blit's own run line has the simulator write, in the run's folder
// `dir` (Questa's and xsim's; "" for the others, and for a configuration
// with a command of its own or "waves": false).
std::string sim_waves_file(const SimConfig& c, const std::string& dir);
// A job's command as the farm's submit template has it.
std::string sim_submit(std::string_view submit, const std::string& cmd, const std::string& name, const std::string& log);

}  // namespace blit
