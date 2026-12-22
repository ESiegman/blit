#pragma once
// What is asked of compiler definition files (compdefs.hpp) from a place in
// one, or in the code generated from it: the code an entry became, the entry
// some code is from, where a name is defined, every entry, and what one
// expands to. Each reads the files it needs, so it is a worker's call.
#include <map>
#include <stop_token>
#include <string>
#include <string_view>
#include <vector>

#include "common.hpp"
#include "compdefs.hpp"

namespace blit {

struct DefAsk {
    const DefFormat* format = nullptr;
    std::string path, text;                   // the file asked from, as it is now
    u32 line = 0, col = 0;                    // the place in it, from 0
    std::map<std::string, std::string> open;  // the files open and changed: their text
    std::vector<std::string> builds;          // the folders of compiler.builds
};

struct DefRow {
    std::string path;
    u32 line = 0, col = 0;     // from 0
    std::string text, where;   // what is there, and "RISCVInstrInfo.td:786"
};
struct DefAnswer {
    std::string title;         // what it is of: "def ADDI"
    std::vector<DefRow> rows;  // the likeliest first
    std::string problem;       // why there are none
    size_t more = 0;           // how many there were past those kept
    std::string note;          // what to know of them ("": nothing)
};

// An entry expanded: a file of its own, whose first line says where the
// entry is (def_expanded_from), so that what is asked there still finds it.
struct DefExpansion {
    std::string name;     // the file's: "VADD_V.td"
    std::string text;
    std::string title;    // "VADD_V: 3 records"
    std::string problem;  // why there is none
    std::string missing;  // the program that is not installed ("": none), and what is said of it
};

DefAnswer def_generated_code(const DefAsk& a, size_t most, std::stop_token stop = {});
DefAnswer def_source(const DefAsk& a, std::stop_token stop = {});  // (asked from a generated file)
DefAnswer def_definition(const DefAsk& a, std::stop_token stop = {});
DefAnswer def_entries(const DefAsk& a, std::stop_token stop = {});
DefExpansion def_expansion(const DefAsk& a, size_t most, std::stop_token stop = {});
// The file an expansion's text is from ("": it is no expansion).
std::string def_expanded_from(const DefFormat& f, std::string_view text);

}  // namespace blit
