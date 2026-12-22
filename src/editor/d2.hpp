#pragma once
// D2's text as a tree of maps (d2parse.cpp), which d2.cpp makes the diagram
// of: what each key is set to, in order, each with its line.
#include <memory>
#include <string>
#include <string_view>
#include <vector>

#include "common.hpp"

namespace blit {

struct D2Map;

// One part of a dotted key.
struct D2Word {
    std::string text;
    bool quoted = false;
};
using D2Path = std::vector<D2Word>;

struct D2Value {
    enum Kind : u8 { kNone, kText, kBlock, kList, kNull };
    Kind kind = kNone;
    std::string text;      // (a block's too: |md ... |)
    std::string language;  // a block's
    bool quoted = false;
    std::vector<std::string> list;  // [a; b]
    std::shared_ptr<D2Map> map;     // what is in its { } (with text before it, or on its own)
};

struct D2Entry {
    u32 line = 0;
    D2Path path;                 // a key; before a connection in ( ), what it is within
    std::vector<D2Path> ends;    // a -> b -> c: three (empty: not a connection)
    std::vector<std::string> arrows;  // between them: "->", "<-", "<->", "--"
    std::string index;           // (a -> b)[0]: "0"; [*]: "*"
    D2Path after;                // (a -> b)[0].style.stroke: what follows
    D2Value value;
    std::string spread;          // ...@file or ...${name}: what follows the dots
};

struct D2Map {
    std::vector<D2Entry> entries;
};

// False with why and where ("a } is wanted for this", 4).
bool d2_parse(std::string_view source, D2Map* out, std::string* why, u32* line);

}  // namespace blit
