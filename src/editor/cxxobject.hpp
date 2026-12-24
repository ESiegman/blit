#pragma once
// What a compiler made of a C++ file, asked for three things the source
// does not show: what each coroutine keeps in its frame (coroframe.hpp), a
// class's virtual tables (vtables.hpp), and what exceptions add to each
// function (excost.hpp). The file is compiled with its own command, by its
// own compiler, to an object that is read and thrown away; its code comes
// from an objdump of the same tools.
//
// cxx_object_command() is one command for sh, so that it runs the same on
// this machine and another; cxx_object_read() takes what it printed apart,
// and cxx_layout() makes the tables blit shows. Pure, but for the types.
#include <functional>
#include <memory>
#include <stop_token>
#include <string>
#include <utility>
#include <vector>

#include "binfile.hpp"
#include "common.hpp"

namespace blit {

enum class CxxLayout : u8 { kFrames, kTables, kExceptions };

struct CxxAsk {
    CxxLayout what = CxxLayout::kFrames;
    std::vector<std::string> command;  // the file's own (its source's, for a header)
    std::string source;                // the file that compiles
    std::string file;                  // the one looked at: `source`, or a header it includes
    std::string type;                  // kTables: the class ("": the file's own tables, all of them)
};
std::vector<std::string> cxx_object_command(const CxxAsk& ask);

struct CxxObject {
    std::string bytes;    // the object's ("": none was made)
    std::string listing;  // an objdump's of its code
    std::string errors;   // what the compiler said
    std::string text;     // the file asked about, as the compiler had it
    bool asked = false;   // kTables: made of the class alone
    bool plain_unwinds = true;  // functions keep their unwinding entries without exceptions
};
CxxObject cxx_object_read(std::string_view out);
// The first line a compiler calls an error, for one line ("": it says none).
std::string cxx_first_error(std::string_view said);

// A table, as blit's own (tab-separated, its first line the columns' names).
struct CxxTable {
    std::string title, tsv;
    std::string said;  // what it comes to, in a line
    std::string none;  // why there is none
    // Each row's first cell, and where in the source it is of (line 0: nowhere).
    struct Go {
        std::string cell, path;
        u32 line = 0;
    };
    std::vector<Go> go;
};
struct CxxShown {
    CxxTable table;                   // the one to show
    std::vector<CxxTable> each;       // kFrames: every coroutine's own, the list in `table` naming them; kTables: every class's
};
// `line`: the cursor's, from 1.
CxxShown cxx_layout(const CxxAsk& ask, CxxObject object, u32 line, std::stop_token stop);

}  // namespace blit
