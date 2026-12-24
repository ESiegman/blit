#pragma once
// A system of queues: sources, and stages with a rate and a buffer, as text
// (a .queues file, or a ```queues fence in Markdown). From it: how much gets
// through, how long it takes, which stage limits it and which queue is full.
// A statement a line:
//
//   queues "Packet pipeline"               its title
//   clock 100MHz                           what a cycle is, for times in cycles
//   source nic rate 1.2M/s                 or every 800ns, or rate max: always one more
//   stage parse "Parser" time 400ns servers 2 buffer 16
//   stage crypto time 40 cycles fixed delay 12 cycles buffer 8 full drop
//   nic -> parse -> crypto                 where they go
//   parse -> slow 10%                      a part of them; the rest goes the other ways
//   crypto -> out                          they leave (as from a stage that goes nowhere)
//
// A stage: `time T` one of its servers takes (or `rate R` one serves at),
// `servers N` (1), `buffer N` places to wait besides those being served
// (without it: no end of them), `full wait` (what sends to it is held back:
// the usual) or `full drop`, `delay T` after it, in which many are under way
// (a pipeline's depth, a wire). How times vary: `exp` (a stage's, unless
// said), `poisson` (a source's), `fixed`, or `cv 0.5` (the deviation over the
// mean). A source's `burst N`: they come N at once. `measured NAME [NAME]`:
// what a run calls it (queuemeasure.hpp).
//
// Answers that a formula has are the formula's (M/M/c, M/M/c/K, M/G/1, and
// networks of M/M/c by Jackson's theorem); the rest are a simulation's, the
// same each time (queuesim.cpp). Each says which it is.
// Knows no hardware, language or trace. Pure: text in, data out.
#include <stop_token>
#include <string>
#include <string_view>
#include <vector>

#include "common.hpp"
#include "diagramlang.hpp"
#include "diagrampage.hpp"

namespace blit {

struct QueueNode {
    std::string name, label;
    bool source = false;
    bool max = false;     // (a source: as many as are taken)
    double time = 0;      // seconds: between two of a source's, or one server's for one
    double cv = 1;        // the deviation of that over its mean (1: exponential, 0: fixed)
    double delay = 0;     // seconds
    u32 servers = 1;
    u32 burst = 1;
    i64 buffer = -1;      // places to wait (-1: no end of them)
    bool drops = false;   // full: what comes is lost (else held back where it is)
    std::string in, out;  // what a run calls its two ends (or `in` alone: itself)
    u32 line = 0;         // (from 1)
};

struct QueueLink {
    int from = -1, to = -1;  // (to -1: they leave)
    double share = -1;       // of what `from` sends (queue_read works out those not said)
    bool said = false;       // (the share is the text's)
    u32 line = 0;
};

struct QueueMistake {
    u32 line = 0;
    std::string text;
};

struct QueueModel {
    std::string title;
    double cycle = 0;  // seconds (0: no clock)
    std::vector<QueueNode> nodes;
    std::vector<QueueLink> links;
    std::vector<QueueMistake> mistakes;  // (with any, there is no answer)
    int find(std::string_view name) const;  // -1: none
};

bool queue_file(std::string_view path);  // a .queues file
QueueModel queue_read(std::string_view text);

// ---------------------------------------------------------------- answers

// One node's, times in seconds and rates a second. A source's queue is what
// it has ready and cannot send.
struct QueueNumbers {
    double in = 0, out = 0;     // a second
    double lost = 0;            // a second, dropped at its door
    double busy = 0;            // of its servers' time, serving (0 to 1)
    double blocked = 0;         // of it, holding what the next cannot take
    double waiting = 0;         // how many wait, on average
    double most = 0;            // no more than this many for 99% of the time (-1: not known)
    double wait = 0;            // how long
    double inside = 0;          // how many are in it, waiting, served, held and under way
    double stay = 0;            // how long in it
    double full = 0;            // the part of the time its buffer is full,
    double door = 0;            // and something is held where it comes from, for it
    double grows = 0;           // how many more wait each second, without end (0: they do not)
    const char* by = "";        // the formula ("M/M/1"; "": simulated)
};

struct QueueAnswer {
    std::string why;            // no answer (a mistake, a system that locks up, stopped)
    std::vector<QueueNumbers> nodes;
    double offered = 0;         // what the sources would send, a second (a max source: what is taken)
    double through = 0;         // what leaves, a second
    double lost = 0;
    double most = 0;            // the most that could get through, by the stage that limits it
    double mean = 0;            // how long from coming to leaving; -1: longer and longer
    double seen = 0;            // the mean of those that left while it was simulated
    double p50 = 0, p95 = 0, p99 = 0;
    double error = 0;           // of a simulated mean: 95 times of 100 within this much
    double inside = 0;          // how many are in the system
    bool exact = false;         // (every mean is a formula's)
    int limit = -1;             // the stage that limits it
    int full = -1;              // the queue that is full most, or grows
};

QueueAnswer queue_answer(const QueueModel& m, std::stop_token stop = {});
// The last answers kept (a page is made again far oftener than its text is changed). Any thread.
QueueAnswer queue_answer_kept(std::string_view text, std::stop_token stop = {});

// The steady state of one queue: arrivals at `rate` (Poisson), `servers`
// each at `serves` (exponential), room for `room` in all (-1: no end).
struct QueueSteady {
    bool steady = true;   // (else it grows without end)
    double waiting = 0;   // on average
    double waits = 0;     // the chance that one that comes has to wait
    double refused = 0;   // the chance that it finds no room
};
QueueSteady queue_mmck(double rate, double serves, u32 servers, i64 room);
// Waiting in M/G/1 (Pollaczek and Khinchine): how many, on average.
double queue_mg1(double rate, double time, double cv);

// The simulation alone (queuesim.cpp): every number, by so many items.
QueueAnswer queue_simulate(const QueueModel& m, u64 items, std::stop_token stop = {});
// What each node is offered, a second, were nothing full or lost; the part
// of all its servers' time that is (over 1: more than it can do).
struct QueueLoad {
    std::vector<double> rate, load;
};
QueueLoad queue_load(const QueueModel& m);

// ---------------------------------------------------------------- shown (queuepage.cpp)

struct QueueMeasured;  // (queuemeasure.hpp)

std::string queue_time(double seconds);  // "1.25 us"
std::string queue_rate(double a_second, double cycle = 0);  // "1.2M/s", with a clock "0.012/cycle"
std::string queue_number(double v);      // "12", "3.4", "0.056"
// In a sentence: how much gets through, how long it takes, what limits it.
std::string queue_said_in_words(const QueueModel& m, const QueueAnswer& a);
// A file's page in a diagram tab, and beside a measured run (null: none).
DiagramPage queue_page(const std::string& name, const QueueModel& m, const QueueAnswer& a, const std::string& path, const QueueMeasured* run = nullptr);
// The page while the answer is worked out.
DiagramPage queue_page_wait(const std::string& name);
// The languages' table's reader (diagramlang.hpp).
std::vector<DiagramSaid> queue_said(std::string_view source);
// A new model's text.
std::string queue_starter(const std::string& title);

}  // namespace blit
