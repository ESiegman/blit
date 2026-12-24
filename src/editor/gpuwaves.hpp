// The GPU's waves as rocgdb lists them (`info threads`; cuda-gdb's warps
// are gpudebug.cpp's), for the Waves view (debugger.cpp): each wave's dispatch, work-group, kernel and place,
// grouped by dispatch, then kernel, then file and line, the wave that
// stopped (gdb's current thread) and its group first.
#pragma once

#include <string>
#include <string_view>
#include <vector>

#include "common.hpp"

namespace blit {

// What a vendor calls its waves and what they are in.
struct GpuWords {
    std::string_view wave = "wave", waves = "waves", group = "work-group", dispatch = "dispatch", dispatches = "dispatches", item = "work-item";
};

struct GpuWave {
    i64 thread = 0;        // gdb's thread number
    std::string unit;      // where it runs, said in the thread's place ("device 0 sm 1 warp 2"); "" the thread's number
    bool current = false;  // gdb's current thread ("*")
    std::string id;        // agent:queue:dispatch:wave ("1:1:1:3")
    std::string dispatch;  // agent:queue:dispatch ("1:1:1")
    std::string group;     // the work-group ("(3,0,0)")
    int index = 0;         // the wave's number in its work-group
    std::string kernel;    // the thread's name, else the frame's function
    std::string frame;     // the frame as gdb says it ("vadd (a=0x..., n=1024)")
    std::string file;      // as gdb says it ("vadd.hip"), "" if none
    u32 line = 0;
};

// `info threads`'s text: its GPU waves, in its order.
std::vector<GpuWave> read_gpu_waves(std::string_view info_threads);

// The Waves view's text: a heading, then each dispatch and kernel, each of
// its places with the count of waves there, and its waves, one a line
// ("(x,y,z)/i  thread N"). *thread_of: each line's gdb thread (0 for one
// that is no wave's, a group's line its first wave's). filter: only the
// waves whose work-group and number ("(3,0,0)/1") have it in them, or with
// a colon, a dispatch's ("1:1:2:"). root: the project's folder, its files
// shown from it ("src/saxpy.hip:12", not rocgdb's whole path).
std::string gpu_waves_text(const std::vector<GpuWave>& waves, const std::string& filter, std::vector<i64>* thread_of, const std::string& root = {}, const GpuWords& words = {});

// rocgdb's `info lanes` (the current wave's): each lane, active or not.
struct GpuLane {
    int lane = 0;
    bool active = false, current = false;
    std::string pos;  // its place in the work-group ("[5,0,0]")
};
std::vector<GpuLane> read_gpu_lanes(std::string_view info_lanes);

// A number gdb printed ("$1 = 0xff", "$3 = 32"); -1 when it is none.
i64 gdb_number(std::string_view printed);
// The same, whole 64 bits ($exec of a wave64 with every lane on is all ones: -1 above); false: none.
bool gdb_number(std::string_view printed, u64* out);

// The lane row of a wave: a cell a lane, eight to a group (a space
// between), lit (\u2588) where exec has the lane, a dot where not.
// *lane_at: each cell's lane, by the cell's column in the row, -1 between.
std::string gpu_lane_cells(u64 exec, int count, std::vector<int>* lane_at);

// rocgdb's `info registers vector`: each register (v0, v1, ...) and its
// lanes' values ("{0x1, 0x2 <repeats 30 times>}" spelled out).
struct GpuVectorRegs {
    std::vector<std::string> names;
    std::vector<std::vector<u32>> values;
    std::vector<bool> missing;  // (by lane, where each was asked alone: those that could not be read)
};
GpuVectorRegs read_vector_registers(std::string_view text);

// rocr-debug-agent's dump (ROCM_DEBUG_AGENT_OPTIONS=--output=FILE): each
// wave's block, the last of a wave that is there twice (it writes them
// again as the queue is torn down).
struct GpuDumpWave {
    std::string name;    // "wave_7"
    std::string pc, kernel, reason;  // "0x7f04...", "bad(float*, int)", "MEMORY_VIOLATION"
    std::string file;    // the source of the instruction it stopped at, as the disassembly says it
    u32 line = 0;
    std::string exec;
    std::string text;    // its whole block
};
std::vector<GpuDumpWave> read_debug_agent_dump(std::string_view text);

// The bytes of gdb's `x/Nxb` (each line an address, a colon, then bytes as
// 0x2a), `count` of them: -1 for those it did not print (it could not read).
std::vector<int> read_gdb_x_bytes(std::string_view text, size_t count);

}  // namespace blit
