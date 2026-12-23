#pragma once
// What a simulation's checkpoint is of: a testbench and the design in it,
// told apart from their sources. The design is what is worked out from its
// inputs and its registers alone (no delay, no wait, no file read, no random
// number): its registers' values are all of its state, so they can be saved
// and put back. The testbench's place in its code cannot be, so it runs
// from the start again, and what it is given meanwhile is what the design
// gave it before (checkpoint/blit_checkpoint.sv).
//
// Here are: where the two meet (the testbench's instances of design
// modules: CheckpointCut), what each of a design's variables is (state, or
// worked out from others), what a register starts with, and whether a
// change to the sources leaves a checkpoint good (checkpoint_change). Knows
// no simulator: they are given the defines one has.
#include <functional>
#include <map>
#include <optional>
#include <string>
#include <string_view>
#include <vector>

#include "common.hpp"
#include "filelist.hpp"

namespace blit {

// A run's sources as they were when it was started: the list's files in its
// order, those they include, and the data they read ($readmemh's: a sum of
// what is in it for its text).
struct CheckpointSource {
    enum Kind : u8 { kFile, kIncluded, kData } kind = kFile;
    std::string path, text;
    std::string as = {};  // (an included file's name where it is included; not packed)
};
using CheckpointSources = std::vector<CheckpointSource>;
// (root: the folder the simulator runs in)
CheckpointSources checkpoint_sources(const FileList& list, const std::string& root, const std::function<bool(const std::string& path, std::string* text)>& read);
std::string checkpoint_pack(const CheckpointSources& s);
CheckpointSources checkpoint_unpack(std::string_view text);

// A source with the arms of its `ifdefs that are not read, and the
// directives themselves, made blanks, so that each word is where it was.
// `defines`: those there are, and those the source makes, from then on.
struct VerilogInclude {
    std::string name;
    size_t at = 0;
};
std::string verilog_active(std::string_view text, std::map<std::string, std::string, std::less<>>* defines, std::vector<VerilogInclude>* includes = nullptr);

struct CheckpointPort {
    std::string name, expr;  // (and what it is connected to)
    bool input = false, is_signed = false;
    bool cut = true;         // (false: connected as it was: a constant, or nothing)
    u32 width = 1;
    std::string cast;        // an output's: the enum it is assigned as
};
// An instance of a design module in the testbench's part.
struct CheckpointCut {
    std::string in, name, module, file;
    size_t start = 0, open = 0, close = 0, end = 0;  // in its file's text: its module's name, its ports' ( and ), its ;
    std::vector<CheckpointPort> ports;
    bool alone = false;  // (all there is after a generate's if, else or case label: more than one statement there needs a begin)
};

struct CheckpointVar {
    enum Kind : u8 {
        kPlain,    // not known, or a latch: saved, and put back as far as it stays
        kDerived,  // worked out from others: not saved
        kState,    // a register: it has to be as saved
    } kind = kPlain;
    bool latch = false;
    std::string width;    // as declared
    std::string drivers;  // what gives it its value, as written, without spaces or places
    std::string reset;    // what a reset and its declaration give it, as written
    std::string start;    // what it starts with, in binary digits, one digit for all of its bits ("": not known)
};
struct CheckpointModule {
    std::string name, file;
    u32 line = 0;
    std::string text;       // its words, a space between
    bool live = false;      // it is in the testbench's part
    bool asleep = false;    // it is in the design
    bool opaque = false;    // macros or includes in it: it may have variables blit does not see
    std::map<std::string, CheckpointVar> vars;
    std::vector<std::string> initials;     // its initial blocks' words
    std::map<std::string, u64> states;     // the names of its enums' values and its state machines' localparams
    std::vector<std::string> params;       // as declared
    std::vector<std::string> looks_back;   // its assertions on earlier cycles, "file:line"
};
struct CheckpointDesign {
    std::string top;
    std::vector<CheckpointCut> cuts;  // (none: `why`)
    std::string why;
    std::vector<std::string> cautions;
    std::map<std::string, CheckpointModule> modules;
    std::map<std::string, std::string> instances;  // "link.u_queue": of which module ("" where two arms of a generate have one of that name each)
    std::map<std::string, std::string, std::less<>> defines;
    std::map<std::string, u64> constants;          // the packages'
    std::map<std::string, u64> states;             // the packages' enums'
    std::map<std::string, std::string> outside;    // each file's words outside its modules
    std::map<std::string, bool> live_files;        // the included files, and whether the testbench's part includes them
    CheckpointSources sources;
};
// `defines`: the run's own and the simulator's; `top`: the testbench's
// module ("": the one there is).
CheckpointDesign checkpoint_design(const CheckpointSources& sources, const std::string& top, std::map<std::string, std::string, std::less<>> defines);

// What has changed since a checkpoint's run, and whether the checkpoint can
// still be used.
struct CheckpointChange {
    bool any = false;
    std::string unsafe;                // why it cannot ("": it can)
    std::vector<std::string> changed;  // "counter (rtl/counter.sv): count, done"
    std::vector<std::string> added;    // registers it knows nothing of, "counter.extra"
};
CheckpointChange checkpoint_change(const CheckpointDesign& was, const CheckpointDesign& now, const std::string& root);

}  // namespace blit
