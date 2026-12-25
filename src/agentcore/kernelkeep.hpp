#pragma once
// Kernels that outlive blit: a notebook's or a note's kernel (kernel.hpp)
// runs under a small process of its own, blit or its agent started again
// (`blit --keep-kernel`, `blit-agent --keep-kernel`), on the machine the
// kernel is on, so that blit quitting, crashing or being updated, and the
// connection or the agent there going, leave it running. It holds what the
// kernel was asked and what it said since the file was last saved, for the
// blit that comes back; sends the cells still waiting one after another
// while no blit has it; and measures each cell, its time and the memory the
// kernel and all it started used. It ends with its kernel, when a blit
// ends it, or once it has been idle, with no blit, for the time it is given.
//
// It knows nothing of notebooks or languages: what blit writes for a cell,
// and how the kernel says that it has begun and ended, blit gives it (KernelKeep).
//
// What is said is keepwire.hpp's messages. blit talks to it over its socket
// here, and there over a pump of the agent's: `blit-agent --kernel`, a
// message (kKeepStart or kKeepJoin) on its input and then both ways as
// they come. The types and names are kept as they are for good: an updated
// blit joins keepers its older self started.
#include <functional>
#include <map>
#include <string>
#include <string_view>
#include <vector>

#include "common.hpp"
#include "keepwire.hpp"

namespace blit {

enum : u8 {
    // A blit's.
    kKeepAsk = 'i',     // -> kKeepIs
    kKeepJoin = 'j',    // id (to a pump), wait (ms a blit that has it is given to answer), after (the last record it has had) -> kKeepJoined, kKeepRecord for each it holds, kKeepNow; or kKeepNo
    kKeepStart = 'n',   // (to a pump) KernelKeep's fields: started, and joined
    kKeepWrite = 'w',   // bytes, for the kernel; works: how many ends it will say for them; cell: it is a cell's; key; note: what to hold in place of the bytes; aside: (not lines) what it says to them is passed on and not held
    kKeepWaits = 'q',   // cells to send once no blit has it: fields as kKeepWrite's, packed, each an "item"; clear: those before let go of
    kKeepMark = 'm',    // upto: the file has been saved with what the records up to that one said
    kKeepBelongs = 's', // keep, idle, labels
    kKeepSignal = 'k',  // sig, for its whole session
    kKeepEnd = 'e',     // ended now
    kKeepHere = 'p',    // (kKeepThere's answer)
    // The keeper's.
    kKeepIs = 'I',
    kKeepJoined = 'J',  // KernelKept's fields, saved (the last record the file has), and an "item" for each cell that waits
    kKeepNo = 'N',      // why
    kKeepRecord = 'R',  // kind (1 byte), its number (8, the lowest first), and its bytes
    kKeepNow = 'L',     // (what comes next is said now)
    kKeepThere = 'P',   // is the blit that has it still there?
    kKeepEnded = 'X',   // status
};

// What it holds and passes on, in the order it came to be.
enum : u8 {
    kRecordAsked = 'i',  // a cell written to the kernel (its bytes, or its note)
    kRecordOut = 'o',    // what the kernel wrote (lines: one line)
    kRecordErr = 'e',    // and as errors
    kRecordCost = 'c',   // after a cell's end: "MS BEFORE MOST AFTER" (bytes of memory; none known: 0s)
    kRecordGap = 'g',    // let go of here, there being too much: how many bytes
};

// A kernel to keep: what to run, and how to read it.
struct KernelKeep {
    std::vector<std::string> argv, env;  // (env: added to its own)
    std::string cwd;
    std::map<std::string, std::string> labels;  // what blit calls it by ("path", "lang"): given back as they are
    bool keep = false;   // it goes on with no blit
    u64 idle_s = 0;      // and ends once idle for this long (0: never)
    bool lines = true;   // it writes lines (else bytes, `done` and `stop` looked for anywhere)
    std::string begin;   // (lines) a cell's begin, how the line starts; "": as soon as it is sent
    std::string done;    // a piece of work's end (lines: how the line starts; else a digit follows it, or it is none),
    std::string stop;    // (not lines) up to here,
    std::string good;    // and what is between when it went well: the next that waits is sent then
    std::string bulk;    // (lines) output let go of once saved (not lines: all a cell prints)
    std::vector<std::string> pass;  // (lines) answers passed on and not held
    std::string alone;   // written to the kernel each time the blit that had it has gone
    bool greets = false;  // it says one end by itself, once it is ready: nothing is asked for that
    bool measure = true;  // its memory (a bridge's to a kernel elsewhere says nothing)
};
std::string kernel_keep_pack(const KernelKeep& k, const std::string& id, const std::string& socket);

// One, as its keeper has it now.
struct KernelKept {
    std::string id;
    std::map<std::string, std::string> labels;
    i64 pid = 0, keeper = 0;
    i64 started = 0;          // seconds since 1970
    u64 quiet_s = 0, idle_s = 0;  // how long nothing has happened, and how long that may be (0: for ever)
    u64 memory = 0;           // bytes now
    u32 waiting = 0;          // cells to come
    bool busy = false;        // a cell runs
    bool joined = false;      // a blit has it
    bool ended = false;
    int status = 0;
    std::string label(const std::string& name) const {
        const auto it = labels.find(name);
        return it == labels.end() ? std::string() : it->second;
    }
};
KernelKept kernel_kept_of(const KeepFields& f);
// Those of this machine, the oldest first, as a text too (for another machine's: `blit-agent --kernels`).
std::vector<KernelKept> kernel_kept_list(int ms = 400);
std::string kernel_kept_text(const std::vector<KernelKept>& all);
std::vector<KernelKept> kernel_kept_read(std::string_view text);
bool kernel_kept_end(const std::string& id);

// A keeper started (`run`: starts a program in a session of its own with
// its input and output on pipes, blit's way or the agent's) and connected
// to: the socket, and its number; -1 and why.
using KeepRun = std::function<bool(const std::vector<std::string>& argv, int* in, int* out, std::string* why)>;
int kernel_keep_start(const std::string& program, const KernelKeep& k, const KeepRun& run, std::string* id, std::string* why);
// Connected to one there is, to say kKeepJoin to; -1: it has gone.
int kernel_keep_reach(const std::string& id);

// `--keep-kernel`: the keeper. `--kernel`: a pump to one (the agent's), whose
// program is `program`. `--kernels`, `--kernel-end ID`.
int keep_kernel_main();
int kernel_pump_main(const std::string& program, const KeepRun& run);
int kernel_list_main();

}  // namespace blit
