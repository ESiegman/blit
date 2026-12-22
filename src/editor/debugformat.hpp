#pragma once
// A language's own debugger formatters: the scripts its toolchain installs
// that show its types as its programmers write them (Rust's Vec, String,
// HashMap and enums; Go's slices, maps and strings in gdb), found where the
// debugger runs and loaded as a session starts. Each language is a row of a
// table: what its programs have in them, how its scripts' folder is found,
// and the commands that load them in lldb and in gdb. debugger.cpp starts
// the debugger with formatter_probe's shell in front and gives it
// formatter_commands' as it starts.
#include <string>
#include <string_view>
#include <vector>

namespace blit {

struct DebugFormatter {
    const char* name;     // the language, as it is said
    const char* marks;    // grep's -e patterns: what a program of its has in it
    const char* folder;   // sh that prints the scripts' folder, run beside the program (so a project's own toolchain answers)
    const char* file;     // a file that is in that folder when the scripts are
    const char* tool;     // the program that knows the folder, named when it is not there
    // The commands that load them; {dir} is the folder. None: nothing for that debugger.
    std::vector<std::string> lldb, gdb;
};
const std::vector<DebugFormatter>& debug_formatters();

// sh, run before the debugger starts, with the program in
// $BLIT_DEBUG_PROGRAM: says on the error stream, a line each, which
// languages' the program is and the folder their scripts are in.
std::string formatter_probe();
// What it said, read from the error stream: the commands for that
// debugger, in order; and in *missing, a sentence for each language whose
// scripts were not found.
std::vector<std::string> formatter_commands(std::string_view said, bool gdb, std::string* missing);
// The error stream without those lines.
std::string without_formatter_lines(std::string text);

}  // namespace blit
