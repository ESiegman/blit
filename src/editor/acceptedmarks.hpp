#pragma once
// The marks by which a checker's own files and comments accept a finding,
// read where the checker reads them (accepted.hpp lists them with blit's):
//
//   lint_off -rule WIDTH -file "*rtl/core.sv" -lines 12   Verilator's .vlt
//   // verilator lint_off UNUSEDSIGNAL
//   misra-c2012-10.4:src/uart.c:31                        cppcheck's list
//   // cppcheck-suppress unreadVariable
//   // NOLINTNEXTLINE(cert-err34-c)
//   // nosemgrep: no-atoi        // ast-grep-ignore: no-malloc
//
// The reason is what the comment says after the mark, else the comment
// right before it ("Waived: ..."; in a file of marks, the one before them all).
#include <stop_token>
#include <string>
#include <string_view>
#include <vector>

#include "accepted.hpp"

namespace blit {

// Those in one file's text, by its name (.vlt, cppcheck-suppressions.txt,
// else a source). Their `where` is as the tool has it; a comment's, the path.
std::vector<Accepted> accepted_marks(const std::string& path, std::string_view text);

// Those of a whole project here, vendors' folders and builds left out
// (*all false: it has more sources than are read). A worker's call.
std::vector<Accepted> accepted_marks_under(const std::string& root, std::stop_token stop, bool* all);

// What cppcheck said of suppressions that matched nothing (its information
// messages, `file:line:col: information: Unmatched suppression: ID
// [unmatchedSuppression]`), and the marks they are.
struct CppcheckUnused {
    std::string id, path;  // (path "": for every file)
    u32 line = 0;
};
std::vector<CppcheckUnused> cppcheck_unused(std::string_view out);
// For AcceptedLooks: an entry cppcheck said that of is one that matches
// nothing. Of any other it says nothing (misra: the ids of its addon alone).
AcceptedLook cppcheck_look(const std::string& root, std::vector<CppcheckUnused> unused, bool misra);

// Verilator's warnings with none of the project's .vlt files given to it,
// against the entries of those files.
struct VerilatorLook {
    std::string root;
    std::string dir;                    // where it ran, which its file names are from
    std::vector<std::string> linted;    // the sources it read, full paths
    std::vector<std::string> sources;   // every Verilog source of the project
    std::vector<AcceptedFinding> found; // `where` a full path
};
AcceptedUse verilator_use(const VerilatorLook& l, const Accepted& a);

}  // namespace blit
