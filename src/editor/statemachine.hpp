#pragma once
// A state diagram run: a Mermaid stateDiagram's text (one written by hand,
// or one blit makes of a state machine it read, such as an HDL design's:
// fsm.hpp) read as a machine that is stepped by its events, and checked
// for states nothing reaches and events a state has no transition on.
//
// A transition's label is UML's: "event [guard] / action", with several
// events between commas. A label that is a condition ("!rx", "n == 7") is
// a guard with no event. A guard is not worked out (blit does not know the
// machine's variables): where two transitions differ only by their guards,
// whoever steps it says which one holds. Composite states, their regions
// (--), choices, forks and joins run as they do in UML.
//
// A comment says what is left out on purpose:
//   %% ignore DATA: start, timeout     (these events in DATA)
//   %% ignore *: tick                  (tick, in every state)
#include <map>
#include <set>
#include <string>
#include <string_view>
#include <vector>

#include "common.hpp"
#include "diagrampage.hpp"

namespace blit {

struct SmState {
    enum Kind : u8 { kState, kChoice, kFork, kJoin, kEnd };
    std::string id;     // as the diagram names it (an end: "[*]end" and its scope's number)
    std::string name;   // as it is shown
    int parent = -1;    // the composite state it is in
    int region = 0;     // which of that state's regions
    u8 kind = kState;
    bool composite = false;
    u32 line = 0;       // in the source, from 1
};

struct SmEdge {
    int from = 0, to = 0;             // (from -1: where a region starts, [*])
    int parent = -1, region = 0;      // the scope it is written in
    std::vector<std::string> events;  // (none: taken without one)
    std::string guard, action;
    u32 line = 0;
    std::string text() const;  // "tick [bits < 8] / shift", without the action's part if there is none
};

struct StateMachine {
    std::vector<SmState> states;
    std::vector<SmEdge> edges;  // in the source's order, each of its arrows
    std::vector<std::pair<std::string, std::string>> ignored;  // a state ("*": every one) and an event
    int find(std::string_view id) const;                       // a state by its id, else by its name (-1: none)
    std::vector<std::string> events() const;                   // each once, in the source's order
    bool within(int state, int in) const;                      // `in` is it, or a composite it is in
    bool ignores(int state, const std::string& event) const;  // (said so in a comment: %% ignore)
};

// What its arrows' labels are: events (above), or each a condition (an HDL
// design's, whose clock takes a step: a state it has none for is held).
enum class SmLabels : u8 { kEvents, kConditions };
// A stateDiagram's text read (false: it is not one, or has no states; why in `err`).
bool statemachine_read(std::string_view source, StateMachine* out, std::string* err, SmLabels labels = SmLabels::kEvents);

// Where a machine is: the states it is in (one, unless regions or a fork
// made it several), and the arrows that have come to each join so far.
struct SmPlace {
    std::set<int> in;
    std::map<int, std::set<int>> joined;
    bool operator==(const SmPlace&) const = default;
};

// A step that can be taken: an event's transitions (one, or one in each
// region that takes the event), or one taken without an event.
struct SmStep {
    std::string label;       // "tick [bits < 8]"
    std::string event;       // ("": none)
    std::vector<int> edges;  // (in the machine's)
};

SmPlace statemachine_start(const StateMachine& m);
std::vector<SmStep> statemachine_steps(const StateMachine& m, const SmPlace& at);
SmPlace statemachine_take(const StateMachine& m, const SmPlace& at, const SmStep& step);
// The states it is in, by name ("DATA", "Rx.DATA + Tx.IDLE").
std::string statemachine_where(const StateMachine& m, const SmPlace& at);

// What is wrong with it.
struct SmFinding {
    enum Kind : u8 {
        kNoStart,      // no [*] --> says where it starts
        kUnreachable,  // no way to the state from the start
        kMissing,      // an event other states take, with no transition here
        kGuardGap,     // an event taken only under guards that do not cover every case
        kTwoWays,      // two transitions on the same event and guard
        kStuck         // no way out, and not an end
    };
    u8 kind = kMissing;
    int state = -1;
    std::vector<std::string> events;
    std::string text;  // in words
    u32 line = 0;
};
std::vector<SmFinding> statemachine_check(const StateMachine& m);

// What is left of a set of guards' cases: "" if they cover every one
// ("bits < 8", "bits >= 8"; "ok", "!ok"; any with "else"), else the case
// none covers ("bits > 8"), or "none of them holds" where they are not
// about the same thing.
std::string statemachine_guards_left(const std::vector<std::string>& guards);

// A run: the steps taken from the start, each kept so that it can be taken
// back, and taken again in a machine that was edited.
struct SmRun {
    std::vector<SmPlace> places;  // (the first: the start)
    std::vector<SmStep> taken;    // (one fewer)
};
SmRun statemachine_run(const StateMachine& m);
// The run's steps in another machine (the same one edited), as far as they
// go there; `lost`: how many it did not take.
SmRun statemachine_again(const StateMachine& m, const std::vector<SmStep>& taken, size_t* lost);
// Events typed, between commas ("start, tick*3, tick [bits == 8]"; a
// number: that one of the steps offered) taken in turn. False where one
// cannot be, and why in `err`; those before it are taken.
bool statemachine_send(const StateMachine& m, SmRun* run, std::string_view typed, std::string* err);

// The run as a diagram tab's page: the states it is in lit, the steps that
// can be taken numbered on their arrows and named on the tab's bottom row,
// what is wrong marked; the table of states and events, and the findings,
// as its tables. `file` and `first_line`: where the source's first line is
// (its states' places; 0: it is in no file).
struct SmColours {
    std::string on_fill, on_stroke, taken, unreachable, missing;  // "#rrggbb"
};
DiagramPage statemachine_page(const std::string& name, std::string_view source, const StateMachine& m, const SmRun& run, const SmColours& c, const std::string& file, u32 first_line);

// A text's diagrams: the whole of it if it is one, else its Markdown
// fences of a diagram's language (mermaid, wavedrom).
struct DiagramFence {
    std::string source;
    u32 first = 1, last = 1;  // the source's own lines, from 1
    bool state = false, timing = false;  // a state diagram; a WaveDrom timing diagram
    std::string heading;      // the Markdown heading it is under
};
std::vector<DiagramFence> diagram_fences(std::string_view text);

}  // namespace blit
