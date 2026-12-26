#pragma once
// SEGGER SystemView's recordings: the packets a target's SystemView module
// sends over RTT (its "SysView" channel), or that a .SVDat file holds
// (SystemView's own recordings, ESP-IDF's apptrace), read into a timeline:
// each task's runs (and the time it was ready), the interrupts, the
// scheduler's idle time, the marks, what the target printed, the CPU's
// load. Written from SEGGER_SYSVIEW.c (SEGGER's sources, BSD licensed):
//
//   - a packet is its event's id, then its parameters (each a U32 as 7-bit
//     groups, low first, the top bit saying more follow; a string a length
//     byte, or 255 and two bytes, then its bytes), then the time since the
//     last packet in the same coding. Ids below 24 have parameters fixed by
//     the id; from 24 the id is followed by the length of the parameters.
//   - ten zero bytes are a sync, sent when recording starts (again too: its
//     times go on from the last packet's, so that they never go back);
//     times are in ticks of the system frequency the INIT packet names.
//
// Nothing here knows of the app, so a test (and blit's agent) can carry it.
#include <functional>
#include <map>
#include <stop_token>
#include <string>
#include <string_view>
#include <vector>

#include "common.hpp"

namespace blit {

class TraceIndex;
struct TraceAbout;

struct SysviewEvent {
    u64 tick = 0;   // the target's time, in its ticks (the deltas summed)
    u32 id = 0;     // SYSVIEW_EVTID_*, or a module's own (32 and up)
    std::vector<u32> args;
    std::string text;  // a string parameter (a task's name, a print, a description)
};

class SysviewDecoder {
public:
    // keep false: the events counted, not kept (a live channel's tab, which
    // says how many have come; the timeline reads the bytes again).
    explicit SysviewDecoder(bool keep = true) : keep_(keep) {}
    // Bytes as they come (a packet split across two feeds is put together).
    void feed(std::string_view bytes);
    const std::vector<SysviewEvent>& events() const { return events_; }
    // Each event given to `fn` as it comes, whether or not it is kept (a
    // capture's are many times its size in memory).
    void each(std::function<void(const SysviewEvent&)> fn) { each_ = std::move(fn); }
    u64 count() const { return count_; }
    u64 first_tick() const { return first_tick_; }
    u32 sys_freq() const { return sys_freq_; }
    u32 cpu_freq() const { return cpu_freq_; }
    u64 dropped() const { return dropped_; }  // packets the target could not send (its OVERFLOW packets)
    bool started() const { return started_; }  // a TRACE_START or an INIT has come
    const std::map<u32, std::string>& task_names() const { return tasks_; }
    const std::string& sysdesc() const { return sysdesc_; }
    // "SystemView: 1,204 events, 3 tasks, 12.5 ms"
    std::string summary() const;

private:
    bool one(std::string_view& in);  // a packet taken off the front (false: not all of it is there yet)
    std::string pending_;
    std::vector<SysviewEvent> events_;
    std::function<void(const SysviewEvent&)> each_;
    bool keep_ = true;
    u64 count_ = 0, first_tick_ = 0, last_tick_ = 0;
    u64 tick_ = 0;
    u32 sys_freq_ = 0, cpu_freq_ = 0;
    u64 dropped_ = 0;
    bool started_ = false;
    std::map<u32, std::string> tasks_;
    std::string sysdesc_;
};

// A recording's bytes (a .SVDat file's: its text header of ";" lines is
// passed over) as a trace: a track for each task (its runs, inside the
// times it was ready), one for the interrupts (by name, from the system
// description's "I#15=SysTick"), one for the idle time, one for the marks,
// and a CPU load counter (the share of each millisecond not idle).
bool read_sysview_trace(std::string_view bytes, TraceIndex* out, TraceAbout* about, std::string* why, std::stop_token stop = {});
// Whether a file's first bytes look like one (".SVDat"'s header, or a sync).
bool looks_like_sysview(std::string_view head, std::string_view path);

}  // namespace blit
