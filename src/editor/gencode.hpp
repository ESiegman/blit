#pragma once
// Generated C and HDL linked to what it was generated from: a block of a
// model, or a line of a function. Each generator says it in the comments
// (or attributes) it writes beside the code, in one of a few ways, each a
// row of gencode.cpp's table:
//   /* Gain: '<S1>/Kp' */     a model's block (Simulink's C)
//   -- <S1>/Kp                the same in VHDL and Verilog
//   /* '<S2>:1:4' y = u; */   line 4 of the code in the block S2 is
//   Outport: 'Out1' (':33')   a block by its number
//   /* 'fir:4' y = x; */      line 4 of the function fir (MATLAB Coder's C, HDL Coder's)
//   // @[src/Fir.scala:12:3]  a file and its line (Chisel's Verilog, CIRCT's)
//   (* src = "fir.py:12" *)   the same as an attribute (Amaranth's, Yosys')
//   /* "fir.pyx":12           the same (Cython's C)
// and which system S1 is, in a list of its own or by the path of the
// system a file is made from. A text in, plain data out; a model's blocks
// found by it (slx.hpp).
#include <map>
#include <string>
#include <string_view>
#include <vector>

#include "common.hpp"
#include "slx.hpp"
#include "slxflow.hpp"

namespace blit {

// Lines (from 1, to the last of them) of a generated file made from one thing.
struct GenMark {
    enum Kind : u8 {
        kBlock,   // the block `name` of the system `system` ("S1", "Root")
        kInside,  // line `line` of the code in the block that is the system `system`
        kNumber,  // the block numbered `name`
        kSystem,  // all of the system at the path `name`: its module's first line
        kPlace,   // line `line` of the file or function `name`
    } kind = kBlock;
    std::string system, name;
    u32 line = 0;
    u32 from = 0, to = 0;
    bool aside = false;  // where it is declared (a field, a parameter), not worked out
    std::string scope;   // the path of the system the code around it is made from ("": not said)
};
struct GenFile {
    std::string path;
    std::string model;                           // the model it says it is made from
    std::map<std::string, std::string> systems;  // "S1": "plant/Controller", as the file lists them
    std::vector<GenMark> marks;                  // in the order of the text
    std::vector<std::string> lines;              // the first line of code of each mark, cut short
};

// Whether a file's name is one code is generated into, and whether its
// first lines say that it was.
bool gen_name(std::string_view path);
bool gen_head(std::string_view head);
GenFile gen_read(const std::string& path, std::string_view text);

// Lines a block or a source line became.
struct GenPlace {
    std::string file;
    u32 from = 0, to = 0;
    u32 line = 0;      // the line of the block's own code it is from (0: the block itself)
    bool aside = false;
    std::string text;  // its first line of code
    bool operator==(const GenPlace&) const = default;
};

// A model's blocks (SlxFlow's numbers) by what was generated from each, the
// code that works them out before where they are declared; and back.
struct GenLinks {
    std::map<size_t, std::vector<GenPlace>> of;
    size_t files = 0;  // the files made from this model
    // The block the line (from 1) of a file is from: the closest mark around
    // it, else the last above it in the same function (*near true). ~0: none.
    size_t at(const std::string& file, u32 line, bool* near) const;

    struct Line {
        u32 from = 0, to = 0, end = 0;  // (end: how far down it is still the closest)
        size_t block = 0;
        bool aside = false;
    };
    std::map<std::string, std::vector<Line>> by_file;
};
GenLinks gen_links(const SlxModel& m, const SlxFlow& flow, const std::vector<GenFile>& files);

// What was generated from a line of a source file (a path; a function by
// its file's name): all of them, the line's own; where it has none, the
// closest line's above it (*line changed to that one's).
std::vector<GenPlace> gen_from_line(const std::vector<GenFile>& files, const std::string& path, u32* line);
// The source a line of a generated file is from: a file's or a function's
// name and the line in it (false: none is said).
bool gen_source_at(const GenFile& f, u32 line, std::string* name, u32* source_line);
// Whether a name in generated code ("fir", "src/fir.py") is a file's.
bool gen_names(const std::string& name, std::string_view path);

}  // namespace blit
