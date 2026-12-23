#pragma once
// A simulation configuration (svconfig.hpp) made one to be debugged: its
// sources with blit's calls in them where its simulator needs those
// (simprobe.hpp), what is written into blit's folder for it, and the
// commands that build it and start it held. Pure: the caller reads, writes
// and runs.
#include <map>
#include <string>
#include <string_view>
#include <vector>

#include "common.hpp"
#include "filelist.hpp"
#include "simprobe.hpp"
#include "simstop.hpp"
#include "svconfig.hpp"

namespace blit {

struct SimDebugAsk {
    SimConfig config;
    std::string root;  // the project's folder, which the simulation runs in
    std::string dir;   // blit's own for this configuration
    SimRun run;
    // Sources to do less to, as the simulator would not have them otherwise:
    // 1 no stops at continuous assignments, 2 left as they are.
    std::map<std::string, int> less;
};
struct SimDebugBuild {
    SimWay way = SimWay::kNone;
    std::string top;
    ProbeDesign design;
    std::vector<std::pair<std::string, std::string>> files;  // to be written: path, text
    std::vector<std::pair<std::string, std::string>> left;   // the sources without stops: path, why
    std::string compile;  // the commands, for sh, run in `root`
    std::string plain;    // the design as it is compiled alone, to tell its own errors ("" where nothing is written in it)
    std::string run;
    std::string waves;    // the dump it writes as it goes ("": none)
    std::string rerun;    // GHDL's: another run that writes the waves to {file} as far as {time} ("": none needed)
};
// False, and why: it cannot be stopped, or its sources cannot be read.
bool sim_debug_build(const SimDebugAsk& ask, const FileListIo& io, SimDebugBuild* out, std::string* why);
// Whether a line that a compiler said is nothing of the design's: make's own,
// or about blit's calls.
bool sim_build_chatter(std::string_view line);
// The sources a compiler's messages name errors in ("a.sv:12: error").
std::vector<std::string> sim_blamed(std::string_view log, const std::vector<std::string>& sources);
// The simulator's side of the calls (simdbg/blit_simdbg.c).
std::string_view sim_debug_source();

}  // namespace blit
