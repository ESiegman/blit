#pragma once
// Fields of a struct that different threads use, and that lie on one cache
// line: each write by one thread takes the line away from the others (false
// sharing). Where the fields lie is the compiler's word, any compiler's: its
// debug information (share_records). Who uses them is read here from the
// project's C and C++ text, with no compiler: the functions each thread
// runs, and what they write and read.
//
// It is a reading, not a proof. Told apart: threads started by the calls in
// kStarts (std::thread, pthread_create, an RTOS's tasks, OpenMP), what the
// function that starts them does while they run, and what nothing seen here
// calls. Only what is done over and over counts: in a loop, or by what a loop
// calls; of a function with callers that are not seen, what it does to a
// field made to be shared (an atomic). Left alone: constructors and set-up,
// a flag set once, fields used under one lock, a plain field that several
// threads use, unless it is an array (what keeps them apart is not seen).
//
// Pure: text in, facts out (appspeed.cpp gives it both, and shows them).
#include <map>
#include <string>
#include <string_view>
#include <vector>

#include "common.hpp"

namespace blit {

class DebugInfo;

struct ShareField {
    std::string name, type;
    u64 at = 0, size = 0;  // bytes
    u64 each = 0;          // an array's element (0: not an array)
    u32 line = 0;          // where it is declared, from 1 (0: not in the file looked at)
};
struct ShareRecord {
    std::string name;                // with its namespaces: "net::Ring<int>"
    std::vector<std::string> names;  // what the code calls it, no more than the last word of each: "Ring", "ring_t"
    std::vector<std::string> bases;  // the same of what it derives from (their fields are among its own)
    u64 size = 0, align = 1;
    u32 line = 0;
    std::vector<ShareField> fields;
};
// A compile command (its outputs left out) made into one that writes the file's
// debug information, every type it declares with it, to an object; `version`:
// what the compiler says of itself (one not known here is asked for -g alone).
std::vector<std::string> share_command(std::vector<std::string> compile, std::string_view version, const std::string& object);

// The structs a file declares, as debug information has them (each name once).
std::vector<ShareRecord> share_records(const DebugInfo& info, std::string_view path);

// ---------------------------------------------------------------- what the code does

// A name in a function that may be a field.
struct ShareUse {
    std::string field;
    bool member = false;             // of something named there: ring->head (else a bare name: the function's own class's)
    std::vector<std::string> types;  // the words of that something's type; its own name, where it is declared elsewhere
    std::vector<std::string> under;  // the locks held there, by their names
    bool write = false;
    bool loop = false;               // in a loop
    std::string put;                 // the constant written ("": something else, or not a write)
    bool mine = false;               // an array's element that this thread picked once: slots[id]
    bool of_mine = false;            // what it is a field of is such an element
};
struct ShareCall {
    std::string name;
    std::string scope;               // Scope::name(...)'s last word
    bool member = false;             // object.name(...)
    bool loop = false;               // in a loop
    std::vector<std::string> types;  // of the object, as ShareUse's
    std::vector<std::string> given;  // the types of arrays it is given an element of: work(&slots[id])
};
struct ShareUnit {  // a function, or the body a thread is given in place
    std::string name, scope;         // (scope: its class's last word)
    u32 line = 0;
    bool body = false;               // the latter
    bool setup = false;              // it makes or ends a thing: a constructor, init, close
    bool starts = false;             // it starts threads: only what it does while they run is kept
    std::vector<ShareUse> uses;
    std::vector<ShareCall> calls;
    std::vector<ShareCall> alone;    // called while its threads do not run
};
struct ShareStart {  // a thread started
    ShareCall what;
    size_t unit = ~size_t{0};        // a body's: which of the file's units
    bool many = false;               // several of it
};
struct ShareFile {
    std::vector<ShareUnit> units;
    std::vector<ShareStart> starts;
    std::multimap<std::string, std::vector<std::string>> variables;  // the file's and its classes': the words of their types
};
ShareFile share_read(std::string_view text);

// ---------------------------------------------------------------- both

// Whether two fields can be on one line of `line` bytes, wherever a struct
// aligned to `align` may begin.
bool on_one_line(const ShareField& a, const ShareField& b, u64 align, u32 line);

struct FieldShare {
    size_t record = 0, field = 0;
    std::vector<size_t> with;  // the fields it shares with (none: another element of its array)
    std::string words;         // for after its line: "shares a 64-byte line with tail, which push() writes"
};
std::vector<FieldShare> cache_shares(const std::vector<ShareRecord>& records, const std::vector<const ShareFile*>& files, u32 line);

}  // namespace blit
