#pragma once
// The calls between the parts of a program, out of a recorded trace, as a
// sequence diagram (apptrace.cpp asks for it, from the Trace tab): each
// span of the trace (traceindex.hpp, whichever format it was read from) is
// a call, made by the span it is in, or by the one on another thread its
// flow comes from; a module is what a span's name, its source file, its
// category or its thread says it belongs to. Of the modules chosen, each
// call from one to another in a stretch of the trace is an arrow, what
// runs in between (a module not chosen) seen through.
//
// Folded to fit a page however many calls there are: what repeats is a
// loop, with how often; and while that is still too much, in this order,
// calls alike but for what they call are one (what only some do "opt"),
// calls in an order that varies are each said once, the few that are deep
// are left out, the names between the same two modules are one arrow, calls
// made in others are said beside them, and last the rarest are left out. Each of these is said over the diagram. Nothing
// here knows of windows or of the app.
#include <string>
#include <string_view>
#include <vector>

#include "common.hpp"
#include "diagrampage.hpp"
#include "traceindex.hpp"

namespace blit {

// What says which module a span is of.
enum class CallsBy : u8 { kName, kFile, kFolder, kCategory, kThread };
constexpr CallsBy kCallsBy[] = {CallsBy::kName, CallsBy::kFile, CallsBy::kFolder, CallsBy::kCategory, CallsBy::kThread};
const char* calls_by_word(CallsBy by);  // "namespace or library", "source file", ...

// The module a function's name says it is in: a C++ or Rust namespace or
// class ("net::Http::get": "net::Http"), a library ("libz.so!inflate"), a
// Python or Go package ("json.decoder.decode"), a scope ("layer/conv"), a
// file ("run (/w/app.py:12)": "app"); "" if it says none. `rest`: the name
// without it.
std::string call_module(std::string_view name, std::string* rest = nullptr);

struct CallModule {
    std::string name;
    u64 in = 0, out = 0;  // calls to it from another module, and from it
};

// The modules of a stretch [t0, t1) of a trace, those with the most calls
// between them first, and how many there are from each to each.
struct CallModules {
    CallsBy by = CallsBy::kName;
    std::vector<CallModule> modules;
    struct Pair {
        u32 from = 0, to = 0;  // (indexes of modules)
        u64 calls = 0;
    };
    std::vector<Pair> pairs;
    std::vector<CallsBy> others;  // the other ways that tell two modules or more apart
};
CallModules trace_modules(const TraceIndex& ix, CallsBy by, u64 t0, u64 t1);
// The way that says the most of this trace: the first that names a module
// for half of its spans, and two modules or more.
CallsBy calls_by_best(const TraceIndex& ix);
// The modules to begin with (the first few), or one of them with those it
// has the most calls with.
constexpr size_t kCallsModules = 6;
std::vector<std::string> calls_start(const CallModules& m);
std::vector<std::string> calls_round(const CallModules& m, size_t one);

struct CallsAsk {
    CallsBy by = CallsBy::kName;
    std::vector<std::string> modules;
    u64 t0 = 0, t1 = ~0ull;  // the stretch, ns from the trace's start
    size_t rows = 36;        // the most rows it may have (an arrow, an answer, a frame each one): a page's
    u64 tab = 0;             // the trace's tab, for the arrows' links
    std::string unit;        // the trace's (TraceAbout::unit)
};

// The diagram, each of its arrows a node of the page: chosen, what it
// stands for is said, and Enter goes to its (first) call in the trace.
struct CallsDrawn {
    std::string mermaid;
    std::string about;  // how many calls, and what was done to fit them
    std::vector<DiagramNode> nodes;
    u64 calls = 0;    // between the modules, in the stretch
    size_t rows = 0;  // what they came to
};
CallsDrawn trace_calls(const TraceIndex& ix, const CallsAsk& ask);

}  // namespace blit
