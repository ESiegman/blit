#pragma once
// Formal specifications checked: a design written in Quint, TLA+ or Alloy,
// and what a checker says of its properties. A checker is a row of
// spec_checkers() (specquint.cpp, spectla.cpp, specalloy.cpp): the language
// it reads, how it is found and run, and how what it prints is read. All of
// them fill in one SpecReport: the properties, each with how it went, and
// the runs that break one (or show one), state by state. That is what is
// shown, as steps and as a diagram (specview.cpp). Text in, data out:
// appspec.cpp runs the programs, on this machine or another.
#include <map>
#include <string>
#include <string_view>
#include <utility>
#include <vector>

#include "buildscan.hpp"
#include "common.hpp"
#include "diagrampage.hpp"

namespace blit {

struct ViewText;

struct SpecPathWay;  // (specrun.hpp)

struct SpecPlace {
    std::string file;  // on the checker's machine ("": the file checked)
    u32 line = 0, col = 0;  // from 1; 0: not known
};

// A value of the specification's: a plain one as text, or made of others.
struct SpecPart;
struct SpecValue {
    enum Kind : u8 { kPlain, kMap, kRecord, kList, kSet };
    u8 kind = kPlain;
    std::string text;  // (a variant's name, before the parts it holds)
    std::vector<SpecPart> parts;
};
struct SpecPart {
    std::string name;  // the key or the field ("" in a list or a set)
    SpecValue value;
};
bool operator==(const SpecValue& a, const SpecValue& b);
std::string spec_text(const SpecValue& v);
// A string's content as it is shown: bare where it reads as one word, else quoted.
std::string spec_string(std::string_view s);

struct SpecState {
    std::string action;  // what led to it, "Take(bob)" ("": not known, or it is the first)
    SpecPlace at;        // where that is written
    std::vector<SpecPart> vars;
    // Things and how they are related, where the language is of those
    // (Alloy's atoms): drawn as a diagram of the state.
    struct Atom {
        std::string name;
        std::string also;   // what else it is called: a check's variable, a set it is in ("b, Root")
        std::string about;  // its values, a line each ("at = Take")
    };
    struct Link {
        std::string from, to, label;
    };
    std::vector<Atom> atoms;
    std::vector<Link> links;
    int part = -1;  // (of a recorded run held against it: the last part of that done here; specrun.hpp)
    int event = -1;  // and the event this state came of (SpecReport::events; -1: a step not recorded)
};

struct SpecTrace {
    std::vector<SpecState> states;
    int back = -1;       // after the last, it goes on from this one again, for ever (-1: it ends)
    bool stays = false;  // after the last, nothing more ever happens
};

struct SpecProperty {
    enum Kind : u8 { kInvariant, kTemporal, kDeadlock, kAssertion, kExample, kTest, kFault, kRun };
    enum Verdict : u8 {
        kOpen,    // not settled: the run ended before it was
        kHolds,   // in every case looked at (`said`: which those are, where not all)
        kBroken,  // there is a run that breaks it
        kShown,   // an example was asked for, and found
        kNone     // and none was
    };
    std::string name;
    u8 kind = kInvariant;
    u8 verdict = kOpen;
    bool wanted = true;  // (kShown, kNone: it is what the specification says to expect, or says nothing of)
    std::string said;    // in words, besides
    SpecPlace at;
    int trace = -1;      // SpecReport::traces
    int missed = -1;     // (a recorded run: the event that does not fit, of SpecReport::events)
    std::string missing = {};  // and of it, what does not: "balance == 20 does not hold after it"
};
// Something recorded that is a step of a run, and where to go to see it.
struct SpecRecord {
    enum Kind : u8 { kLine, kSpan, kTime };
    u8 kind = kLine;
    std::string file;  // the log, the trace, the dump
    u64 at = 0;        // its line from 1, the span's number, the dump's time
    i64 unix_ns = 0;   // when, by the wall clock (0: not known)
    std::string does;  // the step it is
    std::string when, said;  // its time, and what was recorded, in words
};
bool spec_failed(const SpecProperty& p);

struct SpecReport {
    std::string checker, way;  // "TLC", "every state"
    std::string file;          // the specification
    std::vector<SpecProperty> properties;
    std::vector<SpecTrace> traces;
    std::vector<SpecRecord> events;  // (recorded runs held against it: of all of them)
    std::vector<BuildProblem> faults;  // what is wrong with the text: it was not checked
    std::string counted;               // "13 states, 12 of them distinct"
    std::string output;                // what the checker printed
    std::string note;                  // what what failed leaves open, in words ("": nothing)
};

// What went from one state to the next, each variable by the parts of it
// that changed: "balance", "100", "20"; "seen[bob]"; for a set `was` is
// empty and `now` in words ("gains Money1").
struct SpecChange {
    std::string what, was, now;
};
std::vector<SpecChange> spec_changes(const SpecState& before, const SpecState& after);

// ---- the checkers

struct SpecWay {
    const char* id;
    const char* name;   // "every state"
    const char* tells;  // what it is good for
};

// What is asked of a checker. Paths are the machine's it runs on.
struct SpecAsk {
    std::string run, read;  // the commands that check and that only read, as sh takes them ("" none)
    std::string file, text;
    std::string config, config_text;  // the file that says what to check, beside it, where the language has one ("" none)
    std::string way;
    std::vector<std::string> names;  // the properties to check, where the user chose (else the file's own)
};

struct SpecChecker {
    const char* id;
    const char* name;
    const char* language;                // blit's name for it
    const char* home;                    // where to get it
    std::vector<const char*> commands;   // the names it goes by on PATH
    std::vector<const char*> readers;    // a command of its own that only reads a file ({}: the same one)
    const char* jar;                     // else a Java program: its file's name, as a pattern ("" it is none)
    const char* jar_run;                 // and how it is run from that ("-cp JAR tlc2.TLC"; $d: the folder its script makes, and removes)
    const char* jar_read;
    std::vector<SpecWay> ways;           // the first is what is done unless another is chosen
    // The scripts, for sh, that read the file for errors ("" the checker
    // cannot only read), and that check it.
    std::string (*look)(const SpecAsk& ask);
    std::string (*check)(const SpecAsk& ask);
    // What they printed: the errors in the text; the report. False: it did
    // not check, for the reason in `why` (nothing in `why`: the faults say).
    std::vector<BuildProblem> (*faults)(const SpecAsk& ask, std::string_view out);
    bool (*report)(const SpecAsk& ask, std::string_view out, SpecReport* r, std::string* why);
    // How far it has got, from a line of what it prints ("": it does not say).
    std::string (*doing)(std::string_view line);
    // How a recorded run is held against a specification with it (specrun.hpp; null: it cannot be).
    const SpecPathWay* path = nullptr;
};
const std::vector<SpecChecker>& spec_checkers();
extern const SpecChecker kSpecQuint, kSpecTlc, kSpecApalache, kSpecAlloy;

// Whether a language is a specification's.
bool spec_language(std::string_view language);

// Which checkers a machine has. The script asks (folders: looked in too, for
// the commands and the Java programs).
struct SpecTool {
    std::string run, read;
};
std::string spec_probe(const std::vector<std::string>& folders);
std::map<std::string, SpecTool> spec_found(std::string_view out);
std::string spec_missing(std::string_view language, const std::string& host);

// What a specification defines that may be checked as it is, with the line
// of each: Quint's `invariant`s (where it has none, its `val`s: `sure`
// false, as not all of them need hold), its tests, Alloy's commands.
struct SpecDefined {
    std::string name;
    u8 kind = SpecProperty::kInvariant;
    u32 line = 0;
    bool sure = true;
};
std::vector<SpecDefined> quint_defined(std::string_view text);

// TLC's configuration: what it says to check. And a first one for a module
// that has none ("" where the module defines nothing to run).
std::vector<SpecDefined> tlc_config_read(std::string_view config);
std::string tlc_config_first(std::string_view module);

// ---- what is shown (specview.cpp)

// Where a thing was recorded: "clerks.log:5", "fifo.vcd at 75 ns".
std::string spec_record_place(const SpecRecord& r);
// The report as a tab's text (viewtext.hpp's styles, and 1: as it should
// be), and what each of its lines is of.
struct SpecRow {
    int property = -1;
    int state = -1;  // of its trace
    int event = -1;  // (a recorded run's) of SpecReport::events
};
// `chosen`: the property whose run is shown (-1: none); `all`: every
// variable of each state, not only what changed.
void spec_view(ViewText* t, std::vector<SpecRow>* rows, const SpecReport& r, int chosen, bool all);
// The property to show first: the first that failed, else one with a run.
int spec_first(const SpecReport& r);
std::string spec_headline(const SpecReport& r);
std::vector<BuildProblem> spec_problems(const SpecReport& r);
struct SpecColours {
    std::string broken_fill, broken, accent;  // "#rrggbb"
};
// A property's run as a diagram: a node for each state, from one to the next
// by what is done; the last, where it is broken, in a colour of its own. Of
// states made of things related, each as a picture of its own that its node
// goes into (the only one, where there is one state). Its steps as a table
// are the page's details.
DiagramPage spec_page(const SpecReport& r, int property, const SpecColours& c);

// ---- what the checkers share

// A script's output in parts, each after a line that names it (a plain
// word; `of`: and a word sh works out there, "$f").
std::string spec_part(std::string_view name, std::string_view command, std::string_view of = {});
std::map<std::string, std::string> spec_parts(std::string_view out);
// A script in a folder of its own, $d, that is gone at its end, whatever
// ends it. `body`'s commands print their parts.
std::string spec_script(const SpecAsk& ask, const std::string& body);
// A trace in the Informal Trace Format (JSON: Quint's and Apalache's).
bool spec_itf(std::string_view json, SpecTrace* out);
// A TLA+ value, as TLC prints one.
SpecValue tla_value(std::string_view text);
// The line of a text a name is defined on, by a pattern of what is before
// it ("val", "invariant"): 0 none.
u32 spec_defined_at(std::string_view text, const std::vector<std::string_view>& before, std::string_view name);
std::string spec_plain(std::string_view s);  // without a terminal's colours

}  // namespace blit
