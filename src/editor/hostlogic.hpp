#pragma once
// An application's logic built for this machine, with its calls to the
// hardware layer made on a real board: what is known of it with no window.
// The project's configurations (.blit/hostlogic.json), and a build of one:
// the hardware layer read from its headers (hwlayer.hpp), the C that carries
// its calls written for both sides, and the logic compiled, only what a
// change reaches. What makes the calls is boardcalls.hpp's.
//
//   { "active": "thermostat",
//     "configs": [
//       { "name": "thermostat",
//         "logic": { "sources": ["app/main.c", "app/control.c"], "incdirs": ["app"] },
//         "hardware": { "headers": ["hal/hal.h"], "board_files": "board/calls", "slow_ms": 5,
//                       "calls": { "delay_ms": "here", "fifo_read": { "data": "out[8]", "slow_ms": 20 } } },
//         "link": "serial:/dev/ttyACM0 115200" } ] }
//
// "link": "serial" (the board's port), "serial:PORT SPEED", "probe" (the
// board's), or a server that runs already, "gdb:HOST:PORT" or
// "openocd:HOST:PORT". Over a probe "elf" is the board's program (none: the
// board's run configuration's).
#include <map>
#include <set>
#include <stop_token>
#include <string>
#include <string_view>
#include <vector>

#include "boardcalls.hpp"
#include "common.hpp"
#include "hwlayer.hpp"
#include "loopback.hpp"
#include "namedconfigs.hpp"

namespace blit {

struct HostLink {
    enum Kind : u8 { kSerial, kProbe };
    Kind kind = kSerial;
    std::string port, speed;  // kSerial: "/dev/ttyACM0", "115200 8N1" ("": the board's)
    std::string server;       // kProbe: ProbeMemory's kind of one that runs already ("": the board's preset says)
    LoopbackEnd end;
};
bool host_link_read(std::string_view text, HostLink* out);

struct HostLogic {
    std::string name;
    // The logic: its sources, compiled by blit with `compiler` (C++ ones with
    // `cxx`); or a command of the project's own that makes `program`, with
    // {files} put in (the two sources blit adds).
    std::vector<std::string> sources, incdirs, defines, cflags, ldflags, args;
    std::string compiler = "cc", cxx = "c++";
    std::string build, program;
    // The hardware layer.
    std::vector<std::string> headers;
    std::string board_files = "board_calls";  // the folder the board's side is written in
    CallLimits limits;
    int answer_ms = 5000;
    std::map<std::string, HwSaid> said;
    // The board.
    std::string link = "serial";
    std::string board;  // a run configuration's name ("": the chosen one)
    std::string elf;
};
struct HostLogics {
    std::vector<HostLogic> configs;
    std::string active;
};
bool hostlogics_read(std::string_view json, HostLogics* out, std::string* why);
std::string hostlogics_text(const HostLogics& c);
inline constexpr NamedKind<HostLogics> kHostLogics{{".blit/hostlogic.json"}, hostlogics_read, hostlogics_text};  // (the file itself: namedconfigs.hpp)
std::string hostlogic_runs(const HostLogic& c);  // what of the project's own a run of it runs, for the box that asks to trust the folder
const HostLogic* hostlogic_find(const HostLogics& c, std::string_view name = {});  // ("": the active one, else the first; null: none)

// ---------------------------------------------------------------- a build

std::string hostlogic_folder(const std::string& root, const HostLogic& c);  // a run's: .blit/hostlogic/NAME

struct HostLogicBuild {
    bool ok = false;
    std::string why;            // what went wrong, in a sentence
    std::string output;         // what the compiler said
    HwLayer layer;              // (as far as it was read)
    bool board_new = false;     // the board's side is not what it was: its program is to be built again
    bool program_new = false;   // the logic's program is not what it was
    std::string program;        // its path, whole
    size_t compiled = 0;        // how many sources were
    std::set<std::string> reads;  // the files it was made from, whole paths (a command of the project's own: the headers alone)
};
// On a worker thread. Nothing is compiled whose sources, headers and
// command are what they were.
HostLogicBuild hostlogic_build(const std::string& root, const HostLogic& c, std::stop_token stop = {});

// Its first part alone, nothing compiled and nothing of the project's
// written: the hardware layer as it is read (HostLogicBuild's ok, why,
// output and layer).
HostLogicBuild hostlogic_layer(const std::string& root, const HostLogic& c, std::stop_token stop = {});
// Whether a C source defines a function (not only calls or declares it).
bool hostlogic_defines(std::string_view source, std::string_view function);

// The files a compiler's list of dependencies (-MMD) names, but for the target.
std::vector<std::string> deps_read(std::string_view text);
// What the linker's complaints about the layer's functions come from, a sentence each.
std::string hostlogic_link_words(std::string_view output, const HwLayer& layer);

// The files of the board's side as they are in the project: name and text.
std::vector<std::pair<std::string, std::string>> hostlogic_board_files(const HwLayer& layer, const std::vector<std::string>& include);

// Where the board's program has blit's mailbox, by its ELF; false, and why.
bool hostlogic_box(const std::string& elf, u64* at, bool* big, std::string* why);

}  // namespace blit
