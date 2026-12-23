#pragma once
// A run's waves kept at where its debugger has stopped (wavefollow.cpp): the
// dump shown beside the source at the first stop, read on as it grows, and
// its cursor put at each stop's time. For what debugs a simulation
// (appsimdebug.hpp) or a program against one (appcosim.hpp).
#include <string>

#include "common.hpp"

namespace blit {

class BufferAccess;
class HdlAccess;
class LayoutAccess;
class PanelHost;
struct WaveView;

class WaveFollow {
public:
    // `before_ns`: of the waves shown before the first stop.
    WaveFollow(BufferAccess& docs, LayoutAccess& layout, PanelHost& panels, HdlAccess& hdl_tools, double before_ns)
        : docs_(docs), layout_(layout), panels_(panels), hdl_tools_(hdl_tools), before_ns_(before_ns) {}
    void fresh(const std::string& path);  // (a run about to begin, and its dump)
    void stopped(u64 ps);                 // (at this time of the design's: 0 none known)
    bool read();                          // (more of a dump has been read; true: the cursor is put now)
    bool placing() const { return placing_; }  // (the cursor still to go there)
    u64 ps() const { return ps_; }
    const std::string& path() const { return path_; }
    WaveView* view() const;  // (null: the dump is not open)

private:
    BufferAccess& docs_;
    LayoutAccess& layout_;
    PanelHost& panels_;
    HdlAccess& hdl_tools_;
    double before_ns_;
    std::string path_;
    u64 ps_ = 0, bytes_ = 0;  // the last stop's time, and how long the dump was then
    bool opened_ = false;     // (shown, by the run's first stop)
    bool first_ = false;      // (of the run's stops: the time before it shown)
    bool placing_ = false;
    bool asked_ = false;      // (the waves told to read on to there)
};

}  // namespace blit
