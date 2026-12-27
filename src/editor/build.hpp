#pragma once
// What a folder builds with: the build systems of C, C++ and HIP (CMake,
// Meson, make, autotools, Ninja), firmware's (ESP-IDF, PlatformIO:
// buildsdk.cpp), Rust's (Cargo: cargo.cpp) and Python's (uv, pip), found from the files in it, and
// the tasks each offers (configure, build, test, run, flash, its own
// targets). The Build tab shows them (appbuild.cpp); any other is
// init.lua's to add, with blit.build.add.
#include <array>
#include <string_view>
#include <string>
#include <vector>

#include "common.hpp"
#include "fsio.hpp"
#include "remote.hpp"
#include "shell.hpp"

namespace blit {

// A run configuration's board (its "board" object in .blit/run.json, data
// as written there; "Choose the probe..." writes probe and serial,
// appprobe.cpp): the probe it is flashed and debugged through, its serial
// port, and what the flashing and debugging parts take from it. Paths are
// as written (from the folder).
struct Board {
    bool set = false;        // the configuration has one
    std::string probe;       // probe.serial: its serial number (or "probe": "SERIAL")
    std::string probe_kind;  // probe.kind: "stlink", "jlink", "cmsis-dap", "esp-usb-jtag", "blackmagic", "ftdi", ... (probes.cpp's table)
    std::string probe_usb;   // probe.usb: "0483:374e", its vendor and product ids
    std::string probe_gdb;   // probe.gdb: a probe's own GDB server port (Black Magic's)
    std::string probe_location;  // (not written) where the probe is plugged in now, as OpenOCD takes it: probe_locate
    std::string port;        // serial.port (or "serial": "PORT"): its console
    int baud = 0;            // serial.baud
    std::string chip, elf, svd;
    // svd.no_read ("svd": {"path": ..., "no_read": ["USART2.DR"]}): registers
    // the Peripherals view does not read unasked, as reading them changes
    // them, besides those blit knows (svd.hpp's svd_mark_reads_change).
    std::vector<std::string> svd_no_read;
    std::string flash;  // flash.tool (or "flash": "TOOL"): "esptool", "openocd", "probe-rs", "jlink", "picotool", "uf2", ... (probes.hpp's kFlashTools)
    std::string debug;  // debug.preset (or "debug": "PRESET")
    // The rest of the debug object (boarddebug.hpp): the gdb (else the one
    // the ELF's machine says), the gdb server's port, QEMU's machine or
    // Renode's platform (else the chip), Renode's script, and the function
    // F5 runs to (else main; app_main on an ESP32).
    std::string debug_gdb, debug_port, debug_machine, debug_script, debug_main;
    // debug.symbols: another image's ELF whose symbols gdb adds once attached
    // (a TrustZone project's other half: the non-secure image beside the
    // secure one, or the other way round), from the project's folder.
    std::string debug_symbols;
    // For a processor in an FPGA (softproj.hpp), whose flash tool programs
    // the FPGA and not the program: gdb loads the program after it (load),
    // once it has run a file of commands that sets the processor system up
    // (init, from the project's folder). QEMU's memory, as its -m takes it.
    bool debug_load = false;
    std::string debug_init, debug_memory;
    // The rest of the flash object (flash.cpp): where a raw .bin goes
    // (address), openFPGALoader's board (-b) or cable (-c), OpenOCD's
    // interface and target scripts, J-Link's and pyOCD's device (else the
    // chip), dfu-util's alternate setting, a boot loader's speed for avrdude (baud), the USB ids openFPGALoader looks for (usb), pgrcmd's chain file (.xcf), xsdb's
    // script (.tcl), the
    // flash part Vivado writes an FPGA's flash as (cfgmem: its name in
    // get_cfgmem_parts); and an FPGA's bitstream (else the newest the build made).
    std::string flash_address, flash_board, flash_cable, flash_interface, flash_target, flash_device, flash_alt, flash_usb, flash_xcf, flash_script, flash_cfgmem, flash_baud;
    bool flash_only = false;    // an FPGA loaded through its flash alone (flash.sram false): the board, or its bootloader, has no way into its SRAM
    bool under_reset = false;   // connected to under reset (flash.under_reset, or "Flash the board, connecting under reset" for one flash)
    bool debug_under_reset = false;  // its debugging connects under reset too (debug.under_reset, else flash.under_reset; "Debug the board, connecting under reset" for one session)
    // What its flash holds besides (flashlayout.hpp): "flash": { "size":
    // "16M", "mapped": "0x20000000" (where the processor reads it), "parts":
    // [{ "name", "file" (none: room kept), "at", "room" }] }.
    struct FlashPart {
        std::string name, file, at, room;
    };
    std::vector<FlashPart> flash_parts;
    std::string flash_size, flash_mapped;
    std::string flash_sectors;  // its erase sectors, for a flash of only those that changed (flash.hpp's flash_sectors: "off" none)
    std::string bitstream;
    // Its RTT channels and semihosting output as tabs (rtt.hpp): "rtt": true,
    // or { "port" (channel 0's server, n's at port + n; else free ports), "channels" (the up-channels a
    // tool that does not list them serves: [0]), "address" (the control
    // block's, else the ELF's _SEGGER_RTT), "defmt" (true or false: else
    // when the ELF has .defmt) }; "semihosting": true, or { "port" }.
    bool rtt = false, semihosting = false;
    int rtt_port = 0, semihosting_port = 0;
    std::vector<int> rtt_channels;
    std::string rtt_address, rtt_defmt;  // (defmt: "", "on", "off")
    std::string semihosting_defmt;       // semihosting's output is defmt's frames (defmt-semihosting): "on"
    // Its SWO trace (itm.hpp): "swo": { "cpu_hz" (the core's clock, which
    // the TPIU divides: needed), "baud" (the pin's, 2000000), "port" (where
    // OpenOCD serves it, else a free port), "pc_sampling", "exceptions"
    // (true unless false) }.
    // What its PPK2's logic inputs are wired to (energy.hpp's regions):
    // "ppk2": { "D0": "radio send", "D3": "sensor read" }.
    std::array<std::string, 8> ppk2_inputs;
    bool swo = false, swo_pc = true, swo_exceptions = true;
    u64 swo_cpu_hz = 0;
    int swo_baud = 0, swo_port = 0;
    // What a project's own SDK says of it (buildsdk.cpp; never written in
    // run.json): the folders its tools are in, looked in after the PATH
    // (ESP-IDF's Python environment, where its esptool is), and that the
    // firmware on it is reset into its boot ROM by a 1200 baud touch of its
    // serial port (Arduino's cores for the RP2040, which picotool cannot
    // reset), done before picotool runs.
    std::vector<std::string> tool_dirs;
    bool touch = false;
    // Its device actions (boardactions.hpp): "actions": { "irreversible":
    // true } lets those that cannot be undone (read-out protection level 2,
    // an eFuse burnt) be asked for; without it they are refused.
    bool irreversible = false;
    // An FPGA's block RAM a program is put into, in its finished bitstream
    // (bram.hpp): "memory": { "program" (else its elf), "placed" (what the
    // design was placed with: the file its $readmemh reads), "design" (what
    // the tool takes: the .asc, .config or .mmi, else the newest), "build"
    // (the task that builds the program alone), "instance" (which memory of
    // an .mmi's), "base" (the address its first word is at), "width" (a
    // word's bits), "tool", "pack" (more options for the packer) }.
    struct Memory {
        std::string program, placed, design, build, instance, base, tool;
        int width = 0;
        std::vector<std::string> pack;
    } memory;
    // What is on its bench, for hardware tests and other scripts, which use
    // it by what it is for (docs/plugins.md, "Hardware"): "bench": { "power":
    // "ppk2", "can": "can0", "usb_power": "uhubctl:1-1.4:2", "instruments":
    // { "supply": "192.168.1.50" }, "values": {...} }, as JSON, for Lua.
    std::string bench;
    // A Zephyr build's (zephyrproj.hpp), flashed and debugged with west
    // ("flash": "west", "debug": "west"): "west": { "build": "build" (its
    // build folder), "flash": "jlink", "debug": "openocd" (the runner for
    // each; else the build's own that goes with the probe) }.
    struct West {
        std::string build, flash, debug;
        // (What the build says, not written in run.json: its runners and the
        // two it uses, and ZEPHYR_BASE where the folder is in no workspace.)
        std::vector<std::string> runners;
        std::string usual_flash, usual_debug, base;
    } west;
    // The gdbs of the project's own SDK, looked for before the PATH's (a
    // finder's; never written in run.json): NAME or NAME:py, taken only
    // when it has the Python blit debugs through.
    std::vector<std::string> sdk_gdbs;
};

// A board's probe as probe-rs's --probe takes it: VID:PID:SERIAL, or VID:PID
// with no serial number ("": the board does not say its ids).
inline std::string probe_rs_probe(const Board& b) {
    if (b.probe_usb.size() != 9) return {};
    return b.probe.empty() ? b.probe_usb : b.probe_usb + ":" + b.probe;
}

// The flash tools' names the board object takes (flash.cpp's table).
inline constexpr std::string_view kFlashTools[] = {"esptool", "openocd", "probe-rs", "jlink", "picotool", "uf2", "dfu-util", "pyocd", "stm32cubeprogrammer", "openfpgaloader", "vivado", "iceprog", "ecpprog", "icesprog", "tinyprog", "quartus", "pgrcmd", "xsdb", "west", "avrdude", "bossac", "teensy_loader_cli", "wlink", "wchisp", "mspdebug"};
// And for its debug preset (boarddebug.hpp).
inline constexpr std::string_view kDebugPresets[] = {"probe-rs", "openocd", "jlink", "esp", "blackmagic", "pyocd", "qemu", "renode", "wokwi", "hw_server", "west", "simavr", "mspdebug"};

// How a service (a task that goes on running while others use it) is known
// to answer: every one of these that is given, else as soon as it has
// started.
struct ServiceReady {
    int port = 0;         // something listens on it, on the machine the service runs on
    std::string url;      // it answers (with less than 400)
    std::string command;  // it exits with 0 (a line for sh, in the folder)
    std::string output;   // a line of what the service prints matches (commonregex.hpp)
    std::string file;     // it is there (a socket, a pid file), from the folder
    u32 timeout_s = 60;   // the longest that a task waits for it
    bool any() const { return port || !url.empty() || !command.empty() || !output.empty() || !file.empty(); }
};

struct BuildTask {
    std::string system;  // "CMake", "Make", ...
    std::string name;    // "Build", "Test (build)", "make install"
    std::string cmd;     // run by sh in the folder
    std::string cwd;     // relative to the folder; empty: the folder itself
    bool def = false;    // the one the Run button runs, until another is chosen
    // A run configuration's (.blit/run.json): what it runs, for Debug,
    // Profile and the tests to take as theirs.
    bool config = false;
    std::string program;           // its full path (from the folder's, when written relative)
    // What is flashed and debugged: its board's ELF, else its program, whole (`root`: the project's folder).
    std::string elf(const std::string& root) const { return path_in(root, board.elf.empty() ? program : board.elf); }
    std::string args;              // as one line, as a shell splits it
    std::string matlab;            // a MATLAB run configuration's statement (`program` its matlab): F5 and Record use MATLAB's own
    std::string python;            // a Python program's or module's: the words that run the project's Python (Builds::python_put), for a shell on its machine; "" python3.
                                   // (A finder's task: those `cmd` runs it with, for with_python to change.)
    std::vector<std::string> env;  // "NAME=value" (a run configuration's: its own, then the environment chosen's)
    std::vector<std::string> own_env;  // (a run configuration's own, before the environment chosen)
    std::string before;           // a task of the Build tab's to run first (its name)
    // What else it needs first, by name (taskplan.hpp): a service among them
    // is started, unless it runs already, and waited for until it answers;
    // any other is run, and has to go well.
    std::vector<std::string> needs;
    bool service = false;  // it is one (always `lasting` too)
    ServiceReady ready;
    // The files it is run again for as they change ("Rerun a task when files
    // change…"), as globs from the folder; those after a ! are left out.
    std::vector<std::string> watch;
    // What is asked for as it is run, and put after its command: a just
    // recipe's parameters, as they are to be typed ("TARGET MODE=debug").
    std::string asks;
    // init.lua's patterns its output is read with (blit.build.matcher): those
    // named; empty, all of them; {"none"}, nothing in it is a problem.
    std::vector<std::string> problems;
    // Its "debug" (F5's): the debugger ("lldb-dap", "gdb", "debugpy", or a
    // command line; empty: the machine's own), "launch" or "attach", the
    // arguments laid over those blit sends (an object's JSON text), commands
    // the debugger runs once the session has started, and where the
    // program's input and output go ("terminal", "debug"; empty: decided).
    struct Debug {
        std::string adapter, request, arguments, console;
        std::vector<std::string> after;
        // debug.chain: the run configurations whose sessions start after this
        // one's, in order, each once the one before has first stopped (another
        // core, another image): all in the Debug tab's Sessions.
        std::vector<std::string> chain;
    } debug;
    // A task of .blit/tasks.json's: one that runs long (a simulation, a
    // synthesis: its own output tab, which other runs leave alone, asked
    // about before anything ends it, its time on the Run button), and the
    // kind of work it is (one of kTaskKinds; empty: none said).
    bool lasting = false;
    std::string kind;
    std::string shown;  // (a flash's: its tool's command, the shell around it left out, the first line of its tab)
    // (its "board", if it has one; on a task of a finder's that is no
    // configuration and runs no action of blit's, the board its command
    // writes or reads through a tool of its own, PlatformIO's upload or
    // on-target tests: a serial tab on its port lets go of it while it runs)
    Board board;
    // A run configuration's "crash": its firmware's own panic formats, Lua
    // patterns whose lines are a crash dump's addresses (crashscan.hpp).
    std::vector<std::string> crash;
    // What runs first, in the same shell, and is not shown on its row: an
    // SDK's environment (ESP-IDF's tools put on the PATH, PlatformIO's pio).
    std::string setup;
    // How the tool its command runs is told the serial port, where the
    // project names none and the tool finds none itself (arduino-cli's
    // upload: "-p"): put after the command, with the port the board is on.
    std::string port_option;
    // A task that is blit's own rather than a command (ESP-IDF's and
    // PlatformIO's): "flash", the board flashed as "Flash the board" does,
    // or "monitor", its serial port opened in a serial tab; `board` and
    // `program` are its firmware's, `firmware` its name ("hello_world"),
    // and `before` the task that builds it.
    std::string action, firmware;
    // A task that asks first which (idf.py set-target): each choice's name
    // and the command it runs.
    std::vector<std::pair<std::string, std::string>> choices;
    // Or its choices are what a command prints, a line each, run when the
    // task is (west's boards: half a second, never spent on opening the
    // folder): `choices_from` that command, and `cmd` what is run for the
    // one chosen, its name in place of ${choice}, and of ${choice_dir} with
    // "_" for each "/".
    std::string choices_from;
    // A configuration whose program is run by another command (west's, which
    // starts its QEMU), not as a program of this machine's: that command.
    std::string launcher;
    // Its program is typed into (menuconfig): its tab has the keyboard.
    bool keys = false;
    // What it needs that the folder's machine does not have ("ESP-IDF is
    // not installed on lab ..."): said on its row and when it is run, in
    // place of running it. And what blit can install to mend that
    // (missing_note's key), "" nothing.
    std::string missing;
    std::string install;
    // From another tool's files (.vscode's tasks.json and launch.json):
    // run, and debugged, only in a folder trusted (trust.hpp).
    bool foreign = false;
};

// The folder's own tasks, from the folder.
inline constexpr const char* kTasks = ".blit/tasks.json";
// What a task may say it is: flashing a board, programming an FPGA, a
// synthesis, a simulation, a GPU profile.
inline constexpr const char* kTaskKinds[] = {"flash", "program", "synthesis", "simulation", "gpu-profile"};
// The tasks in root's .blit/tasks.json: { "tasks": [ { "label", "command"
// (a line for sh), "args" (a list of words, each quoted as it needs), "cwd"
// (from the folder), "env" (an object), "problems" (as BuildTask's: a list,
// or "none"), "long" (true or false), "kind" (one of kTaskKinds) } ] } (or
// that list alone). `problem` says what is wrong with the file, if anything is.
std::vector<BuildTask> read_tasks(const std::string& root, std::string* problem);
// What the project says a build in a clean environment has besides the
// system's own (tasks.json's "clean"): folders on its PATH, and variables
// kept from the shell's by name.
struct CleanNeeds {
    std::vector<std::string> path, keep;
};
CleanNeeds read_clean_needs(const std::string& root);
// What a task's command may name, as ${file}, ${line}, ${word},
// ${selection} and ${workdir} (and ${fileDirname}, ${fileBasename} and
// ${fileBasenameNoExtension}, from the file): the file in front and its
// cursor's line (from 1), the word there, what is selected, the folder
// (on another machine, the paths there).
struct TaskVars {
    std::string file, line, word, selection, workdir;
};
// A command line with those put in, each quoted for sh as the place it is
// in needs (bare, in '...' or in "..."); \${file} and names not among
// them (${HOME}) are left for sh.
std::string with_vars(std::string_view cmd, const TaskVars& vars);
// The same in a text that no shell reads (a program's path, a folder, a
// variable's value): put in as they are. With no file in front, the file's
// are left as written.
std::string with_vars_plain(std::string_view text, const TaskVars& vars);

// The names a BuildTask::choices_from printed (a line each, sorted, each
// once; a line with a space or a colon in it is something else it said, but
// for a label of Bazel's, "//src:app"),
// and its command for the one chosen.
std::vector<std::string> choices_listed(std::string_view out);
std::string with_choice(std::string_view cmd, std::string_view choice);

// Where a folder's run configurations are, from the folder.
inline constexpr const char* kRunConfigs = ".blit/run.json";
// An entry (its JSON) put at the end of a list of such a file ("configurations"
// of run.json, "tasks" of tasks.json), the rest of its text kept as it is
// written; an empty text becomes a file with it alone. False, and why.
bool json_list_add(std::string* text, std::string_view list, const std::string& entry, std::string* why);
// The same of several, each with its name (its `key`: "label", "name"), those
// the list has by that name already left out: how many were added, or -1, and why.
int json_list_add_new(std::string* text, std::string_view list, std::string_view key, const std::vector<std::pair<std::string, std::string>>& entries, std::string* why);
// The run configurations in root's .blit/run.json: { "configurations": [ {
// "name", "program", "matlab" (in place of "program": a statement for
// `matlab -batch`, matlab.hpp), "args" (a list, or one line), "env" (an object),
// "cwd" (from the folder), "build" (a task to run first), "needs" (as a task's), "problems" (as
// BuildTask's: a list, or "none"), "debug" (as BuildTask::Debug: "adapter"
// a name or a command line, or a list of its words; "request"; "arguments",
// an object; "after", a list; "console"), "board" (as Board), "crash" (a
// Lua pattern, or a list of them: as BuildTask's) } ] }. `problem` says
// what is wrong with the file, if anything is.
struct RunEnvironments;
std::vector<BuildTask> read_run_configs(const std::string& root, std::string* problem, RunEnvironments* environments = nullptr);

// run.json's "environments": { NAME: { VARIABLE: value, ... } }, each a
// set of variables laid over every configuration's own (for Run, Debug,
// Profile and the tests), one chosen at a time in the Build tab, so that
// validation, a HUD or a trace is a choice rather than a copy of each
// configuration. A capture preset among them: "capture": "metal" (the
// program run with MTL_CAPTURE_ENABLED=1, and "Capture a frame" takes one
// with gpucapture, into the project's "captures", fsio.hpp's project_state), or "capture": "rocm" (Run runs
// the program with ROCm's rocr-debug-agent, whose dump of a GPU fault is
// opened after the run fails).
struct RunEnvironment {
    std::string name, capture;
    std::vector<std::string> env;  // "NAME=value"
};
struct RunEnvironments {
    std::vector<RunEnvironment> list;  // (in the file's order)
};
inline constexpr const char* kCaptures = "captures";  // where captures go (fsio.hpp's project_state)
inline constexpr const char* kGpuDumps = "gpu-dumps";  // where rocr-debug-agent's dumps go ("capture": "rocm"; project_state's)
inline constexpr const char* kGpuDumpWord = "blit-gpu-dump";  // (the run's word before its dump's file)
// A command that starts with the Python `was` (after any variables it is
// given), with `now` in its place; any other, as it is.
std::string with_python(const std::string& cmd, const std::string& was, const std::string& now);

// The file a run's rocr-debug-agent writes its dump to, as its command
// says ("capture": "rocm"'s, or ROCM_DEBUG_AGENT_OPTIONS's --output=FILE;
// a whole path, or from where it ran); "" when none.
// `preset`: whether it is the preset's, whose program's pid is beside it.
std::string gpu_dump_of(std::string_view cmd, bool* preset = nullptr);
// A run configuration in an environment (null: none): its env, its own and
// then the environment's, and what the Run button runs, as
// read_run_configs makes it (`root`: the folder, for the captures' place).
void run_in_environment(BuildTask& t, const RunEnvironment* e, const std::string& root);
// A run configuration that runs Python (a .py file, a module, or one that
// debugpy debugs): with the project's, not as a program of its own.
bool runs_python(const BuildTask& t);
// The folder `cwd` names, from the project's: "" the project's, a whole path
// (or ${fileDirname}, the file in front's) itself, on the project's machine.
std::string folder_in(const std::string& root, const std::string& cwd);
// (sh_word: shell.hpp.)
// A project's configure presets (CMakePresets.json's and
// CMakeUserPresets.json's, hidden ones left out), and one's binaryDir
// (relative to the folder, the macros that can be known here filled in;
// "" if it cannot be).
std::vector<std::string> cmake_preset_names(const std::string& root);
std::string cmake_preset_dir(const std::string& root, std::string_view preset);
std::string cmake_build_preset_dir(const std::string& root, std::string_view preset);  // (a build preset's: its configure preset's)
// A configure preset's toolchain file, through what it inherits (its
// ${sourceDir} filled in, a relative one made whole); "" if it has none.
std::string cmake_preset_toolchain(const std::string& root, std::string_view preset);
// A configure preset's environment ("NAME=value"), through what it
// inherits, CMake's macros in its values filled in ($env{}, $penv{},
// ${sourceDir}, ${presetName}); and the visible preset whose binaryDir is
// `dir` (as cmake_preset_dir gives it), "" for none.
std::vector<std::string> cmake_preset_env(const std::string& root, std::string_view preset);
std::string cmake_preset_of_dir(const std::string& root, const std::string& dir);

// The built-in systems' names, in the order they are looked for.
const std::vector<std::string>& build_systems();
// A source file with no project (loosefile.hpp): the system of the task that
// runs the one in front ("${file}", the folder's own as its choices), and
// what runs a file (`path` in full, here or on another machine) in `root`,
// what it needs read now unless `unread`: "" for one that blit does not run alone.
inline constexpr const char* kLooseSystem = "File";
// Whether a folder's tasks are none of a project's: that one, scripts that
// name their own needs. (A run configuration makes it one.)
bool only_loose(const std::vector<BuildTask>& tasks);
std::string loose_command(const std::string& root, const std::string& path, bool unread = false);
// The tasks of every system found in root, whose entries are `files`
// (files may be read; on another machine that is a round trip each).
// Systems named in `hidden` are not looked for.
std::vector<BuildTask> detect_builds(const std::string& root, const std::vector<FsEntry>& files, const std::vector<std::string>& hidden = {});

// A task's command where nothing has been built or configured yet (a copy of
// the project for a build in a clean environment): what its build folder
// is configured with first, which the task as it was found left out.
std::string build_from_nothing(const std::string& root, const BuildTask& t);

// just's and pixi's finders (taskfiles.cpp).
bool find_just(const std::string& root, const std::vector<FsEntry>& files, std::vector<BuildTask>& out);
bool find_pixi(const std::string& root, const std::vector<FsEntry>& files, std::vector<BuildTask>& out);

// ESP-IDF's and PlatformIO's finders (buildsdk.cpp): root's tasks added to
// `out` if it is such a project (true). A worker's calls: the SDK is
// looked for on the folder's machine (once there, then kept).
bool find_esp_idf(const std::string& root, const std::vector<FsEntry>& files, std::vector<BuildTask>& out);
bool find_platformio(const std::string& root, const std::vector<FsEntry>& files, std::vector<BuildTask>& out);
// Zephyr's applications (buildzephyr.cpp): west's build, flash and debug.
bool find_zephyr(const std::string& root, const std::vector<FsEntry>& files, std::vector<BuildTask>& out);
// An Arduino sketch's (a folder with its own NAME.ino: arduino-cli's) and a
// MicroPython board's files (main.py or boot.py that use machine, or a
// MicroPico or Pymakr project: mpremote's).
bool find_arduino(const std::string& root, const std::vector<FsEntry>& files, std::vector<BuildTask>& out);
bool find_micropython(const std::string& root, const std::vector<FsEntry>& files, std::vector<BuildTask>& out);
// A chip design's: the flow its settings are for (asicflow.cpp).
bool find_asic(const std::string& root, const std::vector<FsEntry>& files, std::vector<BuildTask>& out);
// An Arduino board's FQBN as blit's board's chip: "esp32s3", "rp2040",
// "rp2350", "stm32" ("" for one it does not know).
std::string arduino_chip(std::string_view fqbn);
// Why ESP-IDF cannot be used on the machine of `where` (a folder, here or
// "ssh://host/..."): "ESP-IDF is not installed on lab (not in IDF_PATH, ~/esp
// or ~/.espressif)"; "" where it is. (A worker's call, kept as find_esp_idf's.)
// (needs: missing_note's key of what blit can install to mend it, for a chip.)
std::string esp_idf_missing(const std::string& where, std::string_view target = {}, std::string* needs = nullptr);

// What the Build tab, the Run button and the status bar draw from: counted
// up as they change, and how many errors and warnings the runs have (the
// app's own, so that the status bar asks at every key with no pointer).
struct BuildCounts {
    u64 gen = 1;       // what the Build tab or the Run button shows may have changed
    u64 prob_gen = 1;  // the problems changed
    u32 errors = 0, warnings = 0;
};

// Whether the folder a shell is in is a uv project, as its test: a uv.lock,
// or uv named in pyproject.toml (its build backend, or a [tool.uv] table).
inline constexpr const char* kUvProjectSh = "{ [ -e uv.lock ] || grep -q -e uv_build -e '\\[tool\\.uv' pyproject.toml 2>/dev/null; }";

}  // namespace blit
