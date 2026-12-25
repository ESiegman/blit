#pragma once
// A run set beside a model of queues (queuemodel.hpp): what each stage did
// in it, whatever kind of run it was. Each kind has a reader that fills this
// in: a dump's valid/ready handshakes (queuewaves.cpp), a trace's spans
// (queuetrace.cpp). Another is a function that does, offered by
// appqueues.cpp.
#include <string>
#include <string_view>
#include <vector>

#include "common.hpp"

namespace blit {

struct QueueModel;
class TraceIndex;
struct Wave;

// What one node of the model did. -1: the run does not say.
struct QueueMeasuredNode {
    std::string what;     // what it was found as in the run ("tb.parse.s to tb.parse.m")
    std::string why;      // or why it was not
    u64 came = 0, left = 0;
    double in = -1, out = -1;    // a second
    double stay = -1;            // how long in it, on average: waiting and served
    double p50 = -1, p99 = -1;
    double inside = -1;          // how many in it, on average
    double serve = -1;           // how long being served
    double serving = -1;         // how many being served, on average
    double full = -1;            // the part of the time something was held back at its door
    double blocked = -1;         // and that it was held back itself
    bool found() const { return why.empty(); }
};

struct QueueMeasured {
    std::string name;        // the run's ("fifo.vcd, 0 to 2 us")
    std::string why;         // nothing of it could be read
    double seconds = 0;      // how long it was looked at
    std::vector<QueueMeasuredNode> nodes;  // as the model's
};

// How long each stayed, from when they came and when they left (each sorted,
// in the order they came), over a stretch. Those there before it began are
// allowed for: more never leave than have come.
void queue_stays(const std::vector<double>& came, const std::vector<double>& left, double from, double to, QueueMeasuredNode* n);

// Names compared as a person would: `found` is `name`, in any case, or that
// and more that is no word of its own ("parse #12", "parse(int)").
bool queue_named(std::string_view found, std::string_view name);

// A dump's stretch (its lock held, shared, by the caller): a stage's ends
// are its `measured` handshakes, else the two in a scope of its name; the
// lanes that are read (to be had first, of another machine's dump).
QueueMeasured queue_from_waves(const QueueModel& m, const Wave& w, u64 t0, u64 t1);
std::vector<u32> queue_wave_lanes(const QueueModel& m, const Wave& w);
// A trace's: a stage's spans are those of its `measured` name, else its own.
QueueMeasured queue_from_trace(const QueueModel& m, const TraceIndex& ix, double t0, double t1);

}  // namespace blit
