#pragma once
// Everything blit runs in the background, in one list: what each is, since
// when, how far, and how that one is stopped.
//
// The contract. What runs says what it is once, where it starts (begin, or
// TaskRunner::telling_job with a JobFacts), and is on the list until it
// ends. Its number is its own for as long as blit runs: two with the same
// name are two rows, and stop() ends the one it is given and no other; the
// number of one that has ended stops nothing. Who shows what runs (the
// status bar, "Show the work under way", "Stop a background job…", "Show
// blit's own state", the tests' waits) reads this list and keeps none of
// its own.
//
// Work that says nothing of itself (a thread, a program of blit's own) is
// on it too, by the note that was said as it began ("Reading the
// history…"), which stays for as long as that work goes on: see note().
//
// The main thread's alone.
#include <functional>
#include <string>
#include <string_view>
#include <vector>

#include "common.hpp"

namespace blit {

struct JobFacts {
    std::string name = {};     // what it is, as the user would call it: "Precision check of app"
    std::string kind = {};     // what sort of work: "check", "recording", "task", "program"
    std::string machine = {};  // where (empty: this machine)
    std::string note = {};     // the note said as it began, if one was: this row says it, so it gets none of its own
    // One at a time: a row begun with the key of another takes its place.
    std::string key = {};
    std::function<std::string()> progress = {};  // how far it is, asked as the list is read ("": not known)
    // Whether it still runs, asked as the list is read. For work whose end
    // comes in more than one place; the others say it with end().
    std::function<bool()> live = {};
    std::function<void()> stop = {};  // asks it to end: it leaves the list once it has. (None: it cannot be stopped)
    // The words the tests' waits know it by (App::busy_now): settle waits
    // for a row that has one. (None: it goes on for as long as it is let.)
    std::vector<std::string> waits = {};
    bool quiet = false;  // not in the status bar: short work, or what has its own place there
};

// A row, as it is now.
struct RunningJob {
    u64 id = 0;
    std::string name, kind, machine, progress;
    u64 since_ns = 0;
    bool can_stop = false, quiet = false;
};

class RunningJobs {
public:
    explicit RunningJobs(std::function<u64()> clock = {});  // (the tests' clock)

    // Work that begins, its row's number given back; and its end. (`wait`:
    // one more word the tests' waits know it by.)
    u64 begin(JobFacts facts, const char* wait = nullptr);
    void end(u64 id);
    void set_stop(u64 id, std::function<void()> stop);  // (known only once it runs: a thread's)
    // That one asked to stop: false if it has ended, or cannot be.
    bool stop(u64 id);

    // A piece of work with no name of its own: `what` it is on the list
    // where no note says it. work_over: it has ended, and `then` (what comes
    // of it) is run as the same work, so that what `then` starts goes on
    // under the same note.
    u64 work(const std::string& what, std::vector<std::string> waits, std::function<void()> stop = {});
    void work_over(u64 id, const std::function<void()>& then);

    // A note of what is under way, said as work begins (just before it or
    // after): on the list for as long as that work, and what comes of it,
    // goes on, and stopped with it. One no work is known of (a thread of a
    // feature's own that is not on the list) goes 20 s after it was said, or
    // when something else is said (said_other).
    void note(const std::string& text);
    void note_off(const std::function<bool(const std::string&)>& which);
    void said_other();
    // An event taken in: what it starts has nothing to do with the last one's.
    void turn();

    // What is at work by one word for it, asked of each owner: all the words
    // there are now, a row each until it is no longer among them, unless a
    // row that waits by that word, or has it for its key, says more.
    void follow(const std::vector<std::string>& words);
    bool has(const std::string& key);  // a row begun with this key goes on

    // What runs now: the newest first. (Not const: what has ended leaves it.)
    std::vector<RunningJob> list();
    std::vector<std::string> waits();  // the words of what the tests' waits wait for, each once
    // Whether what is on show of it changed since this was last asked (not
    // the quiet ones: they come and go with each file read), and how long
    // until a time on show does (-1: none is).
    bool changed();
    int tick_ms();

private:
    struct Row {
        u64 id = 0, since = 0;
        JobFacts facts;
        enum : u8 { kNamed, kNote, kWork, kWord } sort = kNamed;
        u64 turn = 0, under = 0;  // (work: when it began, and the note it is under)
        bool over = false;        // (work that has ended, what comes of it being run)
    };
    Row* find(u64 id);
    bool held(const Row& note) const;  // (work goes on under it)
    void sweep();
    u64 add(Row row);
    void drop(const std::function<bool(const Row&)>& which);

    std::function<u64()> clock_;
    std::vector<Row> rows_;  // the oldest first
    u64 last_ = 0, turns_ = 1;
    u64 turn_ = 1, under_ = 0;  // (what is being done now: whose turn, under which note)
    bool changed_ = false;
};

// blit's own.
RunningJobs& running_jobs();

// How long, as a clock says it: "0:07", "12:03", "1:02:03".
std::string running_time(u64 ns);
// A row in words: "Precision check of app on box (0:12): run 3".
std::string running_line(const RunningJob& job, u64 now);

}  // namespace blit
