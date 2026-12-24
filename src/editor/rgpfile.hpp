#pragma once
// AMD's Radeon GPU Profiler files (.rgp, rgpfile.cpp), as its drivers, Mesa's
// and RenderDoc write them: what GPU it was, its pipelines, and what each
// shader engine wrote as it ran (sqtt.hpp), made into a trace: the passes,
// the draws and dispatches, the waves they ran as, and where the waves
// whose instructions were traced stood waiting.
#include <stop_token>
#include <string>
#include <string_view>
#include <vector>

#include "common.hpp"

namespace blit {

class TraceIndex;
struct TraceAbout;

struct RgpFile {
    struct Stream {
        u32 engine = 0;       // the shader engine
        u32 version = 0;      // the trace's (sqtt_layout)
        i32 unit = 0;         // the compute unit whose instructions are traced
        std::string_view bytes;  // (in the file's)
    };
    struct Pipeline {
        u64 api = 0;          // as the program's markers name it
        std::string name;     // the program's own, its shaders', or ""
    };
    struct Submit {           // a queue's
        u32 kind = 0;         // 0 command buffers, 1 a semaphore signalled, 2 one waited for, 3 a present
        std::string queue;
        u64 from = 0, to = 0; // the GPU's clock
    };
    std::string gpu;          // "NAVI31"
    std::string made_for;     // "Vulkan"
    u32 level = 0;            // its generation, as the file numbers them
    u64 clock = 0;            // the shader's, Hz, as it was traced
    u64 stamps = 0;           // the queue times' clock, Hz
    u32 engines = 0;
    bool counters = false;    // (it has performance counters too)
    std::vector<Stream> streams;
    std::vector<Pipeline> pipelines;
    std::vector<Submit> submits;
};

bool rgp_is(std::string_view head);  // by its first bytes
bool rgp_read(std::string_view bytes, RgpFile* out, std::string* why);
bool read_rgp_trace(std::string_view bytes, std::stop_token stop, TraceIndex* out, TraceAbout* about, std::string* why);

}  // namespace blit
