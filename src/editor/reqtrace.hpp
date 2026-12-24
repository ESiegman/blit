#pragma once
// Requirements traced: each a block of a note named with capitals and a
// number ("... ^REQ-7", notemd.hpp), and the comments and strings of the
// project's code and tests that name it. Which have a test, which only code,
// which nothing yet; the names in the code that no note has; and all of it
// as a Markdown report. Any language whose comments are known
// (codetext.hpp), any prefix. Pure functions: appreqtrace.cpp reads the
// files and shows the report.
#include <set>
#include <string>
#include <string_view>
#include <vector>

#include "common.hpp"
#include "notemd.hpp"

namespace blit {

// Where a file of code names one.
struct ReqCite {
    std::string id;
    std::string path;    // from the project's folder
    u32 line = 0;        // from 0
    u32 col = 0;         // its byte in the line
    bool test = false;   // in a test
};

struct Requirement {
    std::string id, text;
    std::string path;    // its note's, whole
    u32 line = 0;        // from 0
    std::vector<ReqCite> code, tests;
};

struct ReqTrace {
    std::vector<Requirement> all;      // by prefix, then number (REQ-9 before REQ-10)
    std::vector<ReqCite> unknown;      // named in the code, with a prefix the notes use, but in no note
    std::vector<Requirement> again;    // written a second time, elsewhere (the first counts)
    size_t notes = 0;                  // how many notes they are in
};

// An id's prefix, its dash with it ("SYS-UART-").
std::string req_prefix(std::string_view id);
// The id at a byte of a line, or the first in it ("" none).
std::string req_at(std::string_view line, size_t at);

// The ids named in a file's comments and strings, of those prefixes: each
// once a line. (path: from the project's folder; what is a test's: a file
// that is one by its name or folder, or the part of a source file that is
// its tests, as in Rust.)
std::vector<ReqCite> req_cites(std::string_view path, std::string_view lang, std::string_view text, const std::set<std::string>& prefixes);

// The requirements a note's text has, for one that is a project's own file.
std::vector<Requirement> req_read(const std::string& path, const std::vector<NoteBlock>& blocks);
ReqTrace req_trace(std::vector<Requirement> written, std::vector<ReqCite> cites);

// Whether a note's code: is of the project at `root` (whole path): its
// folder, with ~ for `home`, or its name alone.
bool req_code_is(std::string_view code, std::string_view root, std::string_view home);

// The report: those with no test first. (root: the project's folder, for
// the links; name: what it is called.)
std::string req_report(const ReqTrace& t, const std::string& name, const std::string& root);
// "12 requirements, 3 without a test".
std::string req_sum(const ReqTrace& t);

}  // namespace blit
