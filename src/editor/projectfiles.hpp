#pragma once
// The files blit reads from a project's .blit folder, all of them in one
// table: what each is for, whether it can be read (by its own reader, the
// one that uses it: nothing here knows a file's keys), and the text one is
// begun with. From it the list that "Open a project settings
// file…" shows (appprojfiles.cpp): each present, absent, or broken and why.
//
// A file blit reads that is new goes in the table here, with its reader and
// a first text that its reader takes (tests/projectfiles_test.cpp reads
// them all back).
#include <span>
#include <stop_token>
#include <string>
#include <string_view>
#include <vector>

#include "common.hpp"
#include "namedconfigs.hpp"

namespace blit {

struct ProjectFileKind {
    const char* path;  // from the project's folder: ".blit/run.json"
    const char* what;  // "Run configurations"
    // What is wrong with its text, said without the file's name ("": nothing; null: any text will do).
    std::string (*wrong)(const std::string& root, const std::string& text);
    std::string (*first)();  // a new one's text (null: none is made, and it is listed only where there is one)
    // The command that makes a better first one, of what the project has (null: none does).
    const char* command = nullptr;
    bool here = false;  // (read on this machine alone: not listed as absent of a project on another)
};
std::span<const ProjectFileKind> project_file_kinds();

struct ProjectFileRow {
    std::string path, what;  // (as the kind's; a file in one of .blit's folders is its own row)
    FileIs state = FileIs::kAbsent;
    std::string why;  // (kBroken)
    u32 line = 0;     // (kBroken: where, from 1; 0: not said)
    const ProjectFileKind* kind = nullptr;  // (null: a file in a folder)
};
// Those broken first, then those there, then those that are not. A worker's
// call: it reads each file that is there. False, and why: the folder could not be looked at.
bool project_files(const std::string& root, std::stop_token stop, std::vector<ProjectFileRow>* out, std::string* why);

// The line a reader's words name ("not JSON (at line 3, column 4)": 3; 0: none).
u32 line_said(std::string_view why);

}  // namespace blit
