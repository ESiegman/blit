// The GPU debuggers blit drives, one row each (rocgdb for AMD's, cuda-gdb
// for NVIDIA's), as the debugger (debugger.cpp) asks for things: how a
// program is known to need it, how it is started, its commands for the
// waves, the lanes, the registers and the memory, and the readers of what
// they say. A vendor's words are its own: a wave is a warp to CUDA, a
// work-group a block.
#pragma once

#include <span>
#include <string>
#include <string_view>
#include <vector>

#include "common.hpp"
#include "gpuwaves.hpp"

namespace blit {

// The current wave's lanes: which are on (exec, where known: all ones is a
// whole wave64), how many, the one in focus, and what went wrong in one.
struct GpuLanes {
    u64 exec = 0;
    bool known = false;
    i64 count = -1, current = -1;
    std::string exception;  // ("Warp Illegal Address", in lane `fault`)
    int fault = -1;
};

struct GpuDebugger {
    std::string_view name;   // "rocgdb": the program, and what it is called
    std::string_view api;    // whose failed calls it stops at ("HIP")
    std::string_view code;   // what programs with its code have in them, as grep's pattern
    std::string_view mark;   // a wave's among the names of DAP's threads ("AMDGPU Wave")
    GpuWords words;
    // What sh runs before it is looked for; the folders it is in where it is
    // not on the PATH (sh words, a variable's left out when it is not set);
    // and its arguments before "-i dap" (Python code, for one that needs it).
    std::string (*prepare)();
    std::string_view places;
    std::string (*arguments)();
    std::string_view needs;  // (which of it can do this, said of one that cannot: "" any)

    // Each: the commands asked, in turn, and the reader of what they said.
    std::vector<std::string> waves;
    std::vector<GpuWave> (*read_waves)(std::span<const std::string> said);
    std::vector<std::string> lanes;
    GpuLanes (*read_lanes)(std::span<const std::string> said);
    std::string positions;  // (each lane's place in its work-group)
    std::vector<GpuLane> (*read_positions)(std::string_view said);
    // The command that chooses a wave's lane (-1: the wave, on the lane it is
    // on; "" where its thread's frames do). framed: commands about a wave are
    // sent with the frame shown, which is in it; not where a frame is one
    // lane's, and asking with it would go back to that lane.
    std::string (*choose)(const GpuWave& wave, int lane);
    bool framed = true;
    // The vector registers: one answer for all of a wave's lanes, or (each)
    // one asked in every active lane in turn.
    std::string registers;
    bool registers_each = false;
    GpuVectorRegs (*read_registers)(std::string_view said);

    // "Show the GPU's dispatches": the lists, each under its title, and the
    // dispatch a line of the first names ("1:1:2", "" none).
    struct Section {
        std::string_view title, command;
    };
    std::vector<Section> sections;
    std::string (*dispatch_of)(std::string_view line);

    std::string_view stop_at_errors;  // the command that stops the program where a call of `api` fails
    std::string_view error_frame;     // the function it stops in then,
    std::string_view error_value;     // and what prints the error ("": nothing does)
    // Its address spaces, as typed ("local#0x10") and as `x` reads one ("":
    // the global one), and that of a pointer it printed (false: it says
    // none). own_memory: DAP's own requests reach the program's memory
    // alone, so a wave's is read by command, global too, and a pointer is
    // printed for its space (DAP's answer leaves out its type).
    std::vector<std::string_view> spaces;
    std::string_view spaces_hint;
    std::string (*read_bytes)(std::string_view space, std::string_view address, u64 count);
    bool (*pointer_space)(std::string_view printed, std::string* space, std::string* rest);
    bool own_memory = false;
};

std::span<const GpuDebugger> gpu_debuggers();
// By what the script below said: the one started ("blit-debugger: gdb
// (rocgdb)"; none: not a GPU's), and what is to be said of one the program
// needs that is not there, or is too old ("": nothing).
const GpuDebugger* gpu_debugger_started(std::string_view errors);
std::string gpu_debugger_trouble(std::string_view errors);
// The sh script that starts the debugger of the GPU whose code
// $BLIT_DEBUG_PROGRAM has in it (each looked for in the program, then on
// the machine); it goes on past its end where there is none, having said so.
std::string gpu_debugger_script();
// "rocgdb or cuda-gdb"
std::string gpu_debugger_names();
// "HIP or CUDA"
std::string gpu_debugger_apis();

// `typed`'s address space, one of the debugger's, taken off its front into
// *space (global, the default, as none); true when it has one.
bool gpu_address_space(const GpuDebugger& g, std::string_view typed, std::string* space, std::string* rest);

// A read of `count` bytes from `address` that failed: how many of them could
// be read, by the address it says it stopped at (0: none, or it says none).
u64 gdb_readable(std::string_view why, u64 address, u64 count);

// One lane's registers (each one value) put in a wave's, at that lane of `lanes`.
void gpu_registers_add(GpuVectorRegs* all, const GpuVectorRegs& lane, size_t at, size_t lanes);

// cuda-gdb's lists, each read alone.
struct CudaFocus {
    i64 device = -1, sm = -1, warp = -1, lane = -1;
};
bool read_cuda_focus(std::string_view said, CudaFocus* out);  // `cuda device sm warp lane`
// A warp's thread number, as the DAP blit adds to cuda-gdb gives them.
i64 cuda_warp_thread(i64 device, i64 sm, i64 warp);

}  // namespace blit
