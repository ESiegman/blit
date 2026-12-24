#pragma once
// What the functions of a C or C++ project ask of whoever calls them, and
// the calls that don't keep to it: preconditions, errors and thread rules,
// gathered from C++26's contracts, thread annotations (Clang's macros and
// attributes, Linux's __must_hold and its like), attributes, the assertions a
// function begins with, and plain comments, into one table.
//
// The code is read by its words, with no compiler, so what is found is a
// reading, not a proof, and what can't be told is left alone: a call
// on something whose type isn't seen, a condition on a value that is no
// constant, a lock that may be held (taken on one way there only). A call is
// broken only where every function it could be is broken by it.
//
// Three steps, all pure: contract_file reads one file's text (any thread),
// contracts_read puts the files together, checks the calls; the rest says it
// as a page and as problems. A way of writing a rule is a row of a table in
// contractread.cpp; a library's locks and threads are threadcalls.hpp's.
#include <map>
#include <memory>
#include <set>
#include <string>
#include <string_view>
#include <vector>

#include "buildscan.hpp"
#include "common.hpp"
#include "signatures.hpp"

namespace blit {

struct ContractRule {
    enum Column : u8 { kBefore, kAfter, kErrors, kThreads };  // the table's: preconditions, postconditions, errors, thread rules
    enum What : u8 {
        kSaid,        // shown, not checked
        kCondition,   // args[0]: true for the call's arguments
        kHolds,       // args: locks held at the call ("": a lock it doesn't name; kIrqLock: interrupts off)
        kHoldsShared, // the same, held for reading at least
        kNotHolding,  // args: not held at the call
        kTakes,       // args: held once it returns
        kTakesShared,
        kLetsGo,      // args: held at the call, not after it
        kMayTake,     // args: held after it, or not
        kOnThread,    // args: the threads it may be called on, "main" for the one with the window
        kNotOnThread,
        kNoInterrupt, // never from an interrupt
        kAnyThread,
        kThrows,
        kMustUse,     // its result must be looked at
        kUnchecked,   // its body is not to be checked (NO_THREAD_SAFETY_ANALYSIS)
        kGuards,      // (a scoped lock's type)
    };
    enum From : u8 { kContract, kAnnotation, kAttribute, kAssertion, kComment };
    Column column = kThreads;
    What what = kSaid;
    From from = kComment;
    std::string text;  // as it is shown: code, or a comment's sentence
    std::vector<std::string> args;
    u32 line = 0;      // where it is written, from 1
    size_t file = 0;   // (its place in the files given)
};
inline constexpr std::string_view kIrqLock = "interrupts off";
const char* contract_from(ContractRule::From f);  // "C++26 contract", "thread annotation"

// A variable or a member that a lock guards.
struct ContractData {
    std::string cls, name;  // (cls: its class's last name, "" for none)
    std::string lock;
    bool pointee = false;   // what it points to is what the lock is for
    ContractRule::From from = ContractRule::kAnnotation;
    size_t file = 0;
    u32 line = 0;
};

struct ContractFunction {
    std::string cls, name, scope;  // (scope: whole, "net::Queue")
    size_t file = 0;               // its definition's, else its declaration's
    u32 line = 0;
    std::vector<std::string> params;
    size_t least = 0;              // the arguments it can't do without
    bool variadic = false;
    bool nothrow = false;
    std::vector<ContractRule> rules;
    std::string label() const { return cls.empty() ? name : cls + "::" + name; }
};

// A call (or a use of guarded data) that breaks a rule.
struct ContractBreach {
    enum Kind : u8 { kCondition, kLock, kThread, kError } kind = kCondition;
    size_t file = 0;
    u32 line = 0, col = 0;
    std::string what;      // "drain() needs mu_ held, and it is not here"
    std::string rule;      // the rule's own words
    size_t rule_file = 0;  // and where it is written
    u32 rule_line = 0;
    bool unsure = false;   // worth a look, no more
};

struct ContractReport {
    std::vector<std::string> paths;            // the files, as given
    std::vector<ContractFunction> functions;   // those with rules, by file and line
    std::vector<ContractData> data;
    std::vector<ContractBreach> breaches;      // by file and line
    size_t read = 0;     // functions with a body read
    size_t checked = 0;  // calls to functions with rules
    size_t unseen = 0;   // calls that could be to one, on something whose type isn't seen
};

// One file, read on its own.
struct ContractFile;
std::shared_ptr<const ContractFile> contract_file(std::string path, std::string text);
ContractReport contracts_read(const std::vector<std::shared_ptr<const ContractFile>>& files);

// The page, in Markdown (root: the project's folder, for its links; `only`:
// the one file whose functions and data it shows, "" for all).
std::string contract_page(const ContractReport& r, const std::string& root, const std::string& only);
std::vector<BuildProblem> contract_problems(const ContractReport& r, const std::string& root);

}  // namespace blit
