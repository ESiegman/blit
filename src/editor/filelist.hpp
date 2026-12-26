#pragma once
// A Verilog/SystemVerilog file list (`.f`), as simulators and synthesis
// tools read one: a word at a time, `//` and `#` comments to the end of
// the line, `/* */` comments, "quoted words", $VAR and ${VAR} from the
// environment. What it says:
//   -f FILE   another list, its paths from the folder the tool runs in (here: the
//             first list's folder)
//   -F FILE   another list, its paths from its own folder
//   +incdir+DIR[+DIR...], -I DIR, -IDIR, --include-directory DIR   include folders
//   +define+NAME[=VAL][+...], -D NAME[=VAL], -DNAME   macros
//   -y DIR    a library folder (modules found in DIR/NAME.v)
//   -v FILE   a library file
//   +libext+.v+.sv  the library folders' extensions
//   anything else that does not start with - or +: a source file
// Other switches (-sv, -timescale=..., --top x) are kept in order, each with
// its value when it takes one it is known to, so a tool may be handed them.
// Every path is made absolute, against the folder the list says; a file or
// folder not there, a list that includes itself, and a switch without its
// value are its problems, each at its line in the list it is in.
#include <functional>
#include <string>
#include <string_view>
#include <vector>

#include "common.hpp"

namespace blit {

struct FileListProblem {
    std::string list;     // the list it is in (absolute)
    u32 line = 0;         // from 1
    u32 col = 0;          // from 1
    std::string message;  // "no such file: rtl/uart.sv"
    bool warning = false;
};

// A thing a list says to read, or how: each as it comes, one named twice
// twice (the graph of what a build reads: srcgraph.hpp).
struct FileListRead {
    enum Kind : u8 { kList, kFile, kLibFile, kLibDir, kIncDir, kDefine } kind = kFile;
    std::string what;  // its path (absolute), or a macro ("NAME=VALUE")
    std::string list;  // the list that says it ("": the first list itself, or no list does)
    u32 line = 0, col = 0;
    bool there = true;
};

struct FileList {
    std::vector<std::string> files;      // sources, in order, each once
    std::vector<std::string> incdirs;    // each once
    std::vector<std::string> defines;    // "NAME" or "NAME=VALUE", in order
    std::vector<std::string> libdirs;    // -y
    std::vector<std::string> libfiles;   // -v
    std::vector<std::string> libexts;    // +libext+
    std::vector<std::string> other;      // switches not understood, as written
    std::vector<std::string> lists;      // every list read, the first first
    std::vector<FileListProblem> problems;
    std::vector<FileListRead> reads;     // all of it, in the order read
    std::string top;                     // --top / -top NAME, if it says one
};

// The list at `path` (absolute), the lists it includes read too. `read`
// gives a file's text (false: not there), and `exists` whether a path is a
// file (dir false) or a folder (dir true): the machine's, here or another
// one's. `env` gives a variable's value (empty: unset).
struct FileListIo {
    std::function<bool(const std::string& path, std::string* text)> read;
    std::function<bool(const std::string& path, bool dir)> exists;
    std::function<std::string(const std::string& name)> env;
};
// `run_dir`: the folder the tool runs in, which its paths and -f's are from
// ("": the list's own folder).
FileList filelist_read(const std::string& path, const FileListIo& io, const std::string& run_dir = {});

// The words of a list's text with where each starts (for gf and the
// problems): $VAR expanded, comments gone.
struct FileListWord {
    std::string text;
    u32 line = 0, col = 0;  // from 1
    u32 end_col = 0;        // past its last character, on its line
    std::string unset;      // the word as written, where its $NAMEs left nothing of the name in it
};
std::vector<FileListWord> filelist_words(std::string_view text, const std::function<std::string(const std::string&)>& env);

// What a word in a list names as a path, for `gf` on it ("+incdir+rtl/inc"
// names "rtl/inc", "-f sub.f" with the cursor on "sub.f" names it, "-Iinc"
// "inc"), made absolute against `base` (the list's folder). "" if it names
// none.
std::string filelist_path_at(std::string_view word, const std::string& base);

// The lists a project has, in its folder (absolute), the likely one first:
// one named in `want` (blit.opt.hdl.filelist), else files.f, rtl.f,
// sources.f, filelist.f, verible.filelist, then any other *.f.
std::vector<std::string> filelist_candidates(const std::vector<std::string>& names_in_root, const std::string& want);

}  // namespace blit
