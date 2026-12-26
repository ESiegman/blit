#pragma once
// What MATLAB's own checker (checkcode, the Code Analyzer) says of a file, with the fixes it wrote.
//
// It is asked in one of two ways, which print the same: the `mlint` program
// in a MATLAB's bin folder, which needs no MATLAB running, or checkcode in
// the MATLAB kept at its prompt. With -id -severity -fix each message is a
// line, and one it can fix is followed by the fix's title and its changes:
//
//   L 4 (C 7-9): NOPRT: ML1: Add a semicolon ... (CAN FIX)
//   ----FIX MESSAGE<NOPRT>  <Add a semicolon>
//   ----CHANGE MESSAGE L 4 (C 14);  L 4 (C 13):  <;>
//
// Lines and columns count from 1, columns in MATLAB's characters (UTF-16;
// checkcode, given a text, counts one outside the BMP once), a range's end
// being its last. A change from a place to the one before it, as here,
// puts its text after the first of them.
//
// All of it is pure: text in, findings and changes out.
#include <span>
#include <string>
#include <string_view>
#include <vector>

#include "common.hpp"
#include "textchange.hpp"

namespace blit {

struct MlFinding {
    u64 from = 0, to = 0;  // bytes of the text checked
    u64 line = 0;          // from 0
    u8 severity = 2;       // 1 an error, 2 a warning, 3 a remark
    std::string id, message;
    std::string fix;                  // what the fix does ("" with none)
    std::vector<TextChange> changes;  // the fix, in the order of the text
};

// What the checker printed about `text`, in the order of the text.
// `points`: it is checkcode's (matlab_check_statement), whose columns count
// a character outside the BMP once.
std::vector<MlFinding> matlab_check_read(std::string_view said, std::string_view text, bool points = false);

// The fixes of several findings as one set of changes, in the order of the
// text: those of message `id`, or of all ("") . One that overlaps a fix
// already taken is left for the next check. *count: how many were taken.
std::vector<TextChange> matlab_fixes(std::span<const MlFinding> found, std::string_view id, size_t* count = nullptr);

// A message held back by a comment MATLAB reads: `%#ok<ID>` on a line (from
// 0), or for the whole file (`%#ok<*ID>`), added to the line's own if it has one.
TextChange matlab_suppress(std::string_view text, u64 line, std::string_view id, bool whole_file);

// The checker's program under a MATLAB's folder, as each system names its
// folder of programs, most likely first; and what it is given for a file.
std::vector<std::string> matlab_check_programs(std::string_view root);
std::vector<std::string> matlab_check_argv(const std::string& program, const std::string& file);

// The same asked of a MATLAB at its prompt, for a text that need not be saved.
std::string matlab_check_statement(std::string_view text, std::string_view file);

}  // namespace blit
