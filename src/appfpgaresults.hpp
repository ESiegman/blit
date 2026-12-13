#pragma once
// An FPGA build's results (appfpgaresults.cpp): its reports read as each
// stage ends, "Show the run's results", the placed and routed design's
// pictures, and the Timing tab of its worst paths (apptiming.cpp), to go
// to, see in the waves or the schematic: a feature of its own, through
// AppCore.
#include <SDL3/SDL_events.h>

#include <memory>
#include <string>
#include <vector>

#include "appcore.hpp"

namespace blit {

struct TimingPath;  // (timingpaths.hpp)

class FpgaResultsFeature {
public:
    explicit FpgaResultsFeature(AppCore& core) : core_(core) {}
    void timing_show();
    void timing_set(std::vector<TimingPath> paths, const std::string& source, const std::string& dir, bool from_run);
    bool timing_key(const SDL_KeyboardEvent& k);
    std::string timing_dump();
    void ended(u64 term, const std::string& key, const std::string& name, const std::string& dir, i64 started, u32 errors, u32 warnings);
    void sync();
    void show_results();
    void picture(bool routed);
    bool busy() const;

private:
    struct FpgaUi;
    struct TimingUi;
    void timing_run_ended();
    void timing_fill(i64 line);
    bool timing_doc(const Doc& d) const;
    void timing_go(i32 path, i32 hop);
    void timing_waves(i32 path, i32 hop);
    void timing_schematic(i32 path, i32 hop);
    bool last_paths(std::vector<TimingPath>* paths, std::string* name, std::string* dir) const;  // (the last FPGA build's, the Run button's task's first)
    AppCore& core_;
    std::shared_ptr<FpgaUi> fpgaui_;  // (made the first time)
    std::shared_ptr<TimingUi> timingui_;
};

}  // namespace blit
