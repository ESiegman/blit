// The GPU's waves as rocgdb lists them (`info threads`), for the Waves view
// (debugger.cpp): each wave's dispatch, work-group, kernel and place,
// grouped by dispatch, then kernel, then file and line, the wave that
// stopped (gdb's current thread) and its group first.
#pragma once

#include <string>
#include <string_view>
#include <vector>

#include "common.hpp"

namespace blit {

struct GpuWave {
    i64 thread = 0;        // gdb's thread number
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
// waves whose work-group and number ("(3,0,0)/1") have it in them.
std::string gpu_waves_text(const std::vector<GpuWave>& waves, const std::string& filter, std::vector<i64>* thread_of);

}  // namespace blit
